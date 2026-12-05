#include "storage.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

#include "dsp.hpp"

namespace ntv::storage {
namespace {

constexpr const char *kBaseDir = "sdmc:/switch/netease-switch";
constexpr const char *kSettingsPath = "sdmc:/switch/netease-switch/settings.tsv";
constexpr const char *kLegacyQualityPath = "sdmc:/switch/netease-switch/quality.txt";
constexpr const char *kRecentPath = "sdmc:/switch/netease-switch/recent.tsv";
constexpr const char *kResumePath = "sdmc:/switch/netease-switch/resume.tsv";
constexpr const char *kSearchPath = "sdmc:/switch/netease-switch/search_history.txt";
constexpr size_t kMaxRecent = 100;
constexpr size_t kMaxSearchHistory = 12;

std::string sanitizeField(const std::string &in) {
    std::string out;
    out.reserve(in.size());
    for (char c : in) {
        if (c == '\t' || c == '\r' || c == '\n') out.push_back(' ');
        else out.push_back(c);
    }
    return out;
}

std::vector<std::string> splitTab(const std::string &line) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= line.size()) {
        const size_t tab = line.find('\t', start);
        if (tab == std::string::npos) {
            parts.push_back(line.substr(start));
            break;
        }
        parts.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return parts;
}

bool readLine(FILE *f, std::string &out) {
    out.clear();
    char buf[512];
    bool any = false;
    while (fgets(buf, sizeof(buf), f)) {
        any = true;
        out.append(buf);
        if (!out.empty() && out.back() == '\n') break;
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return any;
}

uint64_t parseU64(const std::string &s) {
    uint64_t v = 0;
    if (s.empty()) return 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    return (r.ec == std::errc{} && r.ptr == s.data() + s.size()) ? v : 0;
}

int parseInt(const std::string &s, int fallback = 0) {
    int v = fallback;
    if (s.empty()) return fallback;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    return (r.ec == std::errc{} && r.ptr == s.data() + s.size()) ? v : fallback;
}

} // namespace

void ensureDir() {
    mkdir("sdmc:/switch", 0777);
    mkdir(kBaseDir, 0777);
}

UserSettings loadSettings() {
    UserSettings s;
    FILE *f = fopen(kSettingsPath, "rb");
    if (f) {
        std::string line;
        while (readLine(f, line)) {
            auto parts = splitTab(line);
            if (parts.size() < 2) continue;
            if (parts[0] == "quality") s.quality_index = std::clamp(parseInt(parts[1], 2), 0, 4);
            else if (parts[0] == "play_mode") s.play_mode = std::clamp(parseInt(parts[1], 0), 0, 3);
            else if (parts[0] == "quality_refresh") s.quality_refresh = parseInt(parts[1], 0) != 0;
            else if (parts[0] == "player_style") s.player_style = std::clamp(parseInt(parts[1], 0), 0, 2);
            else if (parts[0] == "auto_immersive") s.auto_immersive = parseInt(parts[1], 1) != 0;
            else if (parts[0] == "lyric_display") s.lyric_display = std::clamp(parseInt(parts[1], 0), 0, 2);
            else if (parts[0] == "eq") s.eq_preset = std::clamp(parseInt(parts[1]), 0, AudioDsp::eq_count);
            else if (parts[0] == "reverb") s.reverb_preset = std::clamp(parseInt(parts[1]), 0, AudioDsp::reverb_count);
        }
        fclose(f);
        return s;
    }

    // Legacy fallback: quality.txt
    f = fopen(kLegacyQualityPath, "rb");
    if (f) {
        int q = 2;
        if (fscanf(f, "%d", &q) == 1) s.quality_index = std::clamp(q, 0, 4);
        fclose(f);
    }
    return s;
}

void saveSettings(const UserSettings &s) {
    ensureDir();
    FILE *f = fopen(kSettingsPath, "wb");
    if (!f) return;
    fprintf(f, "quality\t%d\n", std::clamp(s.quality_index, 0, 4));
    fprintf(f, "play_mode\t%d\n", std::clamp(s.play_mode, 0, 3));
    fprintf(f, "quality_refresh\t%d\n", static_cast<int>(s.quality_refresh));
    fprintf(f, "eq\t%d\n", std::clamp(s.eq_preset, 0, AudioDsp::eq_count));
    fprintf(f, "reverb\t%d\n", std::clamp(s.reverb_preset, 0, AudioDsp::reverb_count));
    fprintf(f, "player_style\t%d\n", std::clamp(s.player_style, 0, 2));
    fprintf(f, "auto_immersive\t%d\n", s.auto_immersive ? 1 : 0);
    fprintf(f, "lyric_display\t%d\n", std::clamp(s.lyric_display, 0, 2));
    fclose(f);

    FILE *legacy = fopen(kLegacyQualityPath, "wb");
    if (legacy) {
        fprintf(legacy, "%d\n", std::clamp(s.quality_index, 0, 4));
        fclose(legacy);
    }
}

std::vector<Song> loadRecent() {
    std::vector<Song> out;
    FILE *f = fopen(kRecentPath, "rb");
    if (!f) return out;
    std::string line;
    while (out.size() < kMaxRecent && readLine(f, line)) {
        auto parts = splitTab(line);
        if (parts.size() < 4) continue;
        Song song;
        song.id = parseU64(parts[0]);
        song.duration_ms = std::max(0, parseInt(parts[1], 0));
        song.name = parts[2];
        song.artist = parts[3];
        if (parts.size() >= 5) song.cover_url = parts[4];
        if (parts.size() >= 6) song.album = parts[5];
        if (song.id != 0 && !song.name.empty()) out.push_back(std::move(song));
    }
    fclose(f);
    return out;
}

void pushRecent(std::vector<Song> &list, const Song &song) {
    if (song.id == 0) return;
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const Song &item) { return item.id == song.id; }),
               list.end());
    list.insert(list.begin(), song);
    if (list.size() > kMaxRecent) list.resize(kMaxRecent);
    saveRecent(list);
}

