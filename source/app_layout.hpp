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
constexpr SDL_Rect top_status_pill{876, 20, 292, 42};
constexpr SDL_Rect top_status_signed_out{876, 20, 201, 42};
constexpr SDL_Rect top_login{1085, 20, 83, 42};
constexpr SDL_Rect back{48, 18, 50, 48};

// Recommend Tab (TAB_RECOMMEND)
constexpr SDL_Rect greeting_bar{48, 92, 1184, 52};
constexpr SDL_Rect recommend_viewport{48, 152, 1184, 556};

struct RecommendationCard {
    SDL_Rect box, cover, eyebrow, title, subtitle;

    constexpr bool spaced() const {
        return cover.w == cover.h && cover.y + cover.h <= box.h &&
            cover.x + cover.w <= eyebrow.x && cover.x + cover.w <= title.x && cover.x + cover.w <= subtitle.x &&
            eyebrow.y + eyebrow.h <= title.y && title.y + title.h <= subtitle.y && subtitle.y + subtitle.h <= box.h &&
            eyebrow.x + eyebrow.w <= box.w && title.x + title.w <= box.w && subtitle.x + subtitle.w <= box.w;
    }
};

constexpr RecommendationCard recommend_resume{
    {0, 0, 376, 124}, {12, 12, 100, 100}, {126, 17, 236, 23}, {126, 45, 236, 34}, {126, 85, 236, 24}
};
constexpr RecommendationCard recommend_banner{
    {0, 0, 376, 136}, {12, 12, 112, 112}, {138, 21, 224, 23}, {138, 52, 224, 34}, {138, 91, 224, 26}
};

// Discover Tab (TAB_DISCOVERY)
constexpr SDL_Rect discover_chips{48, 92, 1184, 58};
constexpr SDL_Rect discover_viewport{48, 158, 1184, 550};

// Mine Tab (TAB_MINE, d8.xml)
constexpr SDL_Rect mine_profile{48, 98, 574, 174};
constexpr SDL_Rect mine_banner{642, 98, 590, 174};
constexpr SDL_Rect mine_banner_dots{642, 277, 590, 10};
constexpr SDL_Rect mine_grid_box{48, 292, 1184, 396};

// Search Tab (TAB_SEARCH_CONTENT)
constexpr SDL_Rect search_bar{48, 94, 408, 50};
constexpr std::array<SDL_Rect, 4> search_types{{
    {464, 94, 92, 50}, {564, 94, 92, 50}, {664, 94, 92, 50}, {764, 94, 92, 50},
}};
constexpr int search_previous_focus = 5;
constexpr int search_next_focus = 6;
constexpr int search_clear_focus = 7;
constexpr SDL_Rect search_prev{864, 96, 68, 46};
constexpr SDL_Rect search_page_label{940, 96, 216, 46};
constexpr SDL_Rect search_next{1164, 96, 68, 46};
constexpr SDL_Rect search_summary{864, 96, 368, 46};
constexpr SDL_Rect search_clear_history{1032, 96, 200, 46};
constexpr SDL_Rect search_viewport{48, 158, 1184, 548};
constexpr SDL_Rect search_suggest_strip{48, 158, 1184, 46};
constexpr SDL_Rect search_results_with_suggestions{48, 216, 1184, 490};
constexpr std::array<SDL_Rect, 2> search_default_columns{{{0, 0, 582, 548}, {602, 0, 582, 548}}};
constexpr int search_suggest_gap = 10;
constexpr int search_default_chip_columns = 2;
constexpr int search_default_chip_step = 58;
constexpr SDL_Rect searchDefaultChip(int index) {
    return {16 + (index % search_default_chip_columns) * 280,
            64 + (index / search_default_chip_columns) * search_default_chip_step, 270, 46};
}
constexpr SDL_Rect searchSuggestion(int index) {
    constexpr int chip_width = (search_suggest_strip.w - 5 * search_suggest_gap) / 6;
    return {index * (chip_width + search_suggest_gap), 0, chip_width, search_suggest_strip.h};
}

