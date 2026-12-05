#pragma once

#include <algorithm>
#include <array>
#include <string>

#include <SDL2/SDL_rect.h>

namespace ntv::layout {

constexpr int width = 1280;
constexpr int height = 720;
constexpr int top_height = 84;
constexpr int scroll_padding = 8;

// Official TV Top Bar (af.xml / e8.xml): Left pill, Center 4 tabs, Right status + settings gear
constexpr SDL_Rect now_pill{44, 14, 316, 54};
constexpr std::array<SDL_Rect, 5> navigation{{
    {412, 14, 108, 54}, // 推荐
    {528, 14, 108, 54}, // 发现
    {644, 14, 108, 54}, // 我的
    {760, 14, 108, 54}, // 搜索
    {1184, 16, 52, 50}, // 设置 (gear icon)
}};
constexpr SDL_Rect top_status_pill{896, 20, 272, 42};
constexpr SDL_Rect top_status_signed_out{896, 20, 169, 42};
constexpr SDL_Rect top_login{1075, 20, 93, 42};
constexpr SDL_Rect back{48, 18, 50, 48};

// Recommend Tab (TAB_RECOMMEND)
constexpr SDL_Rect greeting_bar{48, 92, 1184, 52};
constexpr SDL_Rect recommend_viewport{48, 152, 1184, 556};

// Discover Tab (TAB_DISCOVERY)
constexpr SDL_Rect discover_chips{48, 92, 1184, 58};
constexpr SDL_Rect discover_viewport{48, 158, 1184, 550};

// Mine Tab (TAB_MINE, d8.xml)
constexpr SDL_Rect mine_profile{48, 98, 574, 174};
constexpr SDL_Rect mine_banner{642, 98, 590, 174};
constexpr SDL_Rect mine_banner_dots{642, 277, 590, 10};
constexpr SDL_Rect mine_grid_box{48, 292, 1184, 396};

// Search Tab (TAB_SEARCH_CONTENT)
constexpr SDL_Rect search_bar{48, 94, 520, 50};
constexpr std::array<SDL_Rect, 3> search_types{{
    {584, 94, 92, 50}, {684, 94, 92, 50}, {784, 94, 92, 50},
}};
constexpr SDL_Rect search_prev{883, 96, 69, 46};
constexpr SDL_Rect search_page_label{956, 96, 200, 46};
constexpr SDL_Rect search_next{1161, 96, 71, 46};
constexpr SDL_Rect search_viewport{48, 158, 1184, 548};

// Settings Screen (TVSettingActivity)
constexpr std::array<SDL_Rect, 3> settings_tabs{{
    {388, 18, 156, 48}, {562, 18, 156, 48}, {736, 18, 156, 48},
}};
constexpr SDL_Rect settings_viewport{120, 96, 1040, 596};

// Login QR
constexpr SDL_Rect refresh_qr{520, 600, 240, 48};

inline constexpr SDL_Rect inset(SDL_Rect r, int n) {
    return {r.x + n, r.y + n, r.w - 2 * n, r.h - 2 * n};
}

inline constexpr bool intersects(SDL_Rect a, SDL_Rect b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

struct Grid {
    SDL_Rect origin;
    int columns, rows, gap_x, gap_y;

    int rowCount(int count) const { return (count + columns - 1) / columns; }
    int maxFirst(int count) const { return std::max(0, rowCount(count) - rows); }
    constexpr SDL_Rect cell(int index, int first_row) const {
        return {origin.x + (index % columns) * (origin.w + gap_x),
                origin.y + (index / columns - first_row) * (origin.h + gap_y),
                origin.w, origin.h};
    }
};

constexpr Grid mine_tiles{{48, 292, 378, 188}, 3, 2, 25, 20};
constexpr Grid cover_grid{{48, 158, 216, 220}, 5, 2, 21, 20};
constexpr Grid song_grid{{48, 158, 574, 86}, 2, 5, 20, 11};
constexpr Grid sub_cover_grid{{48, 168, 216, 220}, 5, 2, 21, 20};
constexpr Grid artist_grid{{48, 168, 178, 224}, 6, 2, 20, 18};
constexpr std::array<SDL_Rect, 2> mine_sections{{{48, 104, 178, 48}, {238, 104, 178, 48}}};

struct PlaylistDetail {
    static constexpr int rows = 4;
    static constexpr int per_page = 8;
    static constexpr SDL_Rect header{0, 74, width, 154};
    static constexpr SDL_Rect cover{48, 88, 124, 124};
    static constexpr SDL_Rect play_all{1024, 126, 208, 56};
    static constexpr SDL_Rect previous{476, 582, 96, 38};
    static constexpr SDL_Rect next{708, 582, 96, 38};
    static constexpr SDL_Rect page_label{572, 582, 136, 38};
    static constexpr SDL_Rect now_bar{0, 630, width, 90};
    static constexpr SDL_Rect track(int local) {
        return {48 + (local / rows) * 602, 240 + (local % rows) * 82, 582, 72};
    }
    static int pages(int count) { return (count + per_page - 1) / per_page; }
};

// Official TV Player controls (@layout/km: 8 buttons)
enum class Control { Like, Quality, Mode, Previous, Play, Next, Style, Queue, Count };
constexpr std::array<Control, 8> control_order{
    Control::Like, Control::Quality, Control::Mode,
    Control::Previous, Control::Play, Control::Next,
    Control::Style, Control::Queue,
};

constexpr std::array<Control, 8> compact_control_order{
    Control::Previous, Control::Play, Control::Next, Control::Like,
    Control::Quality, Control::Mode, Control::Style, Control::Queue,
};

struct Playback {
    SDL_Rect identity;
    SDL_Rect progress;
    std::array<SDL_Rect, static_cast<int>(Control::Count)> buttons;

    constexpr SDL_Rect button(Control control) const { return buttons[static_cast<int>(control)]; }
};

// Compact bottom bar on Playlist Detail screen
constexpr Playback compact{
    {48, 639, 578, 68}, {646, 684, 586, 28}, {{
        {868, 638, 46, 42},  // Like
        {922, 638, 72, 42},  // Quality
        {1002, 638, 48, 42}, // Mode
        {648, 638, 46, 42},  // Previous
        {702, 636, 56, 46},  // Play
        {766, 638, 46, 42},  // Next
        {1058, 638, 48, 42}, // Style
        {1114, 638, 48, 42}, // Queue
    }}
};

// Fullscreen TV Player bottom dock (@layout/d_ + @layout/n0 + @layout/km)
constexpr Playback player_dock{
    {588, 94, 636, 420}, {88, 544, 1104, 34}, {{
        {88, 606, 62, 58},   // Like
        {166, 606, 94, 58},  // Quality
        {276, 606, 62, 58},  // Mode
        {506, 606, 64, 58},  // Previous
        {604, 599, 72, 72},  // Play
        {710, 606, 64, 58},  // Next
        {1044, 606, 68, 58}, // Style
        {1128, 606, 64, 58}, // Queue
    }}
};

// Vinyl mode (@layout/dm.xml)
constexpr SDL_Rect disc_vinyl{108, 108, 396, 396};
constexpr SDL_Rect vinyl_stage{12, 12, 576, 588};
constexpr SDL_Rect disc_vinyl_cover = inset(disc_vinyl, 80);
constexpr SDL_Rect tonearm_vinyl{374, 80, 160, 260};
constexpr SDL_Point tonearm_pivot{116, 44};
constexpr SDL_Rect vinyl_lyrics{588, 250, 636, 266};

// Immersive Vinyl mode (@layout/dq.xml)
constexpr SDL_Rect disc_immersive{455, 64, 370, 370};
constexpr SDL_Rect immersive_stage{350, 0, 584, 524};
constexpr SDL_Rect disc_immersive_cover = inset(disc_immersive, 74);
constexpr SDL_Rect tonearm_immersive{697, 52, 160, 260};
constexpr SDL_Rect immersive_title{240, 442, 800, 39};
constexpr SDL_Rect immersive_lyric{190, 488, 900, 42};

// Pure Lyrics mode (@layout/ds.xml + @layout/ik.xml)
constexpr SDL_Rect full_lyrics_viewport{120, 80, 1040, 368};
constexpr SDL_Rect clean_lyrics_viewport{120, 24, 1040, 672};
constexpr SDL_Rect pure_lyrics_button{1070, 17, 166, 48};
constexpr SDL_Rect mini_disc_badge{924, 454, 312, 72};
constexpr SDL_Rect lyric_disc{8, 7, 58, 58};
constexpr SDL_Rect lyric_disc_cover{20, 19, 34, 34};

// Slide-over Queue Drawer
constexpr SDL_Rect queue_drawer{772, 72, 468, 616};
constexpr SDL_Rect control_hint{340, 682, 600, 28};
constexpr SDL_Rect quality_picker{395, 150, 490, 420};

constexpr bool playbackSpaced(const Playback &playback) {
    if (intersects(playback.identity, playback.progress)) return false;
    for (size_t i = 0; i < playback.buttons.size(); ++i) {
        if (intersects(playback.buttons[i], playback.progress) ||
            intersects(playback.buttons[i], playback.identity)) {
            return false;
        }
        for (size_t j = i + 1; j < playback.buttons.size(); ++j) {
            if (intersects(playback.buttons[i], playback.buttons[j])) return false;
        }
    }
    return true;
}

static_assert(playbackSpaced(compact) && playbackSpaced(player_dock));
static_assert(disc_vinyl.y + disc_vinyl.h < player_dock.progress.y);
static_assert(vinyl_lyrics.y + vinyl_lyrics.h < player_dock.progress.y);
static_assert(!intersects(disc_vinyl, vinyl_lyrics));
static_assert(greeting_bar.y + greeting_bar.h < recommend_viewport.y);
static_assert(discover_chips.y + discover_chips.h < discover_viewport.y &&
              discover_chips.h >= 42 + 2 * scroll_padding);
static_assert(mine_profile.x + mine_profile.w < mine_banner.x &&
              !intersects(top_status_signed_out, top_login) && !intersects(top_login, navigation[4]) &&
              !intersects(search_types[2], search_prev) && !intersects(search_prev, search_page_label) &&
              !intersects(search_page_label, search_next));
static_assert(mine_profile.y + mine_profile.h < mine_grid_box.y);
static_assert(mine_banner.y + mine_banner.h < mine_banner_dots.y &&
              mine_banner_dots.y + mine_banner_dots.h < mine_grid_box.y);
static_assert(mini_disc_badge.y + mini_disc_badge.h < player_dock.progress.y);
static_assert(!intersects(full_lyrics_viewport, mini_disc_badge) &&
              immersive_lyric.y + immersive_lyric.h < player_dock.progress.y &&
              clean_lyrics_viewport.y * 2 + clean_lyrics_viewport.h == height);
static_assert(PlaylistDetail::track(3).y + PlaylistDetail::track(3).h < PlaylistDetail::previous.y);
static_assert(PlaylistDetail::previous.y + PlaylistDetail::previous.h < PlaylistDetail::now_bar.y);

} // namespace ntv::layout