void saveRecent(const std::vector<Song> &list) {
    ensureDir();
    FILE *f = fopen(kRecentPath, "wb");
    if (!f) return;
    const size_t limit = std::min(list.size(), kMaxRecent);
    for (size_t i = 0; i < limit; ++i) {
        const auto &s = list[i];
        if (s.id == 0) continue;
        fprintf(f, "%llu\t%d\t%s\t%s\t%s\t%s\n",
                static_cast<unsigned long long>(s.id),
                std::max(0, s.duration_ms),
                sanitizeField(s.name).c_str(),
                sanitizeField(s.artist).c_str(),
                sanitizeField(s.cover_url).c_str(),
                sanitizeField(s.album).c_str());
    }
    fclose(f);
}

void clearRecent() {
    remove(kRecentPath);
}

std::optional<ResumeState> loadResume() {
    FILE *f = fopen(kResumePath, "rb");
    if (!f) return std::nullopt;
    std::string line;
    const bool ok = readLine(f, line);
    fclose(f);
    if (!ok) return std::nullopt;
    auto parts = splitTab(line);
    if (parts.size() < 5) return std::nullopt;
    ResumeState state;
    state.song.id = parseU64(parts[0]);
    state.position_ms = parseInt(parts[1], 0);
    state.song.duration_ms = std::max(0, parseInt(parts[2], 0));
    state.song.name = parts[3];
    state.song.artist = parts[4];
    if (parts.size() >= 6) state.song.cover_url = parts[5];
    if (state.song.id == 0 || state.position_ms < 3000 || state.song.name.empty()) {
        return std::nullopt;
    }
    return state;
}

void saveResume(const Song &song, int position_ms, int duration_ms) {
    if (song.id == 0 || position_ms < 3000 || (duration_ms > 0 && duration_ms - position_ms < 5000)) {
        clearResume();
        return;
    }
    ensureDir();
    FILE *f = fopen(kResumePath, "wb");
    if (!f) return;
    fprintf(f, "%llu\t%d\t%d\t%s\t%s\t%s\n",
            static_cast<unsigned long long>(song.id),
            position_ms,
            std::max(0, duration_ms),
            sanitizeField(song.name).c_str(),
            sanitizeField(song.artist).c_str(),
            sanitizeField(song.cover_url).c_str());
    fclose(f);
}

void clearResume() {
    remove(kResumePath);
}

std::vector<std::string> loadSearchHistory() {
    std::vector<std::string> out;
    FILE *f = fopen(kSearchPath, "rb");
    if (!f) return out;
    std::string line;
    while (out.size() < kMaxSearchHistory && readLine(f, line)) {
        if (!line.empty()) out.push_back(std::move(line));
    }
    fclose(f);
    return out;
}

void pushSearchHistory(std::vector<std::string> &history, const std::string &keyword) {
    const std::string clean = sanitizeField(keyword);
    if (clean.empty()) return;
    history.erase(std::remove(history.begin(), history.end(), clean), history.end());
    history.insert(history.begin(), clean);
    if (history.size() > kMaxSearchHistory) history.resize(kMaxSearchHistory);
    saveSearchHistory(history);
}

void saveSearchHistory(const std::vector<std::string> &history) {
    ensureDir();
    FILE *f = fopen(kSearchPath, "wb");
    if (!f) return;
    const size_t limit = std::min(history.size(), kMaxSearchHistory);
    for (size_t i = 0; i < limit; ++i) {
        if (!history[i].empty()) fprintf(f, "%s\n", sanitizeField(history[i]).c_str());
    }
    fclose(f);
}

void clearSearchHistory() {
    remove(kSearchPath);
}

} // namespace ntv::storage
