#include "app.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "util.hpp"

namespace ntv {
namespace {

constexpr std::array<const char *, tv::audio_quality_count> quality_short{
    "标准", "较高", "极高", "无损", "高解析", "臻音", "环绕声", "母带"
};
constexpr std::array<const char *, UserSettings::player_style_count> style_names{
    "黑胶模式", "沉浸黑胶", "纯歌词模式", "落屏封面"
};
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
const char *App::qualityFullLabel(int index) const { return tv::audio_qualities[index].label; }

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
    if (detail_kind_ == ApiTaskKind::OpenDaily) {
        const auto now = std::time(nullptr);
        if (const auto *date = std::localtime(&now)) {
            const auto art = P::cover;
            auto *badge = tv::panel(root, {art.x + 8, art.y + 8, 72, 34}, 8, tv::red);
            char day[16]{};
            std::strftime(day, sizeof(day), "%m/%d", date);
            makeLabel(badge, {0, 4, 72, 26}, day, 19, tv::white, true);
        }
    }
    const bool artist = detail_kind_ == ApiTaskKind::OpenArtist;
    const bool albums_tab = artist && artist_detail_.albums_tab;
    if (artist) {
        makeLabel(root, P::artist_title, tracks_title_, 34);
        std::string counts;
        if (artist_detail_.song_count >= 0) counts = std::to_string(artist_detail_.song_count) + " 首歌曲";
        if (artist_detail_.album_count >= 0) {
            if (!counts.empty()) counts += " · ";
            counts += std::to_string(artist_detail_.album_count) + " 张专辑";
        }
        makeLabel(root, P::artist_counts, counts, 18, tv::secondary);
        makeLabel(root, P::artist_brief, artist_detail_.brief, 18, tv::secondary);
        view_.artist_detail_tabs[0] = makeButton(root, P::artist_tabs[0], {ViewCommand::ArtistDetailTab, 0},
                                               "热门歌曲", nullptr, !albums_tab).box;
        view_.artist_detail_tabs[1] = makeButton(root, P::artist_tabs[1], {ViewCommand::ArtistDetailTab, 1},
                                               "专辑", nullptr, albums_tab).box;
    } else {
        makeLabel(root, P::title, tracks_title_, 36);
        makeLabel(root, P::track_count, std::to_string(tracks_.size()) + " 首", 22, tv::secondary);
        if (detail_kind_ == ApiTaskKind::OpenPlaylist)
            view_.playlist_subscribe = makeButton(root, P::subscribe, {ViewCommand::PlaylistSubscribe}, "收藏歌单");
    }
    if (albums_tab) {
        auto *list = tv::panel(root, P::artist_album_list, 0, tv::bg);
        view_.artist_album_list = list;
        lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(list, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_ACTIVE);
        lv_obj_set_style_pad_all(list, layout::scroll_padding, 0);
        for (int i = 0; i < static_cast<int>(artist_detail_.albums.size()); ++i) {
            const auto &album = artist_detail_.albums[i];
            const auto rect = P::album(i);
            auto *row = tv::panel(list, rect, 14, tv::card);
            tv::focusStyle(row);
            lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
            bindClick(row, {ViewCommand::ArtistAlbumOpen, i});
            makeArtwork(row, {12, 8, 60, 60}, album.cover_url, 160, 9);
            makeLabel(row, {86, 10, rect.w - 102, 32}, album.name, 22);
            if (album.track_count > 0)
                makeLabel(row, {86, 43, rect.w - 102, 24}, std::to_string(album.track_count) + " 首", 16, tv::secondary);
            view_.artist_album_rows.push_back(row);
        }
        lv_obj_update_layout(list);
        if (artist_detail_.album_scroll > 0) lv_obj_scroll_to_y(list, artist_detail_.album_scroll, LV_ANIM_OFF);
        if (artist_albums_request_ || !artist_detail_.album_error.empty() || view_.artist_album_rows.empty()) {
            const auto status = artist_albums_request_ ? "正在加载专辑…" : !artist_detail_.album_error.empty() ?
                artist_detail_.album_error : artist_detail_.albums_loaded ? "暂无专辑" : "可加载专辑";
            makeLabel(root, P::artist_album_status, status, 19, tv::secondary);
        }
        if (artist_detail_.album_page.more) {
            view_.artist_albums_more = makeButton(root, P::artist_album_more, {ViewCommand::ArtistAlbumsMore},
                artist_albums_request_ ? "正在加载…" : !artist_detail_.album_error.empty() ? "重试" : "加载更多");
            tv::enabled(view_.artist_albums_more.box, !artist_albums_request_);
        }
    } else {
        view_.play_all = makeButton(root, artist ? P::artist_play_all : P::play_all,
                                    {ViewCommand::PlayAll}, "播放全部", "play", true).box;
        if (tracks_.empty()) {
            const auto status = track_pagination_.failed ? "曲目加载失败，请重试" :
                track_pagination_.page.more ? "加载更多以继续查看曲目" : "暂无歌曲";
            makeLabel(root, {350, 363, 580, 40}, status, 25, tv::secondary, true);
        }
    }

