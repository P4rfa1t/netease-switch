#include "ffmpeg_decoder.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
#include <libswresample/swresample.h>
}

namespace ntv {
namespace {

constexpr int kChannels = 2;
constexpr int kMaxOutputFrames = 1 << 20;

struct MemoryInput {
    const unsigned char *data;
    int64_t size;
    int64_t pos = 0;

    static int read(void *opaque, uint8_t *buf, int size) {
        auto &input = *static_cast<MemoryInput *>(opaque);
        const auto bytes = std::min<int64_t>(size, input.size - input.pos);
        if (bytes <= 0) return AVERROR_EOF;
        memcpy(buf, input.data + input.pos, static_cast<size_t>(bytes));
        input.pos += bytes;
        return static_cast<int>(bytes);
    }

    static int64_t seek(void *opaque, int64_t offset, int whence) {
        auto &input = *static_cast<MemoryInput *>(opaque);
        int64_t base;
        switch (whence & ~AVSEEK_FORCE) {
        case AVSEEK_SIZE: return input.size;
        case SEEK_SET: base = 0; break;
        case SEEK_CUR: base = input.pos; break;
        case SEEK_END: base = input.size; break;
        default: return AVERROR(EINVAL);
        }
        if (offset < -base || offset > input.size - base) return AVERROR(EINVAL);
        input.pos = base + offset;
        return input.pos;
    }
};

// Demuxers may otherwise open references outside the downloaded media buffer.
int rejectExternalIo(AVFormatContext *, AVIOContext **, const char *, int, AVDictionary **) {
    return AVERROR(EACCES);
}

} // namespace

struct FfmpegDecoder::Impl {
    explicit Impl(const std::vector<unsigned char> &data)
        : input{data.data(), static_cast<int64_t>(data.size())} {}

    MemoryInput input;
    AVFormatContext *format = nullptr;
    AVIOContext *io = nullptr;
    AVCodecContext *codec = nullptr;
    AVPacket *packet = nullptr;
    AVFrame *frame = nullptr;
    SwrContext *resampler = nullptr;
    AVChannelLayout input_layout{};
    AVSampleFormat input_format = AV_SAMPLE_FMT_NONE;
    int input_rate = 0;
    int stream_index = -1;
    int decode_error = 0;
    bool drain_sent = false;
    bool decoder_eof = false;
    bool exhausted = false;
    int64_t seek_frame = -1;
    std::vector<int16_t> pending;
    size_t pending_offset = 0;

    ~Impl() {
        resetResampler();
        av_packet_free(&packet);
        av_frame_free(&frame);
        avcodec_free_context(&codec);
        avformat_close_input(&format);
        if (io) {
            av_freep(&io->buffer);
            avio_context_free(&io);
        }
    }

    void resetResampler() {
        swr_free(&resampler);
        av_channel_layout_uninit(&input_layout);
    }

    int convert(const uint8_t **samples, int frames) {
        const int capacity = swr_get_out_samples(resampler, frames);
        if (capacity < 0) return capacity;
        if (capacity == 0) return 0;
        const size_t base = pending.size();
        if (capacity > kMaxOutputFrames || base / kChannels + capacity > kMaxOutputFrames) {
            return AVERROR_INVALIDDATA;
        }
        pending.resize(base + static_cast<size_t>(capacity) * kChannels);
        auto *out = reinterpret_cast<uint8_t *>(pending.data() + base);
        const int produced = swr_convert(resampler, &out, capacity, samples, frames);
        pending.resize(base + static_cast<size_t>(std::max(0, produced)) * kChannels);
        return produced;
    }

    int configure(const AVChannelLayout &layout, AVSampleFormat sample_format, int rate, int output_rate) {
        if (resampler && av_channel_layout_compare(&input_layout, &layout) == 0 &&
            input_format == sample_format && input_rate == rate) return 0;
        if (resampler) {
            int produced;
            do {
                produced = convert(nullptr, 0);
                if (produced < 0) return produced;
            } while (produced != 0);
            resetResampler();
        }
        int rc = av_channel_layout_copy(&input_layout, &layout);
        if (rc < 0) return rc;
        AVChannelLayout output = AV_CHANNEL_LAYOUT_STEREO;
        rc = swr_alloc_set_opts2(&resampler, &output, AV_SAMPLE_FMT_S16, output_rate,
                                 &input_layout, sample_format, rate, 0, nullptr);
        if (rc < 0) return rc;
        input_format = sample_format;
        input_rate = rate;
        return swr_init(resampler);
    }

