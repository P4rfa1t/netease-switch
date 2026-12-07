#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "json.hpp"

namespace ntv {
enum class PlayerStyle { Vinyl, Immersive, Lyrics, FallCover = 3 };
}

namespace ntv::tv {

inline constexpr char atmosphere_category[] = "氛围漫游";
inline constexpr char atmosphere_tag[] = "氛围";

enum class AudioQuality { Standard, Higher, Exhigh, Lossless, Hires, Jyeffect, Sky, Jymaster };

struct QualityOption {
    const char *level;
    const char *label;
    int legacy_bitrate;
};

inline constexpr QualityOption audio_qualities[]{
    {"standard", "标准", 128000},
    {"higher", "较高", 192000},
    {"exhigh", "极高", 320000},
    {"lossless", "无损", 999000},
    {"hires", "高解析度无损", 1999000},
    {"jyeffect", "高清臻音", 320000},
    {"sky", "沉浸环绕声", 320000},
    {"jymaster", "超清母带", 320000},
};
inline constexpr int audio_quality_count = sizeof(audio_qualities) / sizeof(audio_qualities[0]);

inline int nextPageOffset(int offset, std::size_t count) {
    offset = std::max(0, offset);
    return offset + static_cast<int>(std::min(count, static_cast<std::size_t>(INT32_MAX - offset)));
}

inline std::pair<int, int> chorusPixels(int start_ms, int end_ms, double duration_ms, int width) {
    if (start_ms < 0 || end_ms <= start_ms || end_ms > duration_ms ||
        !std::isfinite(duration_ms) || width <= 0) return {0, 0};
    const int start = static_cast<int>(std::floor(start_ms / duration_ms * width));
    const int end = static_cast<int>(std::ceil(end_ms / duration_ms * width));
    return {start, end - start};
}

inline bool vipSong(int fee) { return fee == 1; }

inline int scrobbleSeconds(double played, bool finished) {
    if (!std::isfinite(played) || played <= 0 || (!finished && played < 30)) return 0;
    return static_cast<int>(std::clamp(played, 1.0, static_cast<double>(INT32_MAX)));
}

inline constexpr int player_style_count = static_cast<int>(PlayerStyle::FallCover) + 1;
inline constexpr int nextPlayerStyle(int style) { return (style + 1) % player_style_count; }

class SleepTimer {
public:
    enum class Mode { Off, TrackEnd, Minutes15, Minutes30, Minutes60 };
    static constexpr int mode_count = 5;

    Mode mode() const { return mode_; }

    void set(Mode mode, double now) {
        int seconds = 0;
        switch (mode) {
        case Mode::Off:
        case Mode::TrackEnd: break;
        case Mode::Minutes15: seconds = 15 * 60; break;
        case Mode::Minutes30: seconds = 30 * 60; break;
        case Mode::Minutes60: seconds = 60 * 60; break;
        default: mode = Mode::Off; break;
        }
        mode_ = mode;
        deadline_ = now + seconds;
    }

    int remainingSeconds(double now) const {
        if (!timed()) return 0;
        return static_cast<int>(std::ceil(std::clamp(deadline_ - now, 0.0, 3600.0)));
    }

    static std::string formatRemaining(int seconds) {
        seconds = std::max(0, seconds);
        const int minutes = seconds / 60;
        const auto twoDigits = [](int value) {
            return (value < 10 ? "0" : "") + std::to_string(value);
        };
        if (minutes >= 60)
            return std::to_string(minutes / 60) + ":" + twoDigits(minutes % 60) + ":" + twoDigits(seconds % 60);
        return twoDigits(minutes) + ":" + twoDigits(seconds % 60);
    }

    bool tick(double now) {
        if (!timed() || now < deadline_) return false;
        mode_ = Mode::Off;
        return true;
    }

    bool onTrackFinished() {
        if (mode_ != Mode::TrackEnd) return false;
        mode_ = Mode::Off;
        return true;
    }

private:
    bool timed() const { return mode_ >= Mode::Minutes15; }
    Mode mode_ = Mode::Off;
    double deadline_ = 0;
};

inline const nlohmann::json &field(const nlohmann::json &value, const char *key) {
    static const nlohmann::json missing;
    if (!value.is_object()) return missing;
    const auto found = value.find(key);
    return found == value.end() ? missing : *found;
}

inline std::string trimKeyword(const std::string &value) {
    const auto start = value.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return {};
    return value.substr(start, value.find_last_not_of(" \t\r\n") - start + 1);
}

inline void appendKeywords(const nlohmann::json &items, std::vector<std::string> &out,
                           std::size_t limit, const std::string &exclude = {}) {
    if (!items.is_array()) return;
    for (const auto &item : items) {
        if (out.size() >= limit) break;
        std::string word;
        if (item.is_string()) word = trimKeyword(item.get_ref<const std::string &>());
        else for (const char *key : {"keyword", "searchWord", "realkeyword", "realKeyword", "first", "word", "name", "showKeyword"}) {
            const auto &value = field(item, key);
            if (!value.is_string()) continue;
            word = trimKeyword(value.get_ref<const std::string &>());
            if (!word.empty()) break;
        }
        if (!word.empty() && word != exclude && std::find(out.begin(), out.end(), word) == out.end())
            out.push_back(std::move(word));
    }
}

inline constexpr std::size_t search_hot_minimum = 8;
inline constexpr std::size_t search_hot_limit = 10;

inline void appendSearchKeywords(const nlohmann::json &response, std::vector<std::string> &out,
                                 std::size_t limit, const std::string &exclude = {}) {
    appendKeywords(field(field(response, "data"), "itemList"), out, limit, exclude);
    for (const auto *wrapper : {&response, &field(response, "data"), &field(response, "result")}) {
        if (out.size() >= limit) break;
        appendKeywords(*wrapper, out, limit, exclude);
        for (const char *key : {"keywords", "keywordList", "searchWords", "hotList", "hotSearchList",
                                "suggestions", "suggestList", "allMatch", "hots", "list", "items", "chartList"})
            appendKeywords(field(*wrapper, key), out, limit, exclude);
    }
}

inline std::vector<std::string> parseSearchKeywords(const nlohmann::json &response, std::size_t limit,
                                                    const std::string &exclude = {}) {
    std::vector<std::string> out;
    appendSearchKeywords(response, out, limit, exclude);
    return out;
}

inline bool fmNeedsMore(std::size_t count, int current) {
    return current >= 0 && static_cast<std::size_t>(current) < count &&
        count - static_cast<std::size_t>(current) - 1 <= 2;
}

// Song and other queue entries only need a nonzero id member.
template<class Entry>
std::size_t appendUniqueById(std::vector<Entry> &queue, std::vector<Entry> &batch, std::size_t limit = SIZE_MAX) {
    std::set<uint64_t> seen;
    for (const auto &entry : queue) seen.insert(entry.id);
    const auto start = queue.size();
    for (auto &entry : batch) {
        if (queue.size() >= limit) break;
        if (entry.id && seen.insert(entry.id).second) queue.push_back(std::move(entry));
    }
    return queue.size() - start;
}

} // namespace ntv::tv
