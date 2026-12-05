#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "api.hpp"

namespace ntv {

struct UserSettings {
    int quality_index = 2;       // 0..4: standard/higher/exhigh/lossless/hires
    int play_mode = 0;           // 0=Sequential, 1=RepeatOne, 2=Shuffle, 3=Heartbeat
    int player_style = 0;        // 0=Vinyl, 1=Immersive, 2=Lyrics
    bool auto_immersive = true;  // hide the immersive vinyl dock after 8s idle
    int lyric_display = 0;       // 0=All (trans+roman), 1=Trans only, 2=Main only
    int eq_preset = 0;
    int reverb_preset = 0;
    bool quality_refresh = false; // Try the selected stream before cached audio on the next start
};

struct ResumeState {
    Song song;
    int position_ms = 0;
};

namespace storage {

void ensureDir();

UserSettings loadSettings();
void saveSettings(const UserSettings &settings);

std::vector<Song> loadRecent();
void pushRecent(std::vector<Song> &list, const Song &song);
void saveRecent(const std::vector<Song> &list);
void clearRecent();

std::optional<ResumeState> loadResume();
void saveResume(const Song &song, int position_ms, int duration_ms);
void clearResume();

std::vector<std::string> loadSearchHistory();
void pushSearchHistory(std::vector<std::string> &history, const std::string &keyword);
void saveSearchHistory(const std::vector<std::string> &history);
void clearSearchHistory();

} // namespace storage
} // namespace ntv