    int convertFrame(int output_rate) {
        const int rate = frame->sample_rate;
        const int channels = frame->ch_layout.nb_channels;
        const auto sample_format = static_cast<AVSampleFormat>(frame->format);
        const int bytes = av_get_bytes_per_sample(sample_format);
        if (rate <= 0 || channels <= 0 || channels > 64 || bytes <= 0 || frame->nb_samples <= 0 ||
            frame->nb_samples > kMaxOutputFrames || !frame->extended_data) return AVERROR_INVALIDDATA;

        int skip = 0;
        if (seek_frame >= 0 && frame->best_effort_timestamp != AV_NOPTS_VALUE) {
            const auto *stream = format->streams[stream_index];
            const auto start = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
            const auto pts = av_sat_sub64(frame->best_effort_timestamp, start);
            const auto target = av_rescale_q(seek_frame, AVRational{1, output_rate}, AVRational{1, rate});
            const auto first = av_rescale_q(pts, stream->time_base, AVRational{1, rate});
            const auto delta = av_sat_sub64(target, first);
            if (delta >= frame->nb_samples) return 0;
            skip = static_cast<int>(std::max<int64_t>(0, delta));
        }
        seek_frame = -1;

        AVChannelLayout fallback{};
        const AVChannelLayout *layout = &frame->ch_layout;
        if (layout->order == AV_CHANNEL_ORDER_UNSPEC) {
            av_channel_layout_default(&fallback, channels);
            layout = &fallback;
        }
        int rc = configure(*layout, sample_format, rate, output_rate);
        av_channel_layout_uninit(&fallback);
        if (rc < 0) return rc;

        const bool planar = av_sample_fmt_is_planar(sample_format) != 0;
        const int planes = planar ? channels : 1;
        const size_t offset = static_cast<size_t>(skip) * bytes * (planar ? 1 : channels);
        const uint8_t *input_planes[64];
        for (int i = 0; i < planes; ++i) {
            if (!frame->extended_data[i]) return AVERROR_INVALIDDATA;
            input_planes[i] = frame->extended_data[i] + offset;
        }
        return convert(input_planes, frame->nb_samples - skip);
    }

    int feedDecoder() {
        if (drain_sent) return AVERROR_INVALIDDATA;
        int rc;
        while ((rc = av_read_frame(format, packet)) >= 0) {
            if (packet->stream_index == stream_index) {
                rc = avcodec_send_packet(codec, packet);
                av_packet_unref(packet);
                return rc;
            }
            av_packet_unref(packet);
        }
        if (rc != AVERROR_EOF) return rc;
        drain_sent = true;
        return avcodec_send_packet(codec, nullptr);
    }
};

FfmpegDecoder::FfmpegDecoder() = default;
FfmpegDecoder::~FfmpegDecoder() = default;

bool FfmpegDecoder::open(const std::vector<unsigned char> &data) {
    impl_.reset();
    rate_ = 44100;
    total_frames_ = 0;
    if (data.empty() || data.size() > static_cast<uint64_t>(INT64_MAX)) return false;
    auto d = std::make_unique<Impl>(data);
    constexpr int buffer_size = 32768;
    auto *buffer = static_cast<unsigned char *>(av_malloc(buffer_size));
    if (!buffer) return false;
    d->io = avio_alloc_context(buffer, buffer_size, 0, &d->input,
                               &MemoryInput::read, nullptr, &MemoryInput::seek);
    if (!d->io) {
        av_free(buffer);
        return false;
    }

    // avformat_open_input owns the preallocated format context on failure.
    auto *format = avformat_alloc_context();
    if (!format) return false;
    format->pb = d->io;
    format->flags |= AVFMT_FLAG_CUSTOM_IO;
    format->io_open = &rejectExternalIo;
    if (avformat_open_input(&format, nullptr, nullptr, nullptr) < 0) return false;
    d->format = format;
    if (avformat_find_stream_info(format, nullptr) < 0) return false;

    const AVCodec *decoder = nullptr;
    d->stream_index = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0);
    if (d->stream_index < 0 || !decoder) return false;
    const auto *stream = format->streams[d->stream_index];
    d->codec = avcodec_alloc_context3(decoder);
    if (!d->codec || avcodec_parameters_to_context(d->codec, stream->codecpar) < 0 ||
        avcodec_open2(d->codec, decoder, nullptr) < 0) return false;
    d->packet = av_packet_alloc();
    d->frame = av_frame_alloc();
    if (!d->packet || !d->frame) return false;