// Settings Screen (TVSettingActivity)
constexpr std::array<SDL_Rect, 4> settings_tabs{{
    {301, 18, 156, 48}, {475, 18, 156, 48}, {649, 18, 156, 48}, {823, 18, 156, 48},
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

constexpr Grid mine_tiles{{48, 292, 278, 188}, 4, 2, 24, 20};
constexpr int mine_tile_count = 7;
constexpr Grid cover_grid{{48, 158, 216, 220}, 5, 2, 21, 20};
constexpr Grid song_grid{{48, 158, 574, 86}, 2, 5, 20, 11};
constexpr Grid sub_cover_grid{{48, 168, 216, 220}, 5, 2, 21, 20};
constexpr Grid artist_grid{{48, 168, 178, 224}, 6, 2, 20, 18};
constexpr std::array<SDL_Rect, 2> mine_sections{{{48, 104, 178, 48}, {238, 104, 178, 48}}};

struct GridWindow {
    int first;
    int end;
};

inline GridWindow gridWindow(const Grid &grid, int count, int scroll, int height) {
    const int step = grid.origin.h + grid.gap_y;
    const int first = std::max(0, scroll / step - 1) * grid.columns;
    const int end = ((scroll + height) / step + 2) * grid.columns;
    return {std::min(first, count), std::min(end, count)};
}

struct PlaylistDetail {
    static constexpr int rows = 4;
    static constexpr int per_page = 8;
    static constexpr SDL_Rect header{0, 74, width, 154};
    static constexpr SDL_Rect cover{48, 88, 124, 124};
    static constexpr SDL_Rect title{208, 113, 590, 53};
    static constexpr SDL_Rect track_count{208, 176, 290, 33};
    static constexpr SDL_Rect subscribe{824, 126, 184, 56};
    static constexpr SDL_Rect play_all{1024, 126, 208, 56};
    static constexpr SDL_Rect artist_title{208, 88, 776, 42};
    static constexpr SDL_Rect artist_counts{208, 134, 776, 27};
    static constexpr SDL_Rect artist_brief{208, 164, 776, 55};
    static constexpr std::array<SDL_Rect, 2> artist_tabs{{{1024, 89, 208, 42}, {1024, 137, 208, 42}}};
    static constexpr SDL_Rect artist_play_all{1024, 186, 208, 38};
    static constexpr SDL_Rect artist_album_list{48, 240, 1184, 332};
    static constexpr SDL_Rect artist_album_more{1040, 582, 192, 38};
    static constexpr SDL_Rect artist_album_status{48, 582, 976, 38};
    static constexpr int album_columns = 2;
    static constexpr SDL_Rect album(int index) {
        return {(index % album_columns) * 596, (index / album_columns) * 86, 572, 76};
    }
    static constexpr SDL_Rect previous{476, 582, 96, 38};
    static constexpr SDL_Rect next{708, 582, 96, 38};
    static constexpr SDL_Rect load_more{1040, 582, 192, 38};
    static constexpr SDL_Rect page_label{572, 582, 136, 38};
    static constexpr SDL_Rect now_bar{0, 630, width, 90};
    static constexpr SDL_Rect track(int local) {
        return {48 + (local / rows) * 602, 240 + (local % rows) * 82, 582, 72};
    }
    static int pages(int count) { return (count + per_page - 1) / per_page; }
};

// TV player controls with live effects selection.
enum class Control { Like, Quality, Mode, Previous, Play, Next, Style, Effect, Queue, Count };
constexpr std::array<Control, static_cast<int>(Control::Count)> control_order{
    Control::Like, Control::Quality, Control::Mode,
    Control::Previous, Control::Play, Control::Next,
    Control::Style, Control::Effect, Control::Queue,
};

constexpr std::array<Control, static_cast<int>(Control::Count)> compact_control_order{
    Control::Previous, Control::Play, Control::Next, Control::Like,
    Control::Quality, Control::Mode, Control::Style, Control::Effect, Control::Queue,
};

constexpr int controlIndex(const std::array<Control, static_cast<int>(Control::Count)> &order, Control control) {
    for (int i = 0; i < static_cast<int>(order.size()); ++i) {
        if (order[i] == control) return i;
    }
    return -1;
}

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
        {1114, 638, 48, 42}, // Effect
        {1170, 638, 48, 42}, // Queue
    }}
};