    if (!albums_tab) buildTrackGrid(root);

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

void App::buildTrackGrid(lv_obj_t *root) {
    using P = layout::PlaylistDetail;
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
        track.artist = makeLabel(track.box, {113, 38, 315, 26}, {}, 16, tv::secondary);
        track.vip = makeLabel(track.box, {430, 40, 42, 22}, "VIP", 14, tv::red_soft, true);
        tv::fill(track.vip, 0x4e2836);
        lv_obj_set_style_radius(track.vip, 7, 0);
        track.duration = makeLabel(track.box, {489, 24, 74, 26}, {}, 17, tv::secondary, true);
    }
    view_.previous = makeButton(root, P::previous, {ViewCommand::TurnPage, -1}, "上一页").box;
    view_.next = makeButton(root, P::next, {ViewCommand::TurnPage, 1}, "下一页").box;
    if (track_pagination_.page.more) {
        const bool loading = track_pagination_.page.request != 0;
        view_.load_more_btn = makeButton(root, P::load_more, {ViewCommand::TrackLoadMore},
            loading ? "正在加载…" : track_pagination_.failed ? "重试" : "加载更多").box;
        tv::enabled(view_.load_more_btn, !loading);
    }
    view_.page_label = makeLabel(root, {P::page_label.x, P::page_label.y + 6, P::page_label.w, 30}, {}, 20, tv::white, true);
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
    setAtmosphere(view_.background, tracks_cover_);
    const int count = static_cast<int>(tracks_.size());
    const auto navigation = detailNavigation();
    auto &selected = detailSelection();
    detail_focus_ = navigation.normalize(detail_focus_, selected);
    const int page = track_sel_ / P::per_page;
    const bool albums_tab = navigation.albums;
    const bool subscribe = navigation.subscribe;
    tv::shown(view_.playlist_subscribe.box, subscribe);
    tv::enabled(view_.playlist_subscribe.box, subscribe && !pending_subscriptions_.count(detail_id_));
    setLabel(view_.playlist_subscribe.label, detail_playlist_.subscribed ? "已收藏" : "收藏歌单");
    if (!albums_tab && (page != view_.track_page || playing_id_ != view_.track_playing_id)) {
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
            tv::shown(track.vip, tv::vipSong(song.fee));
            lv_obj_set_style_opa(track.cover, song.playable ? LV_OPA_COVER : LV_OPA_50, 0);
            lv_obj_set_style_text_color(track.artist, lv_color_hex(song.playable ? tv::secondary : tv::muted), 0);
            lv_obj_set_style_text_color(track.duration, lv_color_hex(song.playable ? tv::secondary : tv::muted), 0);
            setLabel(track.duration, song.duration_ms > 0 ? formatDuration(song.duration_ms) : "");
            tv::fill(track.box, current ? 0x432733 : 0x2b2631, LV_OPA_90);
            lv_obj_set_style_text_color(track.title, lv_color_hex(!song.playable ? tv::muted : current ? 0xffacbc : tv::white), 0);
        }
        const int pages = P::pages(count);
        setLabel(view_.page_label, pages ? std::to_string(page + 1) + " / " + std::to_string(pages) : "");
        tv::enabled(view_.play_all, count > 0);
        tv::enabled(view_.previous, page > 0);
        tv::enabled(view_.next, page + 1 < pages);
        tv::shown(view_.load_more_btn, page + 1 >= pages);
    }
    using F = DetailFocus;
    lv_obj_t *focus = nullptr;
    switch (detail_focus_) {
    case F::Back: focus = view_.back; break;
    case F::HotSongs: focus = view_.artist_detail_tabs[0]; break;
    case F::Albums: focus = view_.artist_detail_tabs[1]; break;
    case F::Subscribe: focus = view_.playlist_subscribe.box; break;
    case F::PlayAll: focus = view_.play_all; break;
    case F::Item:
        focus = albums_tab ? view_.artist_album_rows[selected] : view_.tracks[selected % P::per_page].box;
        break;
    case F::Previous: focus = view_.previous; break;
    case F::Next: focus = view_.next; break;
    case F::More: focus = albums_tab ? view_.artist_albums_more.box : view_.load_more_btn; break;
    case F::Controls: focus = view_.controls[static_cast<int>(layout::compact_control_order[compact_control_index_])].box; break;
    }
    focusView(focus, albums_tab && detail_focus_ == F::Item, LV_ANIM_ON);
    const bool has_song = playing_id_ != 0;
    setArtwork(view_.cover, cover_url_);
    setLabel(view_.title, has_song ? player_.title() : "未在播放");
    const auto artist = player_.artist();
    std::string sub = has_song ? playbackLabel(player_.state()) : "";
    if (!artist.empty() && has_song) sub += " · " + artist;
    const bool effect_focused = detail_focus_ == F::Controls &&
        layout::compact_control_order[compact_control_index_] == layout::Control::Effect;
    setLabel(view_.subtitle, effect_focused ? effectsHint() : sub);
    syncPlaybackControls(false);
}