    const int rate = d->codec->sample_rate;
    if (rate <= 0 || rate > 768000) return false;
    const AVRational time_base{1, rate};
    int64_t total = 0;
    if (stream->duration > 0) total = av_rescale_q(stream->duration, stream->time_base, time_base);
    else if (format->duration > 0) total = av_rescale_q(format->duration, AV_TIME_BASE_Q, time_base);
    rate_ = rate;
    total_frames_ = static_cast<uint64_t>(std::max<int64_t>(0, total));
    impl_ = std::move(d);
    return true;
}

bool FfmpegDecoder::seek(uint64_t frame) {
    if (!impl_ || frame > static_cast<uint64_t>(INT64_MAX)) return false;
    auto &d = *impl_;
    const auto *stream = d.format->streams[d.stream_index];
    const auto ts = av_rescale_q(static_cast<int64_t>(frame), AVRational{1, rate_}, stream->time_base);
    const auto start = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
    if (ts < 0 || (start > 0 && ts > INT64_MAX - start)) return false;
    if (av_seek_frame(d.format, d.stream_index, ts + start, AVSEEK_FLAG_BACKWARD) < 0) return false;

    avcodec_flush_buffers(d.codec);
    av_packet_unref(d.packet);
    av_frame_unref(d.frame);
    d.resetResampler();
    d.pending.clear();
    d.pending_offset = 0;
    d.drain_sent = d.decoder_eof = d.exhausted = false;
    d.decode_error = 0;
    d.seek_frame = static_cast<int64_t>(frame);
    return true;
}

int FfmpegDecoder::read(int16_t *out, size_t capacity_samples, int frames) {
    if (!impl_ || !out || frames < 0 || static_cast<size_t>(frames) > capacity_samples / kChannels) {
        return AVERROR(EINVAL);
    }
    auto &d = *impl_;
    int written = 0;
    while (written < frames) {
        if (d.pending_offset < d.pending.size()) {
            const size_t samples = std::min(static_cast<size_t>(frames - written) * kChannels,
                                            d.pending.size() - d.pending_offset);
            std::copy_n(d.pending.data() + d.pending_offset, samples, out + static_cast<size_t>(written) * kChannels);
            written += static_cast<int>(samples / kChannels);
            d.pending_offset += samples;
            continue;
        }
        if (d.decode_error < 0) return written ? written : d.decode_error;
        if (d.exhausted) break;
        d.pending.clear();
        d.pending_offset = 0;

        int rc = 0;
        try {
            if (d.decoder_eof) {
                rc = d.resampler ? d.convert(nullptr, 0) : 0;
                d.exhausted = rc == 0;
            } else {
                rc = avcodec_receive_frame(d.codec, d.frame);
                if (rc == AVERROR_EOF) {
                    d.decoder_eof = true;
                    rc = 0;
                } else if (rc == AVERROR(EAGAIN)) {
                    rc = d.feedDecoder();
                    if (rc == AVERROR_EOF) {
                        d.decoder_eof = true;
                        rc = 0;
                    }
                } else if (rc >= 0) {
                    rc = d.convertFrame(rate_);
                    av_frame_unref(d.frame);
                }
            }
        } catch (const std::bad_alloc &) {
            rc = AVERROR(ENOMEM);
        }
        if (rc < 0) d.decode_error = rc;
    }
    return written;
}

} // namespace ntv