// Fullscreen TV Player bottom dock (@layout/d_ + @layout/n0 + @layout/km)
constexpr Playback player_dock{
    {588, 94, 636, 420}, {88, 544, 1104, 34}, {{
        {88, 606, 62, 58},   // Like
        {166, 606, 86, 58},  // Quality
        {268, 606, 62, 58},  // Mode
        {506, 606, 64, 58},  // Previous
        {604, 599, 72, 72},  // Play
        {710, 606, 64, 58},  // Next
        {968, 606, 64, 58},  // Style
        {1048, 606, 64, 58}, // Effect
        {1128, 606, 64, 58}, // Queue
    }}
};

// Vinyl mode (@layout/dm.xml)
constexpr SDL_Rect disc_vinyl{108, 108, 396, 396};
constexpr SDL_Rect vinyl_stage{12, 12, 576, 588};
constexpr SDL_Rect disc_vinyl_cover = inset(disc_vinyl, 80);
constexpr SDL_Rect tonearm_vinyl{374, 80, 160, 260};
constexpr SDL_Point tonearm_pivot{116, 44};
constexpr SDL_Rect vinyl_artist{588, 165, 636, 42};
constexpr SDL_Rect vinyl_status{588, 210, 450, 32};
constexpr SDL_Rect vinyl_lyrics{588, 250, 636, 266};

// Immersive Vinyl mode (@layout/dq.xml)
constexpr SDL_Rect disc_immersive{455, 64, 370, 370};
constexpr SDL_Rect immersive_stage{350, 0, 584, 524};
constexpr SDL_Rect disc_immersive_cover = inset(disc_immersive, 74);
constexpr SDL_Rect tonearm_immersive{697, 52, 160, 260};
constexpr SDL_Rect immersive_title{240, 452, 800, 39};
constexpr SDL_Rect immersive_lyric{190, 495, 900, 43};
constexpr SDL_Rect clean_immersive_title{240, 484, 800, 39};
constexpr SDL_Rect clean_immersive_lyric{190, 544, 900, 72};

// Pure Lyrics mode (@layout/ds.xml + @layout/ik.xml)
constexpr SDL_Rect full_lyrics_viewport{120, 80, 1040, 368};
constexpr SDL_Rect player_top_bar{0, 0, width, 78};
constexpr SDL_Rect back_title{126, 23, 800, 42};
constexpr SDL_Rect player_more_button{846, 17, 112, 48};
constexpr SDL_Rect pure_mode_button{970, 17, 146, 48};
constexpr SDL_Rect screen_off_button{1128, 17, 108, 48};
constexpr SDL_Rect mini_disc_badge{924, 454, 312, 72};
constexpr SDL_Rect lyric_disc{8, 7, 58, 58};
constexpr SDL_Rect lyric_disc_cover{20, 19, 34, 34};
constexpr SDL_Rect mini_disc_switch{0, 0, 74, mini_disc_badge.h};
constexpr SDL_Rect mini_disc_artist{74, 0, mini_disc_badge.w - 74, mini_disc_badge.h};
constexpr SDL_Rect now_art_clip{6, 4, 46, 46};
constexpr SDL_Rect now_art{2, 2, 42, 42};
constexpr SDL_Rect now_meter{62, 17, 20, 20};

// Slide-over Queue Drawer
constexpr SDL_Rect queue_drawer{772, 72, 468, 616};
constexpr SDL_Rect queue_title{21, 20, 212, 38};
constexpr SDL_Rect queue_handoff{queue_drawer.w - 218, 17, 136, 46};
constexpr SDL_Rect queue_close{queue_drawer.w - 66, 17, 46, 46};
constexpr SDL_Rect control_hint{340, 682, 600, 28};
constexpr SDL_Rect quality_picker{395, 103, 490, 514};
constexpr int quality_rows = 8;
constexpr SDL_Rect qualityRow(int index) {
    return {24, 91 + index * 50, quality_picker.w - 48, 42};
}

