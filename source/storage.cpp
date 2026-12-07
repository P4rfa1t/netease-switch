#include "storage.hpp"
#include "atomic_file.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

#include "dsp.hpp"
#include "playback_interaction.hpp"
#include "tv_features.hpp"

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
std::mutex storage_mutex;

bool writeAtomic(const char *path, const std::string &content) {
    std::lock_guard<std::mutex> lock(storage_mutex);
    ensureDir();
    return file::writeAtomic(path, content);
}

FILE *openSaved(const char *path) {
    std::lock_guard<std::mutex> lock(storage_mutex);
    if (auto *stream = std::fopen(path, "rb")) return stream;
    if (errno == ENOENT) return std::fopen((std::string(path) + ".prev").c_str(), "rb");
    return nullptr;
}

void clearSaved(const char *path) {
    std::lock_guard<std::mutex> lock(storage_mutex);
    const std::string base(path);
    std::remove((base + ".tmp").c_str());
    // Clear the backup first so an interrupted clear cannot resurrect old data.
    if (std::remove((base + ".prev").c_str()) == 0 || errno == ENOENT) std::remove(path);
}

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

void appendSongArtistsColumn(std::string &row, const std::vector<SongArtist> &artists) {
    if (!artists.empty()) {
        auto credits = nlohmann::json::array();
        for (const auto &artist : artists) {
            if (artist.id && !artist.name.empty()) credits.push_back({{"id", artist.id}, {"name", artist.name}});
        }
        if (!credits.empty()) {
            const auto column = credits.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            row += '\t';
            row += column;
        }
    }
    row += '\n';
}

void readSongArtists(const std::vector<std::string> &parts, Song &song) {
    if (parts.size() > 6) appendSongArtists(nlohmann::json::parse(parts[6], nullptr, false), song.artists);
}

} // namespace

void ensureDir() {
#ifdef _WIN32
    _mkdir("sdmc:/switch");
    _mkdir(kBaseDir);
#else
    mkdir("sdmc:/switch", 0777);
    mkdir(kBaseDir, 0777);
#endif
}

UserSettings loadSettings() {
    UserSettings s;
    FILE *f = openSaved(kSettingsPath);
    if (f) {
        std::string line;
        while (readLine(f, line)) {
            auto parts = splitTab(line);
            if (parts.size() < 2) continue;
            // Ignore obsolete settings such as player_spectrum.
            if (parts[0] == "quality") s.quality_index = std::clamp(parseInt(parts[1], 2), 0, tv::audio_quality_count - 1);
            else if (parts[0] == "play_mode") s.play_mode = std::clamp(parseInt(parts[1], 0), 0, 3);
            else if (parts[0] == "quality_refresh") s.quality_refresh = parseInt(parts[1], 0) != 0;
            else if (parts[0] == "player_style")
                s.player_style = std::clamp(parseInt(parts[1]), 0, UserSettings::player_style_count - 1);
            else if (parts[0] == "auto_immersive") s.auto_immersive = parseInt(parts[1], 1) != 0;
            else if (parts[0] == "auto_screen_off") {
                const int option = parseInt(parts[1]);
                if (option >= 0 && option < static_cast<int>(playback::screen_off_minutes.size()))
                    s.auto_screen_off = option;
            }
            else if (parts[0] == "lyric_display") s.lyric_display = std::clamp(parseInt(parts[1], 0), 0, 2);
            else if (parts[0] == "eq") s.eq_preset = std::clamp(parseInt(parts[1]), 0, AudioDsp::eq_count);
            else if (parts[0] == "reverb") s.reverb_preset = std::clamp(parseInt(parts[1]), 0, AudioDsp::reverb_count);
        }
        fclose(f);
        return s;
    }

    // Legacy fallback: quality.txt
    f = openSaved(kLegacyQualityPath);
    if (f) {
        int q = 2;
        if (fscanf(f, "%d", &q) == 1) s.quality_index = std::clamp(q, 0, tv::audio_quality_count - 1);
        fclose(f);
    }
    return s;
}

void saveSettings(const UserSettings &s) {
    std::string content;
    const auto append = [&](const char *key, int value) {
        content += key;
        content += '\t';
        content += std::to_string(value);
        content += '\n';
    };
    const int quality = std::clamp(s.quality_index, 0, tv::audio_quality_count - 1);
    append("quality", quality);
    append("play_mode", std::clamp(s.play_mode, 0, 3));
    append("quality_refresh", s.quality_refresh);
    append("eq", std::clamp(s.eq_preset, 0, AudioDsp::eq_count));
    append("reverb", std::clamp(s.reverb_preset, 0, AudioDsp::reverb_count));
    append("player_style", std::clamp(s.player_style, 0, UserSettings::player_style_count - 1));
    append("auto_immersive", s.auto_immersive);
    append("auto_screen_off", std::clamp(s.auto_screen_off, 0,
           static_cast<int>(playback::screen_off_minutes.size()) - 1));
    append("lyric_display", std::clamp(s.lyric_display, 0, 2));
    if (writeAtomic(kSettingsPath, content)) writeAtomic(kLegacyQualityPath, std::to_string(quality) + '\n');
}

std::vector<Song> loadRecent() {
    std::vector<Song> out;
    FILE *f = openSaved(kRecentPath);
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
        readSongArtists(parts, song);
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
    std::string content;
    const size_t limit = std::min(list.size(), kMaxRecent);
    for (size_t i = 0; i < limit; ++i) {
        const auto &s = list[i];
        if (s.id == 0) continue;
        content += std::to_string(s.id) + '\t' + std::to_string(std::max(0, s.duration_ms)) + '\t' +
                   sanitizeField(s.name) + '\t' + sanitizeField(s.artist) + '\t' +
                   sanitizeField(s.cover_url) + '\t' + sanitizeField(s.album);
        appendSongArtistsColumn(content, s.artists);
    }
    writeAtomic(kRecentPath, content);
}

void clearRecent() {
    clearSaved(kRecentPath);
}

std::optional<ResumeState> loadResume() {
    FILE *f = openSaved(kResumePath);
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
    readSongArtists(parts, state.song);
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
    auto content = std::to_string(song.id) + '\t' + std::to_string(position_ms) + '\t' +
                   std::to_string(std::max(0, duration_ms)) + '\t' + sanitizeField(song.name) + '\t' +
                   sanitizeField(song.artist) + '\t' + sanitizeField(song.cover_url);
    appendSongArtistsColumn(content, song.artists);
    writeAtomic(kResumePath, content);
}

void clearResume() {
    clearSaved(kResumePath);
}

std::vector<std::string> loadSearchHistory() {
    std::vector<std::string> out;
    FILE *f = openSaved(kSearchPath);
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
    std::string content;
    const size_t limit = std::min(history.size(), kMaxSearchHistory);
    for (size_t i = 0; i < limit; ++i) {
        if (!history[i].empty()) content += sanitizeField(history[i]) + '\n';
    }
    writeAtomic(kSearchPath, content);
}

void clearSearchHistory() {
    clearSaved(kSearchPath);
}

} // namespace ntv::storage
