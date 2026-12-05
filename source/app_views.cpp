#include "app.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "util.hpp"

namespace ntv {
namespace {

constexpr std::array<const char *, 5> quality_short{"128K", "192K", "320K", "无损", "Hi-Res"};
constexpr std::array<const char *, 5> quality_full{"标准 128K", "较高 192K", "极高 320K", "无损 FLAC", "Hi-Res"};
constexpr std::array<const char *, 3> style_names{"黑胶模式", "沉浸黑胶", "纯歌词模式"};
constexpr unsigned kMiniLyrics = 21;

std::string timeLabel(double seconds) {
    const auto ticks = static_cast<unsigned>(std::isfinite(seconds) ? std::clamp(seconds, 0.0, 359999.0) : 0.0);
    char value[16];
    snprintf(value, sizeof(value), "%02u:%02u", ticks / 60, ticks % 60);
    return value;
}

void lyricHighlightStyle(lv_obj_t *label) {
    lv_obj_set_style_text_color(label, lv_color_hex(0xffe4ec), LV_PART_SELECTED);
    lv_obj_set_style_bg_color(label, lv_color_hex(0x673149), LV_PART_SELECTED);
}

const char *modeIcon(PlayMode mode) {
    if (mode == PlayMode::Heartbeat) return "heart_mode";
    if (mode == PlayMode::RepeatOne) return "mode_one";
    if (mode == PlayMode::Shuffle) return "mode_shuffle";
    return "mode_seq";
}

} // namespace

const char *App::modeLabel() const {
    if (settings_.play_mode == static_cast<int>(PlayMode::Heartbeat)) return "心动模式";
    if (settings_.play_mode == static_cast<int>(PlayMode::RepeatOne)) return "单曲循环";
    if (settings_.play_mode == static_cast<int>(PlayMode::Shuffle)) return "随机播放";
    return "顺序播放";
}

const char *App::styleLabel() const { return style_names[settings_.player_style]; }
const char *App::qualityShortLabel(int index) const { return quality_short[index]; }
const char *App::qualityFullLabel(int index) const { return quality_full[index]; }

const char *App::playbackLabel(Player::State state) const {
    switch (state) {
    case Player::State::Idle: return "未在播放";
    case Player::State::Loading: return "缓冲中";
    case Player::State::Playing: return "正在播放";
    case Player::State::Paused: return "已暂停";
    case Player::State::Finished: return "播放结束";
    case Player::State::Error: return "播放失败";
    }
    return "";
}

void App::buildPlaylistView() {
    using P = layout::PlaylistDetail;
    auto *root = view_.root;
    view_.background = tv::panel(root, {0, 0, 1280, P::header.y + P::header.h});
    tv::gradient(view_.background, 0x2d2531, tv::bg);
    buildBack(root, tracks_kind_label_.c_str());
    makeArtwork(root, P::cover, tracks_cover_, 360, 19);
    if (tracks_kind_label_ == "每日推荐") {
        const auto now = std::time(nullptr);
        if (const auto *date = std::localtime(&now)) {
            const auto art = P::cover;
            auto *badge = tv::panel(root, {art.x + 8, art.y + 8, 72, 34}, 8, tv::red);
            char day[16]{};
            std::strftime(day, sizeof(day), "%m/%d", date);
            makeLabel(badge, {0, 4, 72, 26}, day, 19, tv::white, true);
        }
    }
    makeLabel(root, {208, 113, 775, 53}, tracks_title_, 36);
    makeLabel(root, {208, 176, 290, 33}, std::to_string(tracks_.size()) + " 首", 22, tv::secondary);
    view_.play_all = makeButton(root, P::play_all, {ViewCommand::PlayAll}, "播放全部", "play", true).box;
    if (tracks_.empty()) makeLabel(root, {350, 363, 580, 40}, "暂无歌曲", 25, tv::secondary, true);

    const SDL_Rect first = P::track(0);
    auto *grid = tv::panel(root, {first.x, first.y, 1184, 318}, 0, tv::bg, LV_OPA_TRANSP);
    static const int32_t cols[]{582, 582, LV_GRID_TEMPLATE_LAST};
    static const int32_t rows[]{72, 72, 72, 72, LV_GRID_TEMPLATE_LAST};
    lv_obj_set_grid_dsc_array(grid, cols, rows);
    lv_obj_set_style_pad_column(grid, 20, 0);
    lv_obj_set_style_pad_row(grid, 10, 0);
    lv_obj_add_flag(grid, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(grid, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(grid, &App::playlistGesture, LV_EVENT_GESTURE, this);
    for (int i = 0; i < P::per_page; ++i) {
        auto &track = view_.tracks[i];
        track.box = tv::panel(grid, {0, 0, first.w, first.h}, 17, 0x2b2631, LV_OPA_90);
        lv_obj_set_grid_cell(track.box, LV_GRID_ALIGN_STRETCH, i / P::rows, 1,
                            LV_GRID_ALIGN_STRETCH, i % P::rows, 1);
        lv_obj_add_flag(track.box, LV_OBJ_FLAG_GESTURE_BUBBLE);
        tv::focusStyle(track.box);
        bindClick(track.box, {ViewCommand::Track, i});
        track.cover = makeArtwork(track.box, {13, 12, 48, 48}, {}, 160, 8);
        track.number = makeLabel(track.box, {67, 23, 38, 28}, {}, 17, tv::secondary, true);
        track.playing.image = lv_image_create(track.box);
        lv_obj_remove_flag(track.playing.image, LV_OBJ_FLAG_CLICKABLE);
        tv::place(track.playing.image, {72, 23, 25, 25});
        lv_image_set_inner_align(track.playing.image, LV_IMAGE_ALIGN_STRETCH);
        lv_obj_set_style_image_recolor(track.playing.image, lv_color_hex(tv::red), 0);
        lv_obj_set_style_image_recolor_opa(track.playing.image, LV_OPA_COVER, 0);
        setIcon(track.playing, "playing");
        track.title = makeLabel(track.box, {113, 7, 366, 32}, {}, 22);
        track.artist = makeLabel(track.box, {113, 38, 366, 26}, {}, 16, tv::secondary);
        track.duration = makeLabel(track.box, {489, 24, 74, 26}, {}, 17, tv::secondary, true);
    }
    view_.previous = makeButton(root, P::previous, {ViewCommand::TurnPage, -1}, "上一页").box;
    view_.next = makeButton(root, P::next, {ViewCommand::TurnPage, 1}, "下一页").box;
    view_.page_label = makeLabel(root, {P::page_label.x, P::page_label.y + 6, P::page_label.w, 30}, {}, 20, tv::white, true);

    const auto band = P::now_bar;
    auto *bar = tv::panel(root, band, 0, 0x211d28);
    const auto info = tv::relative(layout::compact.identity, band);
    auto *identity = tv::panel(bar, info, 18, 0x39303e);
    bindClick(identity, {ViewCommand::OpenPlayer});
    view_.cover = makeArtwork(identity, {5, 5, 56, 56}, {}, 360, 13);
    view_.title = makeLabel(identity, {74, 6, info.w - 89, 33}, {}, 22);
    view_.subtitle = makeLabel(identity, {74, 37, info.w - 89, 25}, {}, 17, tv::secondary);
    buildPlaybackControls(bar, layout::compact, band);
}

void App::playlistGesture(lv_event_t *event) {
    auto *indev = lv_indev_active();
    if (!indev) return;
    const auto dir = lv_indev_get_gesture_dir(indev);
    if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT && dir != LV_DIR_TOP && dir != LV_DIR_BOTTOM) return;
    auto &app = *static_cast<App *>(lv_event_get_user_data(event));
    app.view_action_ = ViewAction{ViewCommand::TurnPage, (dir == LV_DIR_LEFT || dir == LV_DIR_TOP) ? 1 : -1};
    lv_indev_wait_release(indev);
}

void App::syncPlaylistView() {
    using P = layout::PlaylistDetail;
    setAtmosphere(view_.background, tracks_cover_, 360);
    const int count = static_cast<int>(tracks_.size());
    const int page = track_sel_ / P::per_page;
    if (page != view_.track_page || playing_id_ != view_.track_playing_id) {
        view_.track_page = page;
        view_.track_playing_id = playing_id_;
        for (int i = 0; i < P::per_page; ++i) {
            auto &track = view_.tracks[i];
            const int index = page * P::per_page + i;
            tv::shown(track.box, index < count);
            if (index >= count) continue;
            const auto &song = tracks_[index];
            const bool current = song.id == playing_id_;
            bindClick(track.box, {ViewCommand::Track, index});
            setArtwork(track.cover, song.cover_url);
            setLabel(track.number, std::to_string(index + 1));
            tv::shown(track.number, !current);
            tv::shown(track.playing.image, current);
            setLabel(track.title, song.name);
            setLabel(track.artist, song.artist);
            setLabel(track.duration, song.duration_ms > 0 ? formatDuration(song.duration_ms) : "");
            tv::fill(track.box, current ? 0x432733 : 0x2b2631, LV_OPA_90);
            lv_obj_set_style_text_color(track.title, lv_color_hex(current ? 0xffacbc : tv::white), 0);
        }
        const int pages = P::pages(count);
        setLabel(view_.page_label, pages ? std::to_string(page + 1) + " / " + std::to_string(pages) : "");
        tv::enabled(view_.play_all, count > 0);
        tv::enabled(view_.previous, page > 0);
        tv::enabled(view_.next, page + 1 < pages);
    }
    focusView(compact_controls_focused_ ? view_.controls[static_cast<int>(layout::compact_control_order[compact_control_index_])].box : count > 0 ?
              (play_all_focused_ ? view_.play_all : view_.tracks[track_sel_ % P::per_page].box) : view_.back);
    const bool has_song = playing_id_ != 0;
    setArtwork(view_.cover, cover_url_);
    setLabel(view_.title, has_song ? player_.title() : "未在播放");
    const auto artist = player_.artist();
    std::string sub = has_song ? playbackLabel(player_.state()) : "";
    if (!artist.empty() && has_song) sub += " · " + artist;
    setLabel(view_.subtitle, sub);
    syncPlaybackControls(false);
}

void App::buildPlaybackControls(lv_obj_t *parent, const layout::Playback &geometry, SDL_Rect origin) {
    constexpr const char *icons[]{"like", nullptr, "mode_seq", "prev", "play", "next", "style", "queue"};
    for (int i = 0; i < static_cast<int>(layout::control_order.size()); ++i) {
        const auto control = layout::control_order[i];
        view_.controls[i] = makeButton(parent, tv::relative(geometry.button(control), origin),
                                       {ViewCommand::Control, i}, {}, icons[i], control == layout::Control::Play);
    }
    const auto area = tv::relative(geometry.progress, origin);
    view_.slider = lv_slider_create(parent);
    tv::sliderStyle(view_.slider);
    tv::focusStyle(view_.slider);
    lv_obj_remove_flag(view_.slider, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    tv::place(view_.slider, {area.x + 10, area.y + (area.h - 6) / 2, area.w - 20, 6});
    lv_obj_set_ext_click_area(view_.slider, &geometry == &layout::player_dock ? 15 : 9);
    lv_slider_set_range(view_.slider, 0, 10000);
    lv_obj_add_event_cb(view_.slider, &App::sliderEvent, LV_EVENT_ALL, this);
    if (&geometry == &layout::player_dock) {
        view_.elapsed = makeLabel(parent, {area.x + 10, area.y + area.h, 120, 27}, {}, 16, tv::secondary);
        view_.duration = makeLabel(parent, {area.x + area.w - 130, area.y + area.h, 120, 27}, {}, 16, tv::secondary);
        lv_obj_set_style_text_align(view_.duration, LV_TEXT_ALIGN_RIGHT, 0);
        view_.control_hint = makeLabel(parent, layout::control_hint, {}, 16, tv::secondary, true);
    }
}

void App::sliderEvent(lv_event_t *event) {
    auto &app = *static_cast<App *>(lv_event_get_user_data(event));
    const auto code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        app.view_.slider_drag = true;
    } else if (code == LV_EVENT_RELEASED && app.view_.slider_drag) {
        app.view_.slider_drag = false;
        app.view_action_ = ViewAction{ViewCommand::Seek, lv_slider_get_value(lv_event_get_current_target_obj(event))};
    } else if (code == LV_EVENT_PRESS_LOST) {
        app.view_.slider_drag = false;
    }
}

void App::syncPlaybackControls(bool large) {
    using layout::Control;
    const auto state = player_.state();
    const bool active = playing_id_ != 0;
    const bool playing = state == Player::State::Playing;
    const bool loading = serial_play_pending_ || state == Player::State::Loading;
    const bool liked = active && liked_ids_.count(playing_id_) != 0;
    auto &like = view_.controls[static_cast<int>(Control::Like)];
    auto &quality = view_.controls[static_cast<int>(Control::Quality)];
    auto &play = view_.controls[static_cast<int>(Control::Play)];
    auto &mode = view_.controls[static_cast<int>(Control::Mode)];
    setIcon(like, liked ? "like_filled" : "like");
    const int tier = active_quality_ >= 0 ? active_quality_ : settings_.quality_index;
    setLabel(quality.label, player_.cached() ? "缓存" : qualityShortLabel(tier));
    setIcon(play, playing ? "pause" : "play");
    setIcon(mode, modeIcon(static_cast<PlayMode>(settings_.play_mode)));
    const char *hints[]{liked ? "取消喜欢" : "喜欢", "切换音质", modeLabel(), "上一首",
                        playing ? "暂停" : loading ? "载入中" : "播放", "下一首", styleLabel(), "播放队列"};
    tv::enabled(like.box, active);
    tv::enabled(quality.box, !loading);
    tv::enabled(play.box, !loading && (active || resume_state_));
    for (const auto control : {Control::Previous, Control::Next, Control::Queue}) {
        tv::enabled(view_.controls[static_cast<int>(control)].box, active);
    }
    const double duration = player_.duration();
    const bool seekable = duration > 0.0 && (playing || state == Player::State::Paused);
    tv::enabled(view_.slider, seekable);
    const double pos = player_.position();
    if (!view_.slider_drag && duration > 0.0) {
        const int value = static_cast<int>(10000.0 * std::clamp(pos / duration, 0.0, 1.0));
        if (lv_slider_get_value(view_.slider) != value) lv_slider_set_value(view_.slider, value, LV_ANIM_OFF);
    } else if (duration <= 0.0) {
        lv_slider_set_value(view_.slider, 0, LV_ANIM_OFF);
    }
    if (large) {
        const double shown = view_.slider_drag ? duration * lv_slider_get_value(view_.slider) / 10000.0 : pos;
        setLabel(view_.elapsed, timeLabel(shown));
        setLabel(view_.duration, timeLabel(duration));
        setLabel(view_.control_hint, player_controls_focused_ ? hints[player_control_index_] : "");
        if (!queue_drawer_open_) focusView(player_dock_hidden_ ? nullptr :
            player_controls_focused_ ? view_.controls[player_control_index_].box : view_.slider);
    }
}

void App::buildPlayerView() {
    auto *root = view_.root;
    view_.background = root;
    tv::gradient(root, 0x392c43, tv::bg);
    const auto style = static_cast<PlayerStyle>(settings_.player_style);
    const bool immersive = style == PlayerStyle::Immersive;
    if (style != PlayerStyle::Lyrics) {
        const auto disc = immersive ? layout::disc_immersive : layout::disc_vinyl;
        const auto art = immersive ? layout::disc_immersive_cover : layout::disc_vinyl_cover;
        const auto arm = immersive ? layout::tonearm_immersive : layout::tonearm_vinyl;
        const auto stage = immersive ? layout::immersive_stage : layout::vinyl_stage;
        view_.disc_stage = tv::panel(root, stage, 0, tv::bg, LV_OPA_TRANSP);
        view_.disc.image = lv_image_create(view_.disc_stage);
        lv_obj_remove_flag(view_.disc.image, LV_OBJ_FLAG_CLICKABLE);
        tv::place(view_.disc.image, tv::relative(disc, stage));
        lv_image_set_inner_align(view_.disc.image, LV_IMAGE_ALIGN_CENTER);
        lv_image_set_antialias(view_.disc.image, true);
        setIcon(view_.disc, "disc");
        lv_image_set_scale(view_.disc.image, (disc.w * LV_SCALE_NONE + 256) / 512);
        view_.cover = makeArtwork(view_.disc_stage, tv::relative(art, stage), cover_url_, 640, LV_RADIUS_CIRCLE);
        const SDL_Rect spindle{disc.x + disc.w / 2 - 6, disc.y + disc.h / 2 - 6, 12, 12};
        tv::panel(view_.disc_stage, tv::relative(spindle, stage), LV_RADIUS_CIRCLE, 0x211d24);
        view_.arm.image = lv_image_create(view_.disc_stage);
        lv_obj_remove_flag(view_.arm.image, LV_OBJ_FLAG_CLICKABLE);
        tv::place(view_.arm.image, tv::relative(arm, stage));
        lv_image_set_inner_align(view_.arm.image, LV_IMAGE_ALIGN_CENTER);
        lv_image_set_antialias(view_.arm.image, true);
        setIcon(view_.arm, "tonearm");
        lv_image_set_pivot(view_.arm.image, layout::tonearm_pivot.x, layout::tonearm_pivot.y);
        if (immersive) {
            view_.immersive_title = makeLabel(root, layout::immersive_title, {}, 25, tv::white, true);
            view_.immersive_lyric = makeLabel(root, layout::immersive_lyric, {}, 23, tv::secondary, true);
            lyricHighlightStyle(view_.immersive_lyric);
        } else {
            const auto info = layout::player_dock.identity;
            view_.title = makeLabel(root, {info.x, info.y + 8, info.w, 58}, {}, 41);
            view_.subtitle = makeLabel(root, {info.x, info.y + 73, info.w, 39}, {}, 25, tv::secondary);
            auto *status = tv::panel(root, {info.x, info.y + 116, 320, 32}, LV_RADIUS_CIRCLE, tv::glass);
            view_.now_title = makeLabel(status, {8, 5, 304, 24}, {}, 17, tv::white, true);
            buildLyricPane(root, layout::vinyl_lyrics, false, true);
        }
    } else {
        const auto badge = layout::mini_disc_badge;
        view_.mini_badge = tv::panel(root, badge, 18, tv::surface, LV_OPA_80);
        view_.disc.image = lv_image_create(view_.mini_badge);
        lv_obj_remove_flag(view_.disc.image, LV_OBJ_FLAG_CLICKABLE);
        tv::place(view_.disc.image, layout::lyric_disc);
        lv_image_set_inner_align(view_.disc.image, LV_IMAGE_ALIGN_CENTER);
        lv_image_set_antialias(view_.disc.image, true);
        setIcon(view_.disc, "disc");
        lv_image_set_scale(view_.disc.image, layout::lyric_disc.w * LV_SCALE_NONE / 512);
        view_.cover = makeArtwork(view_.mini_badge, layout::lyric_disc_cover, cover_url_, 160, LV_RADIUS_CIRCLE);
        view_.title = makeLabel(view_.mini_badge, {79, 12, badge.w - 92, 27}, {}, 19);
        view_.subtitle = makeLabel(view_.mini_badge, {79, 41, badge.w - 92, 23}, {}, 15, tv::secondary);
        buildLyricPane(root, layout::full_lyrics_viewport, true, false);
        bindClick(view_.lyric_pane, {ViewCommand::PureLyricsEnter});
        bindClick(view_.lyric_status, {ViewCommand::PureLyricsEnter});
        bindClick(root, {ViewCommand::PureLyricsEnter});
        lv_obj_remove_flag(root, LV_OBJ_FLAG_CLICKABLE);
    }
    view_.top_bar = tv::panel(root, {0, 0, layout::width, 78}, 0, tv::bg, LV_OPA_TRANSP);
    buildBack(view_.top_bar, styleLabel());
    if (style == PlayerStyle::Lyrics) {
        auto *toggle = makeButton(view_.top_bar, layout::pure_lyrics_button, {ViewCommand::PureLyricsEnter}, "纯净模式").box;
        lv_obj_set_style_radius(toggle, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    }
    view_.dock = tv::panel(root, {0, 0, layout::width, layout::height}, 0, tv::bg, LV_OPA_TRANSP);
    buildPlaybackControls(view_.dock, layout::player_dock);
    buildQueueDrawer(root);
}

void App::enterPureLyrics() {
    if (screen_ != Screen::Player || settings_.player_style != static_cast<int>(PlayerStyle::Lyrics) ||
        pure_lyrics_mode_ || queue_drawer_open_) return;
    cancelTouch();
    pure_lyrics_mode_ = true;
    toast("已进入纯净歌词，按任意键或触屏恢复");
}

void App::updatePlayerVisuals(double now) {
    const double step = player_frame_at_ > 0.0 ? std::clamp(now - player_frame_at_, 0.0, 0.1) : 0.0;
    player_frame_at_ = now;
    if (screen_ != Screen::Player) return;
    pure_lyrics_progress_ = std::clamp(pure_lyrics_progress_ + (pure_lyrics_mode_ ? 1 : -1) * step / 0.22, 0.0, 1.0);
    player_dock_hidden_ = settings_.player_style == static_cast<int>(PlayerStyle::Immersive) &&
                          settings_.auto_immersive && !queue_drawer_open_ && quality_picker_index_ < 0 && !view_.slider_drag &&
                          now - player_last_input_ >= 8.0;
    const bool playing = player_.state() == Player::State::Playing;
    if (playing) disc_angle_ = std::fmod(disc_angle_ + 22.0 * step, 360.0);
    const double target = playing ? 0.0 : -22.0;
    tonearm_angle_ += (target - tonearm_angle_) * (1.0 - std::exp(-11.0 * step));
}

void App::syncPlayerView() {
    setAtmosphere(view_.background, cover_url_, 640);
    setArtwork(view_.cover, cover_url_);
    const auto title = playing_id_ ? player_.title() : serial_play_pending_ ? "正在获取播放地址…" : "未在播放";
    const auto artist = playing_id_ ? player_.artist() : std::string{};
    setLabel(view_.title, title);
    setLabel(view_.subtitle, artist);
    const auto quality = active_quality_ >= 0 ? active_quality_ : settings_.quality_index;
    setLabel(view_.now_title, std::string(player_.cached() ? "歌曲缓存" : qualityFullLabel(quality)) +
                             " · " + effectsLabel());
    const bool lyric_style = settings_.player_style == static_cast<int>(PlayerStyle::Lyrics);
    if (view_.disc.image && !pure_lyrics_mode_) {
        const int angle = static_cast<int>(std::lround(disc_angle_ * 10.0)) % 3600;
        const bool disc_moved = lv_image_get_rotation(view_.disc.image) != angle;
        if (disc_moved) {
            lv_image_set_rotation(view_.disc.image, angle);
            lv_image_set_rotation(view_.cover, angle);
        }
        const int arm_angle = (static_cast<int>(std::lround(tonearm_angle_ * 10.0)) + 3600) % 3600;
        const bool arm_moved = view_.arm.image && lv_image_get_rotation(view_.arm.image) != arm_angle;
        if (arm_moved) lv_image_set_rotation(view_.arm.image, arm_angle);
        if (disc_moved || arm_moved) {
            lv_obj_invalidate(view_.disc_stage ? view_.disc_stage : view_.mini_badge);
            lv_obj_invalidate(lv_obj_get_parent(view_.cover));
        }
    }
    if (view_.immersive_title) {
        setLabel(view_.immersive_title, artist.empty() ? title : title + "  ·  " + artist);
        const int active = currentLyric(player_.position());
        setLabel(view_.immersive_lyric, active >= 0 ? lyrics_[active].text : lyrics_.empty() ? lyricMessage() : "");
        syncLyricHighlight(view_.immersive_lyric, active, player_.position());
    } else {
        if (lyric_style) syncPureLyricsViewport();
        syncLyricsView(lyric_style, !lyric_style);
    }
    tv::shown(view_.top_bar, !pure_lyrics_mode_);
    tv::shown(view_.mini_badge, !pure_lyrics_mode_);
    tv::shown(view_.dock, !player_dock_hidden_ && !pure_lyrics_mode_);
    if (pure_lyrics_mode_) focusView(nullptr);
    else syncPlaybackControls(true);
    syncQueueDrawer();
}

void App::syncPureLyricsViewport() {
    if (pure_lyrics_mode_) lv_obj_add_flag(view_.root, LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_remove_flag(view_.root, LV_OBJ_FLAG_CLICKABLE);
    const double linear = pure_lyrics_progress_;
    const double eased = linear * linear * (3 - 2 * linear);
    const int progress = static_cast<int>(std::lround(256 * eased));
    if (progress == view_.lyric_viewport_step) return;
    view_.lyric_viewport_step = progress;
    auto area = layout::full_lyrics_viewport;
    const auto clean = layout::clean_lyrics_viewport;
    area.y += (clean.y - area.y) * progress / 256;
    area.h += (clean.h - area.h) * progress / 256;
    tv::place(view_.lyric_pane, area);
    lv_obj_set_style_pad_top(view_.lyric_pane, area.h / 2, 0);
    lv_obj_set_style_pad_bottom(view_.lyric_pane, area.h / 2, 0);
    lv_obj_set_y(view_.lyric_status, area.y + area.h / 2 - 19);
    view_.lyric_recenter = true;
}

void App::buildLyricPane(lv_obj_t *parent, SDL_Rect box, bool centered, bool compact) {
    view_.lyric_pane = tv::panel(parent, box, 0, tv::bg, LV_OPA_TRANSP);
    lv_obj_add_flag(view_.lyric_pane, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(view_.lyric_pane, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(view_.lyric_pane, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(view_.lyric_pane, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(view_.lyric_pane, box.h / 2, 0);
    lv_obj_set_style_pad_bottom(view_.lyric_pane, box.h / 2, 0);
    lv_obj_set_style_pad_row(view_.lyric_pane, compact ? 7 : 20, 0);
    view_.lyric_status = makeLabel(parent, {box.x, box.y + box.h / 2 - 19, box.w, 50}, {},
                                  compact ? 20 : 25, tv::secondary, centered);
}

void App::syncLyricsView(bool centered, bool compact) {
    const bool loaded = lyrics_status_ == LyricsStatus::Loaded && lyrics_song_ == playing_id_ && !lyrics_.empty();
    tv::shown(view_.lyric_pane, loaded);
    tv::shown(view_.lyric_status, !loaded);
    if (!loaded) {
        setLabel(view_.lyric_status, lyricMessage());
        return;
    }
    auto *pane = view_.lyric_pane;
    if (view_.lyric_revision != lyric_revision_) {
        lv_obj_clean(pane);
        view_.lyrics.clear();
        const int width = (compact ? layout::vinyl_lyrics.w : layout::full_lyrics_viewport.w) - 6;
        for (const auto &line : lyrics_) {
            LvLyricRow row;
            row.box = tv::panel(pane, {0, 0, width, LV_SIZE_CONTENT}, 0, tv::bg, LV_OPA_TRANSP);
            lv_obj_set_flex_flow(row.box, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_row(row.box, 3, 0);
            row.main = makeLabel(row.box, {0, 0, width, LV_SIZE_CONTENT}, line.text, compact ? kMiniLyrics : 31, tv::white, centered);
            lyricHighlightStyle(row.main);
            if (settings_.lyric_display == 0 && !line.roman.empty()) {
                row.roman = makeLabel(row.box, {0, 0, width, LV_SIZE_CONTENT}, line.roman, compact ? 15 : 19, tv::secondary, centered);
            }
            if (settings_.lyric_display < 2 && !line.translation.empty()) {
                row.translation = makeLabel(row.box, {0, 0, width, LV_SIZE_CONTENT}, line.translation, compact ? 16 : 22, tv::secondary, centered);
            }
            view_.lyrics.push_back(row);
        }
        view_.lyric_revision = lyric_revision_;
        view_.lyric_active = -2;
    }
    const double position = player_.position();
    const int active = currentLyric(position);
    if (active >= 0) syncLyricHighlight(view_.lyrics[active].main, active, position);
    if (active == view_.lyric_active && !view_.lyric_recenter) return;
    const int previous = view_.lyric_active;
    if (active != previous && previous >= 0) syncLyricHighlight(view_.lyrics[previous].main, -1, position);
    view_.lyric_active = active;
    auto highlight = [&](int i) {
        if (i < 0 || i >= static_cast<int>(view_.lyrics.size())) return;
        const auto &row = view_.lyrics[i];
        const bool current = i == active;
        const int distance = std::abs(i - active);
        const uint32_t color = current ? tv::white : compact && distance > 2 ? 0x827b8b : 0xaea5b8;
        lv_obj_set_style_text_color(row.main, lv_color_hex(color), 0);
        if (row.roman) lv_obj_set_style_text_color(row.roman, lv_color_hex(current ? 0xe3d5e5 : 0x918899), 0);
        if (row.translation) lv_obj_set_style_text_color(row.translation, lv_color_hex(current ? 0xf0e4ed : 0xa8a0b1), 0);
    };
    if (previous == -2) {
        for (int i = 0; i < static_cast<int>(view_.lyrics.size()); ++i) highlight(i);
    } else {
        for (int i = -2; i <= 2; ++i) { highlight(previous + i); highlight(active + i); }
    }
    lv_obj_update_layout(pane);
    auto *anchor = view_.lyrics[std::max(0, active)].box;
    lv_area_t row_box{}, pane_box{};
    lv_obj_get_coords(anchor, &row_box);
    lv_obj_get_coords(pane, &pane_box);
    const int dst = lv_obj_get_scroll_y(pane) + (row_box.y1 + row_box.y2 - pane_box.y1 - pane_box.y2) / 2;
    lv_obj_scroll_to_y(pane, dst, previous == -2 || view_.lyric_recenter ? LV_ANIM_OFF : LV_ANIM_ON);
    view_.lyric_recenter = false;
}

void App::syncLyricHighlight(lv_obj_t *label, int line, double position) {
    const uint32_t end = line >= 0 ? lyricHighlightEnd(lyrics_[line], position) : 0;
    const uint32_t first = end ? 0 : LV_LABEL_TEXT_SELECTION_OFF;
    const uint32_t last = end ? end : LV_LABEL_TEXT_SELECTION_OFF;
    if (lv_label_get_text_selection_start(label) != first) lv_label_set_text_selection_start(label, first);
    if (lv_label_get_text_selection_end(label) != last) lv_label_set_text_selection_end(label, last);
}

void App::buildQueueDrawer(lv_obj_t *root) {
    view_.queue_scrim = tv::panel(root, {0, 0, layout::width, layout::height}, 0, 0x08060d, LV_OPA_60);
    bindClick(view_.queue_scrim, {ViewCommand::QueueClose});
    const auto box = layout::queue_drawer;
    view_.queue_panel = tv::panel(root, box, 22, tv::surface);
    lv_obj_add_flag(view_.queue_panel, LV_OBJ_FLAG_CLICKABLE);
    tv::gradient(view_.queue_panel, 0x3b2d49, tv::surface);
    makeLabel(view_.queue_panel, {21, 20, box.w - 95, 38}, "播放队列", 27);
    view_.queue_close = makeButton(view_.queue_panel, {box.w - 66, 17, 46, 46},
        {ViewCommand::QueueClose}, {}, "back").box;
    view_.queue_list = tv::panel(view_.queue_panel, {13, 72, box.w - 26, box.h - 88}, 0, tv::bg, LV_OPA_TRANSP);
    lv_obj_add_flag(view_.queue_list, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM));
    lv_obj_set_scroll_dir(view_.queue_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(view_.queue_list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(view_.queue_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(view_.queue_list, layout::scroll_padding, 0);
    lv_obj_set_style_pad_row(view_.queue_list, 7, 0);
    tv::shown(view_.queue_scrim, false);
    tv::shown(view_.queue_panel, false);
}

void App::syncQueueDrawer() {
    if (view_.queue_visible != queue_drawer_open_) {
        view_.queue_visible = queue_drawer_open_;
        tv::shown(view_.queue_scrim, queue_drawer_open_);
        tv::shown(view_.queue_panel, queue_drawer_open_);
        if (queue_drawer_open_) {
            lv_anim_t slide;
            lv_anim_init(&slide);
            lv_anim_set_var(&slide, view_.queue_panel);
            lv_anim_set_exec_cb(&slide, [](void *obj, int32_t x) { lv_obj_set_x(static_cast<lv_obj_t *>(obj), x); });
            lv_anim_set_values(&slide, layout::width, layout::queue_drawer.x);
            lv_anim_set_duration(&slide, 190);
            lv_anim_set_path_cb(&slide, lv_anim_path_ease_out);
            lv_anim_start(&slide);
        }
    }
    if (!queue_drawer_open_) return;
    if (view_.queue_revision != queue_revision_) {
        lv_obj_clean(view_.queue_list);
        view_.queue_rows.clear();
        view_.queue_titles.clear();
        const int width = layout::queue_drawer.w - 26 - 2 * layout::scroll_padding;
        for (int i = 0; i < static_cast<int>(play_queue_.size()); ++i) {
            auto *row = tv::panel(view_.queue_list, {0, 0, width, 62}, 12, tv::card);
            tv::focusStyle(row);
            bindClick(row, {ViewCommand::QueueItem, i});
            makeLabel(row, {8, 16, 44, 30}, std::to_string(i + 1), 17, tv::secondary, true);
            view_.queue_titles.push_back(makeLabel(row, {57, 5, width - 66, 28}, play_queue_[i].name, 19));
            makeLabel(row, {58, 34, width - 67, 24}, play_queue_[i].artist, 15, tv::secondary);
            view_.queue_rows.push_back(row);
        }
        view_.queue_revision = queue_revision_;
        view_.queue_highlight = -1;
    }
    if (view_.queue_highlight != playing_index_) {
        const auto colorRow = [&](int index, bool active) {
            if (index < 0 || index >= static_cast<int>(view_.queue_rows.size())) return;
            tv::fill(view_.queue_rows[index], active ? 0x603348 : tv::card);
            lv_obj_set_style_text_color(view_.queue_titles[index], lv_color_hex(active ? 0xffbbcf : tv::white), 0);
        };
        colorRow(view_.queue_highlight, false);
        colorRow(playing_index_, true);
        view_.queue_highlight = playing_index_;
    }
    focusView(view_.queue_rows.empty() ? view_.queue_close : view_.queue_rows[queue_sel_], true);
}

} // namespace ntv