constexpr SDL_Rect fall_cover{0, 0, width, height};
constexpr SDL_Rect fall_title{120, 243, 1040, 76};
constexpr SDL_Rect fall_artist{280, 322, 720, 44};
constexpr SDL_Rect fall_lyric{120, 405, 1040, 44};
constexpr SDL_Rect fall_lyric_second{120, 454, 1040, 40};
constexpr int fall_pure_offset = 36;
constexpr int progress_inset = 10;
constexpr int progress_height = 6;
constexpr int chorus_height = 3;

struct ScrollDialog {
    static constexpr SDL_Rect box{260, 70, 760, 580};
    static constexpr SDL_Rect title{24, 18, 500, 40};
    static constexpr SDL_Rect close{626, 17, 110, 44};
    static constexpr SDL_Rect list{16, 72, 728, 446};
    static constexpr SDL_Rect footer{24, 532, 712, 34};
};
constexpr SDL_Rect effects_picker{365, 67, 550, 586};
constexpr std::array<SDL_Rect, 2> effects_tabs{{{24, 68, 247, 46}, {279, 68, 247, 46}}};
constexpr SDL_Rect effects_viewport{16, 126, 518, 396};
constexpr SDL_Rect effects_footer{24, 535, 502, 32};

struct ArtistPicker {
    static constexpr int row_height = 46;
    static constexpr int row_step = 54;
    static constexpr int max_rows = 6;
    static constexpr int panel_width = 490;
    static constexpr int list_top = 70;

    static constexpr SDL_Rect panel(int count) {
        const int h = list_top + 3 * scroll_padding + std::min(count, max_rows) * row_step;
        return {(width - panel_width) / 2, (height - h) / 2, panel_width, h};
    }

    static constexpr SDL_Rect list(int count) {
        return {16, list_top, panel_width - 32, panel(count).h - list_top - scroll_padding};
    }
};

struct MorePicker {
    static constexpr int panel_width = 540;
    static constexpr int list_top = 70;
    static constexpr int row_height = 46;
    static constexpr int row_step = 54;
    static constexpr int max_rows = 7;
    static constexpr SDL_Rect title{24, 18, 492, 40};

    static constexpr SDL_Rect list(int count) {
        return {16, list_top, panel_width - 32, 2 * scroll_padding + std::min(max_rows, count) * row_step};
    }

    static constexpr SDL_Rect panel(int count) {
        const int h = list_top + list(count).h + 16;
        return {(width - panel_width) / 2, (height - h) / 2, panel_width, h};
    }
};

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
static_assert(!intersects(effects_tabs[0], effects_tabs[1]) &&
              effects_tabs[0].y + effects_tabs[0].h < effects_viewport.y &&
              effects_viewport.y + effects_viewport.h < effects_footer.y &&
              effects_footer.y + effects_footer.h < effects_picker.h);
static_assert(disc_vinyl.y + disc_vinyl.h < player_dock.progress.y);
static_assert(vinyl_lyrics.y + vinyl_lyrics.h < player_dock.progress.y);
static_assert(!intersects(disc_vinyl, vinyl_lyrics));
static_assert(!intersects(vinyl_artist, vinyl_status) && !intersects(vinyl_artist, vinyl_lyrics) &&
              !intersects(vinyl_status, vinyl_lyrics) && !intersects(vinyl_artist, player_dock.progress));
static_assert(ArtistPicker::panel(ArtistPicker::max_rows).y > top_height &&
              ArtistPicker::list(ArtistPicker::max_rows).h >=
                  (ArtistPicker::max_rows - 1) * ArtistPicker::row_step + ArtistPicker::row_height + 2 * scroll_padding);
static_assert(greeting_bar.y + greeting_bar.h < recommend_viewport.y &&
              recommend_resume.spaced() && recommend_banner.spaced());
static_assert(discover_chips.y + discover_chips.h < discover_viewport.y &&
              discover_chips.h >= 42 + 2 * scroll_padding);
