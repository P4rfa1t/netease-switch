#include "app.hpp"

#include <algorithm>
#include <new>

#include "util.hpp"

namespace ntv {

void App::loadLyrics(uint64_t song_id) {
    lyrics_song_ = song_id;
    lyrics_.clear();
    ++lyric_revision_;
    lyrics_status_ = LyricsStatus::Unloaded;
    if (!lyric_thread_running_) {
        Result rc = threadCreate(&lyric_thread_, &App::lyricThreadEntry, this, nullptr, 256 * 1024, 0x3B, -2);
        if (R_SUCCEEDED(rc)) {
            rc = threadStart(&lyric_thread_);
            if (R_FAILED(rc)) threadClose(&lyric_thread_);
        }
        if (R_FAILED(rc)) {
            logf("[lyrics] thread startup failed: 0x%x", rc);
            lyrics_status_ = LyricsStatus::Failed;
            return;
        }
        lyric_thread_running_ = true;
    }
    {
        std::lock_guard<std::mutex> lock(lyric_mutex_);
        lyric_cancel_ = true;
        lyric_result_.reset();
        lyric_request_ = LyricsRequest{song_id, ++lyric_serial_, api_.deviceId(), api_.musicU()};
    }
    lyric_cv_.notify_one();
}

void App::lyricThreadEntry(void *arg) {
    static_cast<App *>(arg)->lyricWorkerMain();
}

void App::lyricWorkerMain() {
    HttpClient http;
    for (;;) {
        LyricsRequest request;
        {
            std::unique_lock<std::mutex> lock(lyric_mutex_);
            lyric_cv_.wait(lock, [&] { return lyric_stopping_ || lyric_request_.has_value(); });
            if (lyric_stopping_) return;
            request = std::move(*lyric_request_);
            lyric_request_.reset();
            lyric_cancel_ = false;
        }
        LyricsResult result{request.serial, LyricsStatus::Failed, {}};
        try {
            NetEaseApi api(http, std::move(request.device), std::move(request.session));
            bool instrumental = false;
            std::string text, translation, roman;
            if (api.lyricFull(request.song_id, text, translation, roman, instrumental, &lyric_cancel_)) {
                if (instrumental) result.status = LyricsStatus::Instrumental;
                else if (!lyric_cancel_) {
                    result.lines = parseLyrics(text, translation, roman);
                    result.status = result.lines.empty() ? LyricsStatus::Empty : LyricsStatus::Loaded;
                }
            }
        } catch (const std::bad_alloc &) {
            logf("[lyrics] insufficient memory for response");
        }
        std::lock_guard<std::mutex> lock(lyric_mutex_);
        if (!lyric_cancel_) lyric_result_ = std::move(result);
    }
}

void App::pollLyricsResult() {
    std::optional<LyricsResult> result;
    {
        std::lock_guard<std::mutex> lock(lyric_mutex_);
        result.swap(lyric_result_);
    }
    if (!result || result->serial != lyric_serial_ || lyrics_song_ != playing_id_) return;
    lyrics_status_ = result->status;
    ++lyric_revision_;
    lyrics_ = std::move(result->lines);
}

int App::currentLyric(double position) const {
    const auto next = std::upper_bound(lyrics_.begin(), lyrics_.end(), position,
                                       [](double time, const auto &line) { return time < line.time; });
    return static_cast<int>(next - lyrics_.begin()) - 1;
}

const char *App::lyricMessage() const {
    if (!playing_id_) return serial_play_pending_ ? "正在获取播放地址…" : "暂无歌词";
    if (lyrics_song_ != playing_id_) return "正在加载歌词…";
    switch (lyrics_status_) {
    case LyricsStatus::Unloaded: return "正在加载歌词…";
    case LyricsStatus::Failed: return "歌词加载失败";
    case LyricsStatus::Instrumental: return "纯音乐，请欣赏";
    case LyricsStatus::Empty: return "暂无歌词";
    case LyricsStatus::Loaded: return "";
    }
    return "";
}

} // namespace ntv