void App::buildPlaybackControls(lv_obj_t *parent, const layout::Playback &geometry, SDL_Rect origin) {
    constexpr const char *icons[]{"like", nullptr, "mode_seq", "prev", "play", "next", "style", "effect", "queue"};
    static_assert(std::size(icons) == layout::control_order.size());
    for (int i = 0; i < static_cast<int>(layout::control_order.size()); ++i) {
        const auto control = layout::control_order[i];
        const int slot = static_cast<int>(control);
        view_.controls[slot] = makeButton(parent, tv::relative(geometry.button(control), origin),
                                         {ViewCommand::Control, i}, {}, icons[slot], control == layout::Control::Play);
    }
    const auto area = tv::relative(geometry.progress, origin);
    view_.slider = lv_slider_create(parent);
    tv::sliderStyle(view_.slider);
    tv::focusStyle(view_.slider);
    lv_obj_remove_flag(view_.slider, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    const int inset = layout::progress_inset;
    const int slider_y = area.y + (area.h - layout::progress_height) / 2;
    tv::place(view_.slider, {area.x + inset, slider_y, area.w - 2 * inset, layout::progress_height});
    lv_obj_set_ext_click_area(view_.slider, &geometry == &layout::player_dock ? 15 : 9);
    lv_slider_set_range(view_.slider, 0, 10000);
    lv_obj_add_event_cb(view_.slider, &App::sliderEvent, LV_EVENT_ALL, this);
    if (&geometry == &layout::player_dock) {
        view_.chorus_marker = tv::panel(parent, {area.x + inset, slider_y + 10, 1, layout::chorus_height},
                                        LV_RADIUS_CIRCLE, 0xf9c5a0);
        tv::shown(view_.chorus_marker, false);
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
        app.view_.slider_drag = !app.serial_play_pending_ && !app.screen_off_ && !app.pure_mode_ &&
                                !app.input_barrier_.active() && !app.playerModalOpen();
        app.view_.slider_serial = app.play_serial_;
    } else if (code == LV_EVENT_RELEASED && app.view_.slider_drag) {
        app.view_.slider_drag = false;
        if (playback::canCommitSeek(app.view_.slider_serial, app.play_serial_, app.serial_play_pending_)) {
            app.view_action_ = ViewAction{ViewCommand::Seek,
                lv_slider_get_value(lv_event_get_current_target_obj(event)), 0, app.view_.slider_serial};
        }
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
    auto &effect = view_.controls[static_cast<int>(Control::Effect)];
    auto &play = view_.controls[static_cast<int>(Control::Play)];
    auto &mode = view_.controls[static_cast<int>(Control::Mode)];
    setIcon(like, liked ? "like_filled" : "like");
    const int tier = active_quality_ >= 0 ? active_quality_ : settings_.quality_index;
    setLabel(quality.label, player_.cached() ? "缓存" :
        active && active_quality_ < 0 && !loading ? "音质" : qualityShortLabel(tier));
    const auto effect_color = lv_color_hex(settings_.eq_preset || settings_.reverb_preset ? 0x623648 : tv::card);
    if (!lv_color_eq(lv_obj_get_style_bg_color(effect.box, LV_PART_MAIN), effect_color) &&
        !lv_obj_has_state(effect.box, LV_STATE_PRESSED)) lv_obj_set_style_bg_color(effect.box, effect_color, 0);
    setIcon(play, playing ? "pause" : "play");
    setIcon(mode, modeIcon(static_cast<PlayMode>(settings_.play_mode)));
    const char *hints[]{liked ? "取消喜欢" : "喜欢", "切换音质", modeLabel(), "上一首",
                        playing ? "暂停" : loading ? "载入中" : "播放", "下一首", styleLabel(), "音效", "播放队列"};
    static_assert(std::size(hints) == layout::control_order.size());
    tv::enabled(like.box, active);
    tv::enabled(quality.box, !loading);
    tv::enabled(play.box, !loading && (active || resume_state_));
    for (const auto control : {Control::Previous, Control::Next, Control::Queue}) {
        tv::enabled(view_.controls[static_cast<int>(control)].box, active);
    }
    const double duration = player_.duration();
    const bool seekable = !loading && duration > 0.0 && (playing || state == Player::State::Paused);
    tv::enabled(view_.slider, seekable);
    if (view_.slider_drag && view_.slider_serial != play_serial_) view_.slider_drag = false;
    const double pos = player_.position();
    if (!view_.slider_drag && duration > 0.0) {
        const int value = static_cast<int>(10000.0 * std::clamp(pos / duration, 0.0, 1.0));
        if (lv_slider_get_value(view_.slider) != value) lv_slider_set_value(view_.slider, value, LV_ANIM_OFF);
    } else if (duration <= 0.0) {
        lv_slider_set_value(view_.slider, 0, LV_ANIM_OFF);
    }
    if (large) {
        const int bar_width = layout::player_dock.progress.w - 2 * layout::progress_inset;
        const auto [start, width] = tv::chorusPixels(chorus_start_ms_, chorus_end_ms_, duration * 1000.0, bar_width);
        tv::shown(view_.chorus_marker, !loading && width > 0);
        if (width > 0 && (view_.chorus_x != start || view_.chorus_width != width)) {
            view_.chorus_x = start;
            view_.chorus_width = width;
            lv_obj_set_x(view_.chorus_marker, layout::player_dock.progress.x + layout::progress_inset + start);
            lv_obj_set_width(view_.chorus_marker, width);
        }
        const double shown = view_.slider_drag ? duration * lv_slider_get_value(view_.slider) / 10000.0 : pos;
        setLabel(view_.elapsed, timeLabel(shown));
        setLabel(view_.duration, timeLabel(duration));
        const auto control = layout::control_order[player_control_index_];
        setLabel(view_.control_hint, player_more_focused_ ? "更多操作" : player_artist_focused_ ? "查看歌手" :
            !player_controls_focused_ ? std::string{} : control == Control::Effect ? effectsHint() : hints[static_cast<int>(control)]);
        if (!queue_drawer_open_) {
            auto *focus = player_more_focused_ ? view_.player_more : player_artist_focused_ ? view_.artist_btn : player_controls_focused_ ?
                view_.controls[static_cast<int>(control)].box : view_.slider;
            focusView(input_barrier_.active() ? nullptr : focus);
        }
    }
}

void App::bindArtistButton(lv_obj_t *obj) {
    view_.artist_btn = obj;
    tv::focusStyle(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_style_bg_color(obj, lv_color_hex(tv::glass), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(obj, LV_OPA_60, LV_STATE_PRESSED);
    bindClick(obj, {ViewCommand::OpenCurrentArtist}, LV_EVENT_SHORT_CLICKED);
}

void App::buildPlayerView() {
    auto *root = view_.root;
    view_.background = root;
    tv::gradient(root, 0x392c43, tv::bg);
    const auto style = static_cast<PlayerStyle>(settings_.player_style);
    const bool immersive = style == PlayerStyle::Immersive;
    if (style == PlayerStyle::FallCover) {
        view_.cover = makeArtwork(root, layout::fall_cover, cover_url_, layout::width, 0);
        auto *shade = tv::panel(root, layout::fall_cover);
        tv::gradient(shade, 0x11131c, 0x080910, LV_OPA_50, LV_OPA_COVER);
        view_.title = makeLabel(root, layout::fall_title, {}, 54, tv::white, true);
        view_.subtitle = makeLabel(root, layout::fall_artist, {}, 26, tv::secondary, true);
        lv_obj_set_style_radius(view_.subtitle, 12, 0);
        bindArtistButton(view_.subtitle);
        view_.immersive_lyric = makeLabel(root, layout::fall_lyric, {}, 29, tv::white, true);
        lyricHighlightStyle(view_.immersive_lyric);
        view_.fall_lyric_second = makeLabel(root, layout::fall_lyric_second, {}, 22, tv::secondary, true);
    } else if (style != PlayerStyle::Lyrics) {
        const auto arm = immersive ? layout::tonearm_immersive : layout::tonearm_vinyl;
        const auto stage = immersive ? layout::immersive_stage : layout::vinyl_stage;
        view_.disc_stage = tv::panel(root, stage, 0, tv::bg, LV_OPA_TRANSP);
        view_.disc = buildDiscGroup(disc_failed_cover_ ? *disc_failed_cover_ : cover_url_);
        view_.arm.image = lv_image_create(view_.disc_stage);
        lv_obj_remove_flag(view_.arm.image, LV_OBJ_FLAG_CLICKABLE);
        tv::place(view_.arm.image, tv::relative(arm, stage));
        lv_image_set_inner_align(view_.arm.image, LV_IMAGE_ALIGN_CENTER);
        lv_image_set_antialias(view_.arm.image, true);
        setIcon(view_.arm, "tonearm");
        lv_image_set_pivot(view_.arm.image, layout::tonearm_pivot.x, layout::tonearm_pivot.y);
        if (immersive) {
            view_.immersive_title = makeLabel(root, layout::immersive_title, {}, 25, tv::white, true);
            lv_obj_set_style_radius(view_.immersive_title, 10, 0);
            bindArtistButton(view_.immersive_title);
            view_.immersive_lyric = makeLabel(root, layout::immersive_lyric, {}, 23, tv::secondary, true);
            lyricHighlightStyle(view_.immersive_lyric);
        } else {
            const auto info = layout::player_dock.identity;
            view_.title = makeLabel(root, {info.x, info.y + 8, info.w, 58}, {}, 41);
            const auto artist = layout::vinyl_artist;
            auto *artist_btn = tv::panel(root, artist, 10, tv::surface, LV_OPA_TRANSP);
            bindArtistButton(artist_btn);
            view_.subtitle = makeLabel(artist_btn, {8, 4, artist.w - 16, 34}, {}, 25, tv::secondary);
            view_.vinyl_status = tv::panel(root, layout::vinyl_status, LV_RADIUS_CIRCLE, tv::glass);
            bindClick(view_.vinyl_status, {ViewCommand::EffectsOpen});
            view_.now_title = makeLabel(view_.vinyl_status, {8, 5, 434, 24}, {}, 17, tv::white, true);
            buildLyricPane(root, layout::vinyl_lyrics, false, true);
        }
    } else {
        const auto badge = layout::mini_disc_badge;
        view_.mini_badge = tv::panel(root, badge, 18, tv::surface, LV_OPA_80);
        auto *disc_switch = tv::panel(view_.mini_badge, layout::mini_disc_switch, 18, tv::glass, LV_OPA_TRANSP);
        lv_obj_set_style_bg_opa(disc_switch, LV_OPA_60, LV_STATE_PRESSED);
        bindClick(disc_switch, {ViewCommand::VinylStyle}, LV_EVENT_SHORT_CLICKED);
        view_.mini_disc.image = lv_image_create(disc_switch);
        lv_obj_remove_flag(view_.mini_disc.image, LV_OBJ_FLAG_CLICKABLE);
        tv::place(view_.mini_disc.image, layout::lyric_disc);
        lv_image_set_inner_align(view_.mini_disc.image, LV_IMAGE_ALIGN_CENTER);
        lv_image_set_antialias(view_.mini_disc.image, true);
        setIcon(view_.mini_disc, "disc");
        lv_image_set_scale(view_.mini_disc.image, layout::lyric_disc.w * LV_SCALE_NONE / 512);
        view_.cover = makeArtwork(disc_switch, layout::lyric_disc_cover, cover_url_, 160, LV_RADIUS_CIRCLE);
        auto *artist_btn = tv::panel(view_.mini_badge, layout::mini_disc_artist, 15, tv::surface, LV_OPA_TRANSP);
        bindArtistButton(artist_btn);
        view_.title = makeLabel(artist_btn, {5, 12, badge.w - 92, 27}, {}, 19);
        view_.subtitle = makeLabel(artist_btn, {5, 41, badge.w - 92, 23}, {}, 15, tv::secondary);
        buildLyricPane(root, layout::full_lyrics_viewport, true, false);
        bindClick(view_.lyric_pane, {ViewCommand::PureModeEnter}, LV_EVENT_SHORT_CLICKED);
        bindClick(view_.lyric_status, {ViewCommand::PureModeEnter}, LV_EVENT_SHORT_CLICKED);
        bindClick(root, {ViewCommand::PureModeEnter}, LV_EVENT_SHORT_CLICKED);
    }
    view_.top_bar = tv::panel(root, layout::player_top_bar, 0, tv::bg, LV_OPA_TRANSP);
    buildBack(view_.top_bar);
    view_.player_more = makeButton(view_.top_bar, layout::player_more_button,
                                   {ViewCommand::OpenMoreActions}, "更多").box;
    auto *pure = makeButton(view_.top_bar, layout::pure_mode_button, {ViewCommand::PureModeEnter}, "纯净模式").box;
    auto *screen_off = makeButton(view_.top_bar, layout::screen_off_button, {ViewCommand::ScreenOff}, "息屏").box;
    lv_obj_set_style_radius(pure, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_radius(screen_off, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    view_.dock = tv::panel(root, {0, 0, layout::width, layout::height}, 0, tv::bg, LV_OPA_TRANSP);
    buildPlaybackControls(view_.dock, layout::player_dock);
    buildQueueDrawer(root);
}

void App::enterPureMode() {
    if (screen_ != Screen::Player || screen_off_ || pure_mode_ || queue_drawer_open_ || playerModalOpen()) return;
    if (artist_request_ || detail_request_) cancelBrowseTasks();
    cancelTouch();
    lv_port_.blockPointer(true);
    player_more_focused_ = player_artist_focused_ = false;
    pure_mode_ = true;
    view_.slider_drag = false;
    toast_until_ = volume_until_ = 0;
}

void App::leavePureMode(double now) {
    pure_mode_ = false;
    player_artist_focused_ = false;
    player_last_input_ = now;
    cancelDiscGesture(now);
    lockInput(now, 0.22);
}

void App::updatePlayerVisuals(double now) {
    const double step = player_frame_at_ > 0.0 ? std::clamp(now - player_frame_at_, 0.0, 0.1) : 0.0;
    player_frame_at_ = now;
    if (screen_ != Screen::Player) return;
    if (!pure_mode_ && settings_.player_style == static_cast<int>(PlayerStyle::Immersive) &&
        settings_.auto_immersive && !queue_drawer_open_ && !playerModalOpen() && !input_barrier_.active() &&
        !artist_request_ && !view_.slider_drag && !raw_touch_.count && now - player_last_input_ >= 8.0) {
        enterPureMode();
    }
    pure_progress_ = std::clamp(pure_progress_ + (pure_mode_ ? 1 : -1) * step / 0.22, 0.0, 1.0);
    const bool playing = player_.state() == Player::State::Playing;
    if (playing && disc_motion_.phase != DiscPhase::Drag)
        disc_angle_ = std::fmod(disc_angle_ + 22.0 * step, 360.0);
    const bool on_record = playing && disc_motion_.phase == DiscPhase::Rest;
    const double target = on_record ? 0.0 : -22.0;
    const double travel = (on_record ? 165 : 220) * step;
    tonearm_angle_ += std::clamp(target - tonearm_angle_, -travel, travel);
}

void App::syncPlayerView() {
    const double now = clockSeconds();
    if (!view_.fall_lyric_second) setAtmosphere(view_.background, cover_url_);
    if (view_.disc.box) setArtwork(view_.disc.cover, disc_failed_cover_ ? *disc_failed_cover_ : cover_url_);
    else setArtwork(view_.cover, cover_url_);
    const auto title = playing_id_ ? player_.title() : serial_play_pending_ ? "正在获取播放地址…" : "未在播放";
    const auto *song = currentSong();
    const bool artist_available = song && !serial_play_pending_;
    const std::string artist = song ? song->artist : std::string{};
    if (!song) player_artist_focused_ = false;
    setLabel(view_.title, title);
    setLabel(view_.subtitle, song ? (artist.empty() ? "查看歌手" : artist) + std::string(" ›") : std::string{});
    tv::enabled(view_.artist_btn, artist_available && !pure_mode_ && !input_barrier_.active());
    const auto quality = active_quality_ >= 0 ? active_quality_ : settings_.quality_index;
    const auto *quality_label = player_.cached() ? "歌曲缓存" :
        song && active_quality_ < 0 ? "音质未知" : qualityFullLabel(quality);
    setLabel(view_.now_title, std::string(quality_label) +
                             " · " + effectsLabel());
    const bool lyric_style = settings_.player_style == static_cast<int>(PlayerStyle::Lyrics);
    if (view_.disc.box) {
        syncDiscGroups(now);
        const int angle = (static_cast<int>(std::lround(tonearm_angle_ * 10.0)) + 3600) % 3600;
        if (lv_image_get_rotation(view_.arm.image) != angle) lv_image_set_rotation(view_.arm.image, angle);
    } else if (view_.mini_disc.image && !pure_mode_) {
        const int angle = static_cast<int>(std::lround(disc_angle_ * 10.0)) % 3600;
        if (lv_image_get_rotation(view_.mini_disc.image) != angle) {
            lv_image_set_rotation(view_.mini_disc.image, angle);
            lv_image_set_rotation(view_.cover, angle);
        }
    }
    syncPureLayout();
    if (view_.fall_lyric_second) {
        const double position = player_.position();
        const int active = currentLyric(position);
        setLabel(view_.immersive_lyric, active >= 0 ? lyrics_[active].text : lyrics_.empty() ? lyricMessage() : "");
        std::string second;
        if (active >= 0 && settings_.lyric_display < 2) second = lyrics_[active].translation;
        if (active >= 0 && second.empty() && settings_.lyric_display == 0) second = lyrics_[active].roman;
        if (second.empty() && active + 1 < static_cast<int>(lyrics_.size())) second = lyrics_[active + 1].text;
        setLabel(view_.fall_lyric_second, second);
        syncLyricHighlight(view_.immersive_lyric, active, position);
    } else if (view_.immersive_title) {
        setLabel(view_.immersive_title, !song ? title : artist.empty() ? title + " ›" : title + "  ·  " + artist + " ›");
        const int active = currentLyric(player_.position());
        setLabel(view_.immersive_lyric, active >= 0 ? lyrics_[active].text : lyrics_.empty() ? lyricMessage() : "");
        syncLyricHighlight(view_.immersive_lyric, active, player_.position());
    } else {
        syncLyricsView(lyric_style, !lyric_style);
    }
    const bool chrome = !pure_mode_ && pure_progress_ == 0;
    tv::shown(view_.top_bar, chrome);
    tv::shown(view_.mini_badge, chrome);
    tv::shown(view_.vinyl_status, chrome);
    tv::shown(view_.dock, chrome);
    if (!chrome) focusView(nullptr);
    else syncPlaybackControls(true);
    syncQueueDrawer();
}

void App::syncPureLayout() {
    if (!view_.immersive_title && !view_.fall_lyric_second) return;
    const int progress = static_cast<int>(std::lround(256 * playback::ease(pure_progress_)));
    if (progress == view_.pure_layout_step) return;
    view_.pure_layout_step = progress;
    auto interpolate = [progress](SDL_Rect area, SDL_Rect clean) {
        area.y += (clean.y - area.y) * progress / 256;
        area.h += (clean.h - area.h) * progress / 256;
        return area;
    };
    if (view_.fall_lyric_second) {
        const auto move = [&](lv_obj_t *obj, SDL_Rect normal) {
            normal.y += progress * layout::fall_pure_offset / 256;
            tv::place(obj, normal);
        };
        move(view_.title, layout::fall_title);
        move(view_.subtitle, layout::fall_artist);
        move(view_.immersive_lyric, layout::fall_lyric);
        move(view_.fall_lyric_second, layout::fall_lyric_second);
        return;
    }
    tv::place(view_.immersive_title, interpolate(layout::immersive_title, layout::clean_immersive_title));
    tv::place(view_.immersive_lyric, interpolate(layout::immersive_lyric, layout::clean_immersive_lyric));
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
    lv_obj_add_event_cb(view_.lyric_pane, &App::lyricScrolled, LV_EVENT_SCROLL, this);
    view_.lyric_status = makeLabel(parent, {box.x, box.y + box.h / 2 - 19, box.w, 50}, {},
                                  compact ? 20 : 25, tv::secondary, centered);
}

void App::lyricScrolled(lv_event_t *event) {
    auto &app = *static_cast<App *>(lv_event_get_user_data(event));
    auto *pane = lv_event_get_current_target_obj(event);
    if (app.lv_port_.touchActive() && lv_indev_get_scroll_obj(app.lv_port_.pointer()) == pane) {
        app.view_.lyric_manual_until = clockSeconds() + 3.6;
    }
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
        for (int i = 0; i < static_cast<int>(lyrics_.size()); ++i) {
            const auto &line = lyrics_[i];
            LvLyricRow row;
            row.box = tv::panel(pane, {0, 0, width, LV_SIZE_CONTENT}, 8, tv::glass, LV_OPA_TRANSP);
            lv_obj_add_flag(row.box, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
            lv_obj_set_style_bg_opa(row.box, LV_OPA_30, LV_STATE_PRESSED);
            bindClick(row.box, {ViewCommand::LyricSeek, i}, LV_EVENT_SHORT_CLICKED);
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
        view_.lyric_manual_until = 0;
    }
    const double position = player_.position();
    const int active = currentLyric(position);
    if (active >= 0) syncLyricHighlight(view_.lyrics[active].main, active, position);
    const bool touching = lv_port_.touchActive() || raw_touch_.count;
    const bool manual = view_.lyric_manual_until > 0;
    const bool restore = manual && !touching && clockSeconds() >= view_.lyric_manual_until;
    if (active == view_.lyric_active && !view_.lyric_recenter && !restore) return;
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
    if (touching || (manual && !restore) || lv_obj_is_scrolling(pane)) {
        if (!manual) view_.lyric_recenter = true;
        return;
    }
    lv_obj_update_layout(pane);
    auto *anchor = view_.lyrics[std::max(0, active)].box;
    lv_area_t row_box{}, pane_box{};
    lv_obj_get_coords(anchor, &row_box);
    lv_obj_get_coords(pane, &pane_box);
    const int dst = lv_obj_get_scroll_y(pane) + (row_box.y1 + row_box.y2 - pane_box.y1 - pane_box.y2) / 2;
    lv_obj_scroll_to_y(pane, dst, !restore && (previous == -2 || view_.lyric_recenter) ? LV_ANIM_OFF : LV_ANIM_ON);
    view_.lyric_recenter = false;
    view_.lyric_manual_until = 0;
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
    makeLabel(view_.queue_panel, layout::queue_title, "播放队列", 27);
    view_.queue_handoff = makeButton(view_.queue_panel, layout::queue_handoff,
        {ViewCommand::QueueHandoff}, "后台播放");
    view_.queue_close = makeButton(view_.queue_panel, layout::queue_close,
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
    setLabel(view_.queue_handoff.label, handoff_pending_ ? "发送中…" : "后台播放");
    tv::enabled(view_.queue_handoff.box, !handoff_pending_);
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