static_assert(mine_profile.x + mine_profile.w < mine_banner.x &&
              !intersects(navigation[3], top_status_pill) && !intersects(top_status_pill, navigation[4]) &&
              !intersects(navigation[3], top_status_signed_out) &&
              !intersects(top_status_signed_out, top_login) && !intersects(top_login, navigation[4]) &&
              search_bar.x + search_bar.w + 8 == search_types.front().x &&
              search_types[0].x + search_types[0].w + 8 == search_types[1].x &&
              search_types[1].x + search_types[1].w + 8 == search_types[2].x &&
              search_types[2].x + search_types[2].w + 8 == search_types[3].x &&
              search_types.back().x + search_types.back().w + 8 == search_prev.x &&
              search_prev.x + search_prev.w + 8 == search_page_label.x &&
              search_page_label.x + search_page_label.w + 8 == search_next.x &&
              search_next.x + search_next.w == search_viewport.x + search_viewport.w &&
              !intersects(search_types.back(), search_clear_history));
static_assert(mine_profile.y + mine_profile.h < mine_grid_box.y);
static_assert(mine_banner.y + mine_banner.h < mine_banner_dots.y &&
              mine_banner_dots.y + mine_banner_dots.h < mine_grid_box.y);
static_assert(mini_disc_badge.y + mini_disc_badge.h < player_dock.progress.y);
static_assert(!intersects(full_lyrics_viewport, mini_disc_badge) &&
              full_lyrics_viewport.y >= player_top_bar.h &&
              immersive_lyric.y + immersive_lyric.h < player_dock.progress.y);
static_assert(!intersects(back, back_title) && back.x + back.w < player_more_button.x &&
              back.y + back.h <= player_top_bar.h &&
              player_more_button.x + player_more_button.w < pure_mode_button.x &&
              pure_mode_button.x + pure_mode_button.w < screen_off_button.x &&
              screen_off_button.x + screen_off_button.w <= width &&
              player_more_button.y + player_more_button.h <= player_top_bar.h &&
              pure_mode_button.y + pure_mode_button.h <= player_top_bar.h &&
              screen_off_button.y + screen_off_button.h <= player_top_bar.h);
static_assert(!intersects(mini_disc_switch, mini_disc_artist) && !intersects(lyric_disc, mini_disc_artist) &&
              mini_disc_artist.x + mini_disc_artist.w == mini_disc_badge.w);
static_assert(!intersects(now_art_clip, now_meter) &&
              now_meter.x + now_meter.w < now_pill.w && now_art_clip.y + now_art_clip.h < now_pill.h &&
              now_art.x * 2 + now_art.w == now_art_clip.w && now_art.y * 2 + now_art.h == now_art_clip.h);
static_assert(clean_immersive_title.y - disc_immersive.y - disc_immersive.h == 50 &&
              !intersects(clean_immersive_title, clean_immersive_lyric) &&
              clean_immersive_lyric.y + clean_immersive_lyric.h < height);
static_assert(PlaylistDetail::cover.x + PlaylistDetail::cover.w < PlaylistDetail::title.x &&
              PlaylistDetail::title.x + PlaylistDetail::title.w < PlaylistDetail::subscribe.x &&
              PlaylistDetail::subscribe.x + PlaylistDetail::subscribe.w < PlaylistDetail::play_all.x &&
              !intersects(PlaylistDetail::subscribe, PlaylistDetail::track_count) &&
              PlaylistDetail::play_all.x + PlaylistDetail::play_all.w <= width);
