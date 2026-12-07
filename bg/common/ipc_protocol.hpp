#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace ntv::bg {

inline constexpr char kServiceName[] = "ntv:bg";
inline constexpr uint32_t kProtocolVersion = 1;
inline constexpr uint32_t kMaxTracks = 128;
inline constexpr uint32_t kNoTrack = UINT32_MAX;

enum class Command : uint32_t {
    GetStatus = 0, PlayPause = 1, Previous = 2, Next = 3, SetMode = 4,
    SetVolume = 5, Rescan = 6, GetTrackInfo = 7, SelectTrack = 8,
    StopAndRelease = 9, Shutdown = 10,
    ReloadHandoff = 32, // 0: reload, 1: reload and start playback.
    SwitchSource = 33,  // 0: local music, 1: handoff queue.
    SetOnlineQueue = 64, SetSessionDirty = 65, SetOnlineQuality = 66,
};

enum class State : uint32_t { Stopped, Starting, Playing, Paused };
enum class PlayMode : uint32_t { Sequential = 0, RepeatOne = 1, Shuffle = 2, Heartbeat = 3 };
enum StatusFlag : uint32_t { Scanning = 1, AudioOpen = 2, Suspended = 4, SourceHandoff = 8, HandoffAvailable = 16,
                             OnlineTrack = 32, Buffering = 64, OnlineQualityHigh = 128 };

// Horizon Result encoding. Success is zero, errors are in the CMIF response header.
inline constexpr uint32_t kResultModule = 421;
enum class Error : uint32_t {
    BadRequest = 1, VersionMismatch, Unsupported, OutOfRange, StaleQueue,
    EmptyQueue, Asleep, Busy, NoHandoff, HandoffIo, LocalQueueIo,
    MissingCa, TlsFailure, NetworkUnavailable, NetworkIo, HttpFailure,
    SongUnavailable, TrialOnly, InvalidResponse, Cancelled,
};
constexpr uint32_t result(Error error) {
    return kResultModule | (static_cast<uint32_t>(error) << 9);
}

struct Request {
    uint32_t version;
    uint32_t value;           // Mode, volume, or track index, according to the command.
    uint32_t queue_revision;  // Required for GetTrackInfo and SelectTrack.
};

// Track text is fetched by index/revision, keeping each reply inside the TLS IPC buffer.
struct BgStatus {
    uint32_t version;
    State state;
    PlayMode play_mode;
    uint32_t volume_pct;
    uint32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_revision;
    uint32_t elapsed_ms;
    uint32_t duration_ms;
    uint32_t flags;
    char error[96];
};

struct BgTrackInfo {
    uint32_t index;
    uint32_t queue_revision;
    char title[128];
    char artist[80];
};

template <typename T, std::size_t Size>
constexpr bool wireType = std::is_standard_layout_v<T> && std::is_trivial_v<T> &&
                          sizeof(T) == Size && alignof(T) == 4;
static_assert(wireType<Request, 12>);
static_assert(wireType<BgStatus, 136> && offsetof(BgStatus, error) == 40);
static_assert(wireType<BgTrackInfo, 216> && offsetof(BgTrackInfo, title) == 8 &&
              offsetof(BgTrackInfo, artist) == 136);

constexpr bool compatible(uint32_t version) { return version == kProtocolVersion; }

// Copies a valid UTF-8 prefix, replacing malformed bytes and ASCII control characters.
template <std::size_t N>
void copyUtf8(char (&out)[N], std::string_view in) {
    static_assert(N > 0);
    std::memset(out, 0, N);
    std::size_t used = 0;
    while (!in.empty() && used + 1 < N) {
        const auto lead = static_cast<unsigned char>(in.front());
        if (lead == 0) break;
        const std::size_t width = lead < 0x80 ? 1 : lead >= 0xC2 && lead <= 0xDF ? 2 :
            lead >= 0xE0 && lead <= 0xEF ? 3 : lead >= 0xF0 && lead <= 0xF4 ? 4 : 0;
        bool valid = width != 0 && width <= in.size() && lead >= 0x20 && lead != 0x7F;
        for (std::size_t i = 1; valid && i < width; ++i) {
            const auto byte = static_cast<unsigned char>(in[i]);
            valid = byte >= 0x80 && byte <= 0xBF;
            if (i == 1) {
                valid = valid && !(lead == 0xE0 && byte < 0xA0) &&
                    !(lead == 0xED && byte >= 0xA0) && !(lead == 0xF0 && byte < 0x90) &&
                    !(lead == 0xF4 && byte >= 0x90);
            }
        }
        if (!valid) {
            out[used++] = '?';
            in.remove_prefix(1);
            continue;
        }
        if (width >= N - used) break;
        std::memcpy(out + used, in.data(), width);
        used += width;
        in.remove_prefix(width);
    }
}

namespace cmif {

inline constexpr uint32_t kInMagic = 0x49434653;
inline constexpr uint32_t kOutMagic = 0x4F434653;
inline constexpr std::size_t kTlsSize = 0x100;
inline constexpr std::size_t kHipcHeaderSize = 8;
inline constexpr std::size_t kHeaderAlignment = 16;
struct Header { uint32_t magic, version, command_or_result, token; };
static_assert(wireType<Header, 16>);

// libnx reserves 16 raw bytes for alignment, including any padding after the payload.
constexpr std::size_t dataWords(std::size_t payload_size) {
    return (kHeaderAlignment + sizeof(Header) + payload_size + 3) / 4;
}
static_assert(kHipcHeaderSize + 4 * dataWords(sizeof(BgTrackInfo)) == kTlsSize);

inline uint32_t decodeRequest(const void* aligned_data, std::size_t words,
                              Command& command, Request& request) {
    if (words != dataWords(sizeof(request))) return result(Error::BadRequest);
    Header header{};
    std::memcpy(&header, aligned_data, sizeof(header));
    if (header.magic != kInMagic || header.version != 0 || header.token != 0) {
        return result(Error::BadRequest);
    }
    std::memcpy(&request, static_cast<const char*>(aligned_data) + sizeof(header), sizeof(request));
    if (!compatible(request.version)) return result(Error::VersionMismatch);
    command = static_cast<Command>(header.command_or_result);
    return 0;
}

inline void encodeReply(void* aligned_data, uint32_t rc, const void* payload, std::size_t size) {
    const Header header{kOutMagic, 0, rc, 0};
    std::memcpy(aligned_data, &header, sizeof(header));
    if (size != 0) std::memcpy(static_cast<char*>(aligned_data) + sizeof(header), payload, size);
}

} // namespace cmif
} // namespace ntv::bg