static_assert(PlaylistDetail::artist_title.x > PlaylistDetail::cover.x + PlaylistDetail::cover.w &&
              PlaylistDetail::artist_title.y + PlaylistDetail::artist_title.h < PlaylistDetail::artist_counts.y &&
              PlaylistDetail::artist_counts.y + PlaylistDetail::artist_counts.h < PlaylistDetail::artist_brief.y &&
              PlaylistDetail::artist_brief.x + PlaylistDetail::artist_brief.w < PlaylistDetail::artist_tabs[1].x &&
              PlaylistDetail::artist_tabs[0].y + PlaylistDetail::artist_tabs[0].h < PlaylistDetail::artist_tabs[1].y &&
              PlaylistDetail::artist_tabs[1].y + PlaylistDetail::artist_tabs[1].h < PlaylistDetail::artist_play_all.y &&
              PlaylistDetail::artist_play_all.y + PlaylistDetail::artist_play_all.h < PlaylistDetail::artist_album_list.y &&
              PlaylistDetail::artist_brief.y + PlaylistDetail::artist_brief.h < PlaylistDetail::artist_album_list.y &&
              PlaylistDetail::artist_album_list.y + PlaylistDetail::artist_album_list.h < PlaylistDetail::artist_album_more.y &&
              !intersects(PlaylistDetail::artist_album_more, PlaylistDetail::artist_album_status) &&
              PlaylistDetail::artist_album_more.y + PlaylistDetail::artist_album_more.h < PlaylistDetail::now_bar.y);
static_assert(MorePicker::title.y + MorePicker::title.h < MorePicker::list(1).y &&
              MorePicker::row_height < MorePicker::row_step &&
              MorePicker::panel(MorePicker::max_rows).y > 0 &&
              MorePicker::title.x + MorePicker::title.w <= MorePicker::panel_width);
static_assert(search_suggest_strip.y + search_suggest_strip.h < search_results_with_suggestions.y &&
              search_results_with_suggestions.y + search_results_with_suggestions.h == search_viewport.y + search_viewport.h &&
              !intersects(search_default_columns[0], search_default_columns[1]) &&
              search_default_columns[1].x + search_default_columns[1].w == search_viewport.w &&
              searchDefaultChip(11).y + searchDefaultChip(11).h <= search_default_columns[0].h &&
              searchDefaultChip(1).x + searchDefaultChip(1).w <= search_default_columns[0].w &&
              searchSuggestion(5).x + searchSuggestion(5).w <= search_suggest_strip.w);
static_assert(PlaylistDetail::album(1).x + PlaylistDetail::album(1).w + 2 * scroll_padding <=
              PlaylistDetail::artist_album_list.w &&
              !intersects(PlaylistDetail::album(0), PlaylistDetail::album(1)) &&
              !intersects(PlaylistDetail::album(0), PlaylistDetail::album(2)));
static_assert(quality_picker.x >= 0 && quality_picker.y >= 0 &&
              quality_picker.x + quality_picker.w <= width &&
              quality_picker.y + quality_picker.h <= height &&
              qualityRow(quality_rows - 1).y + qualityRow(quality_rows - 1).h < quality_picker.h);
static_assert(fall_title.y > player_top_bar.h &&
              fall_title.y + fall_title.h < fall_artist.y &&
              fall_artist.y + fall_artist.h < fall_lyric.y &&
              fall_lyric.y + fall_lyric.h < fall_lyric_second.y &&
              fall_lyric_second.y + fall_lyric_second.h < player_dock.progress.y - 12);
static_assert(ScrollDialog::box.x >= 0 && ScrollDialog::box.y >= 0 &&
              ScrollDialog::box.x + ScrollDialog::box.w <= width &&
              ScrollDialog::box.y + ScrollDialog::box.h <= height &&
              !intersects(ScrollDialog::title, ScrollDialog::close) &&
              ScrollDialog::close.y + ScrollDialog::close.h < ScrollDialog::list.y &&
              ScrollDialog::list.y + ScrollDialog::list.h < ScrollDialog::footer.y &&
              ScrollDialog::footer.y + ScrollDialog::footer.h <= ScrollDialog::box.h);
static_assert(!intersects(PlaylistDetail::load_more, PlaylistDetail::next) &&
              PlaylistDetail::load_more.y + PlaylistDetail::load_more.h < PlaylistDetail::now_bar.y &&
              mine_tiles.cell(3, 0).x + mine_tiles.origin.w <= width &&
              mine_tiles.cell(mine_tile_count - 1, 0).y + mine_tiles.origin.h <= height);
static_assert(PlaylistDetail::track(3).y + PlaylistDetail::track(3).h < PlaylistDetail::previous.y);
static_assert(PlaylistDetail::previous.y + PlaylistDetail::previous.h < PlaylistDetail::now_bar.y);

} // namespace ntv::layout
