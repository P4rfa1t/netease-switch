#include "app.hpp"
#include "dsp.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include "util.hpp"

namespace ntv {
namespace {

static_assert(layout::quality_rows == tv::audio_quality_count);

std::string cacheSizeLabel(uint64_t bytes) {
    const auto tenths = bytes * 10 / (1024 * 1024);
    if (!tenths && bytes) return std::to_string(bytes / 1024) + " KiB";
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " MiB";
}

constexpr std::array<const char *, 7> playback_settings{
    "默认音质", "播放模式", "默认播放样式", "沉浸自动进入纯净模式",
    "歌词翻译和罗马音", "EQ 音效预设", "混响预设"
};

CoverRequest coverRequest(const std::string &url, int size, CoverStyle style) {
    if (url.empty()) return {{}, {}, style};
    CoverRequest result{sizedImageUrl(url, size), {}, style};
    result.key = std::to_string(style.width) + "x" + std::to_string(style.height) + "/" +
                 std::to_string(style.radius) + "/" + std::to_string(style.fade) + ":" + result.url;
    return result;
}

bool artworkInViewport(lv_obj_t *image, const lv_obj_t *root, int margin) {
    const auto box = [](const lv_obj_t *obj) {
        lv_area_t coords;
        lv_obj_get_coords(obj, &coords);
        return SDL_Rect{coords.x1, coords.y1, lv_area_get_width(&coords), lv_area_get_height(&coords)};
    };
    auto area = box(image);
    if (!clipArtwork(area, {0, 0, layout::width, layout::height}, margin, margin)) return false;
    for (auto *obj = image; obj && obj != root; obj = lv_obj_get_parent(obj)) {
        if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return false;
        if (obj == image || lv_obj_get_parent(obj) == nullptr) continue;
        const auto direction = lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLLABLE) ? lv_obj_get_scroll_dir(obj) : LV_DIR_NONE;
        if (!clipArtwork(area, box(obj), direction & LV_DIR_HOR ? margin : 0, direction & LV_DIR_VER ? margin : 0))
            return false;
    }
    return true;
}

} // namespace

lv_obj_t *App::makeLabel(lv_obj_t *parent, SDL_Rect box, const std::string &text, unsigned size,
                         uint32_t color, bool centered) {
    auto *obj = lv_label_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(obj, lv_font_.font(size), 0);
    lv_obj_set_style_text_align(obj, centered ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_long_mode(obj, box.h == LV_SIZE_CONTENT ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
    tv::place(obj, box);
    lv_obj_add_event_cb(obj, &App::viewDeleted, LV_EVENT_DELETE, this);
    setLabel(obj, text);
    return obj;
}

void App::setLabel(lv_obj_t *obj, const std::string &text) {
    if (!obj) return;
    auto [item, inserted] = view_.labels.try_emplace(obj, text);
    if (inserted || item->second != text) {
        item->second = text;
        lv_label_set_text(obj, text.c_str());
    }
}

void App::bindClick(lv_obj_t *obj, ViewAction action, lv_event_code_t code) {
    if (view_.actions.insert_or_assign(obj, action).second) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(obj, &App::viewClicked, code, this);
        lv_obj_add_event_cb(obj, &App::viewDeleted, LV_EVENT_DELETE, this);
    }
}

void App::viewClicked(lv_event_t *event) {
    auto &app = *static_cast<App *>(lv_event_get_user_data(event));
    auto *target = lv_event_get_current_target_obj(event);
    if (app.screen_off_ || app.pure_mode_ || app.input_barrier_.active() ||
        lv_obj_has_state(target, LV_STATE_DISABLED)) return;
    const auto action = app.view_.actions.find(target);
    if (action != app.view_.actions.end()) app.view_action_ = action->second;
}

void App::viewDeleted(lv_event_t *event) {
    auto &app = *static_cast<App *>(lv_event_get_user_data(event));
    auto *obj = lv_event_get_current_target_obj(event);
    app.view_.actions.erase(obj);
    app.view_.art.erase(obj);
    app.view_.labels.erase(obj);
    if (app.view_.focus == obj) app.view_.focus = nullptr;
}

LvButton App::makeButton(lv_obj_t *parent, SDL_Rect box, ViewAction action, const std::string &text,
                         const char *icon, bool primary) {
    LvButton button;
    button.box = lv_button_create(parent);
    lv_obj_remove_style_all(button.box);
    tv::place(button.box, box);
    lv_obj_remove_flag(button.box, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE));
    lv_obj_add_flag(button.box, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(button.box, LV_RADIUS_CIRCLE, 0);
    tv::fill(button.box, primary ? tv::red : tv::card);
    lv_obj_set_style_bg_color(button.box, lv_color_hex(0x342f3b), LV_STATE_PRESSED);
    lv_obj_set_style_opa(button.box, LV_OPA_50, LV_STATE_DISABLED);
    tv::focusStyle(button.box);
    bindClick(button.box, action);
    if (icon) {
        button.image = lv_image_create(button.box);
        lv_obj_remove_flag(button.image, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
        const int size = std::min(box.h - 12, box.h >= 60 ? 34 : 26);
        tv::place(button.image, {text.empty() ? (box.w - size) / 2 : 20, (box.h - size) / 2, size, size});
        lv_image_set_inner_align(button.image, LV_IMAGE_ALIGN_STRETCH);
        setIcon(button, icon);
    }
    if (!icon || !text.empty()) {
        const int left = icon ? 58 : 5;
        const unsigned size = box.h >= 52 ? 22 : 17;
        const auto *font = lv_font_.font(size);
        button.label = makeLabel(button.box, {left, (box.h - font->line_height) / 2, box.w - left - 5,
                                              font->line_height}, text, size, tv::white, !icon);
    }
    return button;
}

void App::setIcon(LvButton &button, const char *name) {
    if (button.image && button.icon != name && assets_.bindIcon(button.image, name)) button.icon = name;
}

lv_obj_t *App::makeArtwork(lv_obj_t *parent, SDL_Rect box, const std::string &url, int size, int radius,
                           int fade, bool always_request) {
    auto *img = lv_image_create(parent);
    lv_obj_remove_style_all(img);
    lv_obj_remove_flag(img, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    tv::place(img, box);
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_CENTER);
    const CoverStyle style{box.w, box.h, radius == LV_RADIUS_CIRCLE ? std::min(box.w, box.h) / 2 : radius, fade};
    view_.art.emplace(img, LvArtwork{{{}, {}, style}, {}, std::max(size, std::max(box.w, box.h)), false, always_request});
    lv_obj_add_event_cb(img, &App::viewDeleted, LV_EVENT_DELETE, this);
    assets_.bindImage(img, {});
    setArtwork(img, url);
    return img;
}

lv_obj_t *App::makeCoverCard(lv_obj_t *parent, int w, int h, const std::string &cover,
                            const std::string &title, const std::string &badge, ViewAction action) {
    auto *box = tv::panel(parent, {0, 0, w, h}, 18);
    tv::focusStyle(box);
    bindClick(box, action);
    makeArtwork(box, {0, 0, w, h}, cover, 360, 18, std::min(h, 100));
    makeLabel(box, {14, h - 42, w - 28, 33}, title, h >= 180 ? 22 : 19);
    if (!badge.empty()) {
        const int width = std::min(105, w - 24);
        auto *label = makeLabel(box, {w - width - 10, 10, width, 28}, badge, 15, tv::white, true);
        tv::fill(label, 0x1b1521, LV_OPA_80);
        lv_obj_set_style_radius(label, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_top(label, 3, 0);
    }
    return box;
}

void App::setArtwork(lv_obj_t *img, const std::string &url) {
    if (!img) return;
    auto item = view_.art.find(img);
    if (item == view_.art.end() || item->second.original_url == url) return;
    auto &art = item->second;
    art.original_url = url;
    art.request = coverRequest(url, art.download_size, art.request.style);
    assets_.bindImage(img, {});
    art.bind_pending = !art.request.key.empty();
    artwork_scan_at_ = 0;
}

void App::syncArtwork() {
    const double now = clockSeconds();
    if (now < artwork_scan_at_) return;
    artwork_scan_at_ = now + 0.12;
    constexpr int preload = 240;
    std::unordered_set<std::string> wanted;
    std::vector<const CoverRequest *> visible, nearby;
    if (!view_.atmosphere.key.empty()) {
        wanted.insert(view_.atmosphere.key);
        nearby.push_back(&view_.atmosphere);
    }
    for (auto &[img, art] : view_.art) {
        if (art.request.key.empty() || (!art.always_request && !artworkInViewport(img, view_.root, preload))) continue;
        if (art.bind_pending) art.bind_pending = !assets_.bindImage(img, art.request.key);
        if (wanted.insert(art.request.key).second) {
            (art.always_request || artworkInViewport(img, view_.root, 0) ? visible : nearby).push_back(&art.request);
        }
    }
    {
        std::lock_guard<std::mutex> lock(cover_mutex_);
        cover_queue_.erase(std::remove_if(cover_queue_.begin(), cover_queue_.end(), [&](const CoverRequest &item) {
            if (wanted.count(item.key)) return false;
            cover_queued_.erase(item.key);
            return true;
        }), cover_queue_.end());
    }
    for (auto *request : nearby) requestCover(*request, false);
    for (auto *request : visible) requestCover(*request, true);
}

void App::setAtmosphere(lv_obj_t *obj, const std::string &url) {
    if (!obj) return;
    if (view_.atmosphere_url != url) {
        view_.atmosphere_url = url;
        view_.atmosphere = coverRequest(url, 96, {12, 12, 0, 0});
        artwork_scan_at_ = 0;
    }
    uint8_t r = 39, g = 46, b = 58;
    assets_.imageAccent(view_.atmosphere.key, r, g, b);
    const lv_color_t color{b, g, r};
    if (!lv_color_eq(lv_obj_get_style_bg_color(obj, LV_PART_MAIN), color)) {
        lv_obj_set_style_bg_color(obj, color, 0);
    }
}

bool App::playerModalOpen() const {
    return more_popup_ != MorePopup::Closed || quality_picker_index_ >= 0 ||
        effects_picker_tab_ >= 0 || artist_picker_index_ >= 0;
}

void App::focusView(lv_obj_t *obj, bool scroll, lv_anim_enable_t animation) {
    if (more_popup_ != MorePopup::Closed) {
        const auto count = static_cast<int>(view_.more_choices.size());
        if (obj != (more_index_ < count ? view_.more_choices[more_index_] : nullptr)) return;
    }
    if (audio_cache_list_open_) {
        const auto count = static_cast<int>(view_.cache_choices.size());
        if (obj != (audio_cache_selected_ < count ? view_.cache_choices[audio_cache_selected_] : nullptr)) return;
    }
    if (artist_picker_index_ >= 0 &&
        (artist_picker_index_ >= static_cast<int>(view_.artist_choices.size()) ||
         obj != view_.artist_choices[artist_picker_index_])) return;
    if (quality_picker_index_ >= 0 && obj != view_.quality_choices[quality_picker_index_]) return;
    if (effects_picker_tab_ >= 0) {
        const auto &choices = view_.effects_choices[effects_picker_tab_];
        if (effects_picker_index_ >= static_cast<int>(choices.size()) || obj != choices[effects_picker_index_]) return;
    }
    if (view_.focus == obj) return;
    if (view_.focus) {
        lv_obj_remove_state(view_.focus, LV_STATE_FOCUSED);
        lv_obj_invalidate(view_.focus);
    }
    view_.focus = obj;
    if (!obj) return;
    lv_obj_add_state(obj, LV_STATE_FOCUSED);
    lv_obj_invalidate(obj);
    if (!scroll || lv_port_.touchActive()) return;
    auto *parent = lv_obj_get_parent(obj);
    if (view_.media_grid && parent == view_.scroll) return;
    if (!parent || !lv_obj_has_flag(parent, LV_OBJ_FLAG_SCROLLABLE)) return;
    lv_obj_scroll_to_view(obj, animation);
    if (parent != view_.scroll && lv_obj_get_parent(parent) == view_.scroll)
        lv_obj_scroll_to_view(parent, LV_ANIM_OFF);
}

void App::buildBack(lv_obj_t *parent, const char *title) {
    view_.back = makeButton(parent, layout::back, {ViewCommand::Back}, {}, "back").box;
    if (title) makeLabel(parent, layout::back_title, title, 26);
}

void App::shutdownLvglView() {
    if (!lv_is_initialized()) return;
    if (view_.root) lv_obj_delete(view_.root);
    if (toast_box_) lv_obj_delete(toast_box_);
    if (volume_box_) lv_obj_delete(volume_box_);
    if (screen_off_layer_) lv_obj_delete(screen_off_layer_);
    view_ = {};
    view_key_.reset();
    toast_box_ = toast_label_ = volume_box_ = volume_label_ = volume_bar_ = nullptr;
    screen_off_layer_ = nullptr;
    screen_off_labels_ = {};
}

void App::syncLvglView() {
    if (!lv_port_.display() || refreshing_view_) return;
    refreshing_view_ = true;
    const auto key = std::make_tuple(screen_, screen_ == Screen::Home ? page_ : Page::Recommend,
        screen_ == Screen::Home ? home_view_ : HomeView::Main,
        screen_ == Screen::Home && home_view_ == HomeView::Playlists ? mine_section_ :
            screen_ == Screen::Settings ? settings_focus_.tab : 0,
        screen_ == Screen::Player ? settings_.player_style : 0,
        screen_ == Screen::Home ? ui_revision_ : screen_ == Screen::Playlist ? track_revision_ : 0);
    const bool rebuild = view_key_ != key;
    if (rebuild) {
        if (view_.root) {
            cancelTouch();
            lv_obj_delete(view_.root);
        }
        view_ = {};
        view_key_ = key;
        artwork_scan_at_ = 0;
        auto *screen = lv_display_get_screen_active(lv_port_.display());
        lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
        tv::fill(screen, tv::bg);
        view_.root = tv::panel(screen, {0, 0, layout::width, layout::height}, 0, tv::bg);
        switch (screen_) {
        case Screen::Login: buildLoginView(); break;
        case Screen::Home: buildHomeView(); break;
        case Screen::Playlist: buildPlaylistView(); break;
        case Screen::Player: buildPlayerView(); break;
        case Screen::Settings: buildSettingsView(); break;
        }
    }
    switch (screen_) {
    case Screen::Login: syncLoginView(); break;
    case Screen::Home: syncHomeView(); break;
    case Screen::Playlist: syncPlaylistView(); break;
    case Screen::Player: syncPlayerView(); break;
    case Screen::Settings: syncSettingsView(); break;
    }
    syncQualityPicker();
    syncEffectsPicker();
    syncArtistPicker();
    syncMorePopup();
    syncAudioCachePopup();
    if (rebuild) lv_obj_update_layout(view_.root);
    syncArtwork();
    syncOverlays();
    refreshing_view_ = false;
}

void App::syncQualityPicker() {
    if (quality_picker_index_ < 0) {
        tv::shown(view_.quality_scrim, false);
        return;
    }
    if (!view_.quality_scrim) {
        view_.quality_scrim = tv::panel(view_.root, {0, 0, layout::width, layout::height}, 0, 0x08060d, LV_OPA_70);
        bindClick(view_.quality_scrim, {ViewCommand::QualityDismiss});
        const auto box = layout::quality_picker;
        auto *card = tv::panel(view_.quality_scrim, box, 24, tv::surface);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        makeLabel(card, {24, 15, box.w - 48, 35}, "选择音质", 27);
        makeLabel(card, {24, 54, box.w - 48, 28}, "确认后将在下次切歌或起播时生效", 18, tv::secondary);
        for (int i = 0; i < static_cast<int>(view_.quality_choices.size()); ++i) {
            const auto w = box.w - 48;
            auto *choice = makeButton(card, layout::qualityRow(i), {ViewCommand::QualityChoose, i}, {}).box;
            view_.quality_choices[i] = choice;
            makeLabel(choice, {16, 9, w - 187, 29}, qualityFullLabel(i), 19);
            view_.quality_choice_details[i] = makeLabel(choice, {w - 160, 10, 146, 28}, {}, 17, tv::secondary);
            lv_obj_set_style_text_align(view_.quality_choice_details[i], LV_TEXT_ALIGN_RIGHT, 0);
        }
    }
    for (int i = 0; i < static_cast<int>(view_.quality_choices.size()); ++i) {
        std::string detail = i == settings_.quality_index ? "已选" : "";
        if (i == active_quality_ && !player_.cached()) detail += detail.empty() ? "正在使用" : " · 正在使用";
        setLabel(view_.quality_choice_details[i], detail);
    }
    tv::shown(view_.quality_scrim, true);
    focusView(view_.quality_choices[quality_picker_index_]);
}

void App::openEffectsPicker() {
    if (screen_ == Screen::Player && (artist_request_ || detail_request_)) cancelBrowseTasks();
    cancelTouch();
    view_.slider_drag = false;
    setEffectsTab(0);
    player_last_input_ = clockSeconds();
}

void App::setEffectsTab(int tab) {
    if (tab < 0 || tab > 1 || effects_picker_tab_ == tab) return;
    effects_picker_tab_ = tab;
    effects_picker_index_ = tab == 0 ? settings_.eq_preset : settings_.reverb_preset;
}

void App::chooseEffect(int index) {
    const bool eq = effects_picker_tab_ == 0;
    if (effects_picker_tab_ < 0 || index < 0 || index > (eq ? AudioDsp::eq_count : AudioDsp::reverb_count)) return;
    effects_picker_index_ = index;
    applyEffects(eq ? index : settings_.eq_preset, eq ? settings_.reverb_preset : index);
}

void App::applyEffects(int eq, int reverb) {
    if (settings_.eq_preset == eq && settings_.reverb_preset == reverb) return;
    settings_.eq_preset = eq;
    settings_.reverb_preset = reverb;
    player_.setEffects(eq, reverb);
    saveUserSettings();
}

std::string App::effectsHint() const {
    return "音效 · " + (settings_.eq_preset || settings_.reverb_preset ? effectsLabel() : "关");
}

void App::syncEffectsPicker() {
    if (effects_picker_tab_ < 0) {
        tv::shown(view_.effects_scrim, false);
        return;
    }
    if (!view_.effects_scrim) {
        view_.effects_scrim = tv::panel(view_.root, {0, 0, layout::width, layout::height}, 0, 0x08060d, LV_OPA_70);
        bindClick(view_.effects_scrim, {ViewCommand::EffectsDismiss});
        const auto box = layout::effects_picker;
        auto *card = tv::panel(view_.effects_scrim, box, 24, tv::surface);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        makeLabel(card, {24, 19, box.w - 48, 42}, "音效", 27);
        for (int tab = 0; tab < 2; ++tab) {
            view_.effects_tabs[tab] = makeButton(card, layout::effects_tabs[tab], {ViewCommand::EffectsTab, tab},
                                                tab == 0 ? "EQ 均衡器" : "混响空间").box;
            auto *list = view_.effects_lists[tab] = tv::panel(card, layout::effects_viewport, 0, tv::surface);
            lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_scroll_dir(list, LV_DIR_VER);
            lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_ACTIVE);
            lv_obj_set_style_pad_all(list, layout::scroll_padding, 0);
            const int w = layout::effects_viewport.w - 2 * layout::scroll_padding;
            const int last = tab == 0 ? AudioDsp::eq_count : AudioDsp::reverb_count;
            for (int i = 0; i <= last; ++i) {
                auto *row = tv::panel(list, {0, i * 51, w, 44}, 12);
                tv::focusStyle(row);
                lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
                lv_obj_set_style_bg_color(row, lv_color_hex(tv::glass), LV_STATE_PRESSED);
                bindClick(row, {ViewCommand::EffectsChoose, i, tab});
                makeLabel(row, {16, 8, w - 136, 30}, tab == 0 ? AudioDsp::eqName(i) : AudioDsp::reverbName(i), 20);
                view_.effects_choices[tab].push_back(row);
                view_.effects_markers[tab].push_back(makeLabel(row, {w - 110, 9, 94, 27}, {}, 17, tv::red_soft, true));
            }
        }
        makeButton(card, layout::effects_footer, {ViewCommand::EffectsReset}, "X 关闭全部音效");
    }
    tv::shown(view_.effects_scrim, true);
    for (int tab = 0; tab < 2; ++tab) {
        const bool active = tab == effects_picker_tab_;
        auto *button = view_.effects_tabs[tab];
        const auto color = lv_color_hex(active ? tv::red : tv::card);
        if (!lv_obj_has_state(button, LV_STATE_PRESSED) &&
            !lv_color_eq(lv_obj_get_style_bg_color(button, LV_PART_MAIN), color))
            lv_obj_set_style_bg_color(button, color, 0);
        tv::shown(view_.effects_lists[tab], active);
        const int selected = tab == 0 ? settings_.eq_preset : settings_.reverb_preset;
        auto &marked = view_.effects_marked[tab];
        if (selected != marked) {
            if (marked >= 0) setLabel(view_.effects_markers[tab][marked], {});
            if (selected > 0) setLabel(view_.effects_markers[tab][selected], "已启用");
            else setLabel(view_.effects_markers[tab][0], "已选");
            marked = selected;
        }
    }
    focusView(view_.effects_choices[effects_picker_tab_][effects_picker_index_], true);
}

void App::syncArtistPicker() {
    if (artist_picker_index_ < 0) {
        if (view_.artist_scrim) {
            lv_obj_delete(view_.artist_scrim);
            view_.artist_scrim = nullptr;
            view_.artist_choices.clear();
        }
        return;
    }
    const auto *song = currentSong();
    if (!song || artist_picker_index_ >= static_cast<int>(song->artists.size())) return;
    if (!view_.artist_scrim) {
        using Picker = layout::ArtistPicker;
        const int count = static_cast<int>(song->artists.size());
        view_.artist_scrim = tv::panel(view_.root, {0, 0, layout::width, layout::height}, 0, 0x08060d, LV_OPA_70);
        bindClick(view_.artist_scrim, {ViewCommand::ArtistDismiss});
        const auto box = Picker::panel(count);
        auto *card = tv::panel(view_.artist_scrim, box, 24, tv::surface);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        makeLabel(card, {24, 19, box.w - 48, 42}, "选择歌手", 27);
        const auto area = Picker::list(count);
        auto *list = tv::panel(card, area, 0, tv::surface);
        lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(list, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_ACTIVE);
        lv_obj_set_style_pad_all(list, layout::scroll_padding, 0);
        const int width = area.w - 2 * layout::scroll_padding;
        for (int i = 0; i < count; ++i) {
            auto *row = tv::panel(list, {0, i * Picker::row_step, width, Picker::row_height}, 12);
            tv::focusStyle(row);
            lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
            lv_obj_set_style_bg_color(row, lv_color_hex(tv::glass), LV_STATE_PRESSED);
            bindClick(row, {ViewCommand::ArtistChoose, i});
            makeLabel(row, {16, 9, width - 32, 30}, song->artists[i].name, 20);
            view_.artist_choices.push_back(row);
        }
    }
    focusView(view_.artist_choices[artist_picker_index_], true);
}

lv_obj_t *App::buildScrollDialog(lv_obj_t *&scrim, const char *title, ViewCommand close, lv_obj_t *&footer) {
    using Dialog = layout::ScrollDialog;
    scrim = tv::panel(view_.root, {0, 0, layout::width, layout::height}, 0, 0x08060d, LV_OPA_70);
    bindClick(scrim, {close});
    auto *card = tv::panel(scrim, Dialog::box, 24, tv::surface);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    makeLabel(card, Dialog::title, title, 28);
    makeButton(card, Dialog::close, {close}, "关闭");
    footer = makeLabel(card, Dialog::footer, {}, 17, tv::secondary);
    auto *list = tv::panel(card, Dialog::list, 0, tv::surface);
    lv_obj_add_flag(list, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
    lv_obj_remove_flag(list, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_set_style_pad_all(list, layout::scroll_padding, 0);
    lv_obj_set_style_pad_row(list, 8, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    return list;
}

void App::syncAudioCachePopup() {
    if (!audio_cache_list_open_ || screen_ != Screen::Settings) {
        if (view_.cache_scrim) lv_obj_delete(view_.cache_scrim);
        view_.cache_scrim = view_.cache_status = nullptr;
        view_.cache_choices.clear();
        return;
    }
    if (!view_.cache_scrim || view_.cache_revision != audio_cache_revision_) {
        if (view_.cache_scrim) lv_obj_delete(view_.cache_scrim);
        view_.cache_revision = audio_cache_revision_;
        view_.cache_choices.clear();
        auto *list = buildScrollDialog(view_.cache_scrim, "已缓存歌曲", ViewCommand::CacheClose, view_.cache_status);
        const int w = layout::ScrollDialog::list.w - 2 * layout::scroll_padding;
        for (int i = 0; i < static_cast<int>(audio_cache_entries_.size()); ++i) {
            const auto &entry = audio_cache_entries_[i];
            const auto *song = cachedSongMetadata(entry.id);
            auto *row = tv::panel(list, {0, 0, w, 68}, 13);
            tv::focusStyle(row);
            lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
            bindClick(row, {ViewCommand::CachePlay, i, 0, entry.id});
            makeLabel(row, {16, 7, w - 252, 31}, song ? song->name : "歌曲 " + std::to_string(entry.id), 21);
            makeLabel(row, {16, 40, w - 252, 24}, song ? song->artist : std::string{}, 16, tv::secondary);
            makeLabel(row, {w - 235, 22, 110, 26}, cacheSizeLabel(entry.bytes), 17, tv::secondary, true);
            auto *remove = makeButton(row, {w - 116, 13, 102, 42}, {ViewCommand::CacheRemove, i, 0, entry.id}, "删除").box;
            lv_obj_add_flag(remove, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
            view_.cache_choices.push_back(row);
        }
        lv_obj_update_layout(list);
    }
    setLabel(view_.cache_status, audio_cache_removing_id_ ? "正在删除…" :
        audio_cache_request_ ? "正在读取缓存…" : !audio_cache_error_.empty() ? audio_cache_error_ :
        audio_cache_entries_.empty() ? "暂无已缓存歌曲" : "A 离线播放 · X 删除");
    if (view_.cache_choices.empty()) focusView(nullptr);
    else focusView(view_.cache_choices[audio_cache_selected_], true);
}

void App::syncMorePopup() {
    using Picker = layout::MorePicker;
    const auto discard = [&] {
        if (view_.more_scrim) lv_obj_delete(view_.more_scrim);
        view_.more_scrim = nullptr;
        view_.more_timer_label = nullptr;
        view_.more_choices.clear();
        view_.more_labels.clear();
        view_.more_status.clear();
        view_.more_kind = 0;
    };
    if (more_popup_ == MorePopup::Closed || screen_ != Screen::Player) {
        discard();
        return;
    }
    const bool actions = more_popup_ == MorePopup::Actions;
    const bool targets = more_popup_ == MorePopup::PlaylistTargets;
    std::vector<std::string> labels;
    std::string status;
    if (actions) {
        labels = {"定时关闭", "加入歌单", fm_mode_ ? "不喜欢 · 移入 FM 垃圾桶" : "不喜欢"};
        if (fm_mode_) labels.push_back("FM 跳过");
    } else if (targets) {
        labels.push_back("+ 新建歌单");
        for (const auto &p : playlist_targets_) labels.push_back(p.name);
        if (playlist_targets_request_) status = "正在加载自建歌单…";
        else status = playlist_target_error_;
    } else {
        labels = {"关闭", "播完当前曲", "15分钟", "30分钟", "60分钟"};
    }
    const int count = static_cast<int>(labels.size());
    more_index_ = std::clamp(more_index_, 0, count - 1);
    if (view_.more_kind != static_cast<int>(more_popup_) || view_.more_labels != labels || view_.more_status != status) {
        discard();
        view_.more_kind = static_cast<int>(more_popup_);
        view_.more_labels = std::move(labels);
        view_.more_status = std::move(status);
        view_.more_scrim = tv::panel(view_.root, {0, 0, layout::width, layout::height}, 0, 0x08060d, LV_OPA_70);
        bindClick(view_.more_scrim, {ViewCommand::MoreDismiss});
        const int rows = count + !view_.more_status.empty();
        auto *panel = tv::panel(view_.more_scrim, Picker::panel(rows), 24, tv::surface);
        lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);
        makeLabel(panel, Picker::title, actions ? "更多操作" : targets ? "加入歌单" : "定时关闭", 27);
        const auto area = Picker::list(rows);
        auto *list = tv::panel(panel, area, 0, tv::surface);
        lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(list, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_ACTIVE);
        lv_obj_set_style_pad_all(list, layout::scroll_padding, 0);
        const int width = area.w - 2 * layout::scroll_padding;
        for (int i = 0; i < count; ++i) {
            auto *row = tv::panel(list, {0, i * Picker::row_step, width, Picker::row_height}, 12);
            tv::focusStyle(row);
            lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
            bindClick(row, {targets ? ViewCommand::PlaylistTargetChoose : ViewCommand::MoreChoose, i});
            const bool timer = actions && i == 0;
            makeLabel(row, {16, 9, timer ? 170 : width - 32, 30}, view_.more_labels[i], 20);
            if (timer) {
                view_.more_timer_label = makeLabel(row, {192, 10, width - 208, 30}, {}, 18, tv::secondary);
                lv_obj_set_style_text_align(view_.more_timer_label, LV_TEXT_ALIGN_RIGHT, 0);
            }
            view_.more_choices.push_back(row);
        }
        if (!view_.more_status.empty())
            makeLabel(list, {16, count * Picker::row_step + 9, width - 32, 30}, view_.more_status, 18, tv::secondary);
    }
    if (actions) {
        const bool song_ready = playing_id_ && !serial_play_pending_;
        for (int i = 1; i < count; ++i) tv::enabled(view_.more_choices[i], song_ready);
        setLabel(view_.more_timer_label, sleepTimerLabel());
    }
    focusView(view_.more_choices[more_index_], true);
}

void App::buildLoginView() {
    tv::gradient(view_.root, 0x322035, tv::bg);
    buildBack(view_.root, "账号登录");
    auto *card = tv::panel(view_.root, {375, 37, 530, 646}, 26, 0x24212b, LV_OPA_90);
    lv_obj_set_style_shadow_color(card, lv_color_hex(0x09080b), 0);
    lv_obj_set_style_shadow_width(card, 30, 0);
    lv_obj_set_style_shadow_opa(card, LV_OPA_60, 0);
    makeLabel(card, {45, 42, 440, 52}, "网易云音乐", 38, 0xff7484, true);
    auto *frame = tv::panel(card, {105, 124, 320, 320}, 16, 0xffffff);
    view_.qr = lv_image_create(frame);
    lv_obj_remove_flag(view_.qr, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    tv::place(view_.qr, {10, 10, 300, 300});
    lv_image_set_inner_align(view_.qr, LV_IMAGE_ALIGN_CENTER);
    view_.qr_status = makeLabel(card, {20, 461, 490, 35}, {}, 22, tv::white, true);
    view_.qr_error = makeLabel(card, {20, 501, 490, 52}, {}, 17, tv::secondary, true);
    lv_label_set_long_mode(view_.qr_error, LV_LABEL_LONG_WRAP);
    view_.qr_button = makeButton(card, {136, 565, 258, 55}, {ViewCommand::RefreshQr}, "刷新二维码", nullptr, true);
    focusView(view_.qr_button.box);
}

void App::syncLoginView() {
    if (view_.qr_revision != qr_revision_) {
        assets_.bindQrImage(view_.qr, LvAssets::makeQrImage(qr_matrix_, qr_modules_, 300));
        tv::shown(lv_obj_get_parent(view_.qr), qr_modules_ > 0);
        view_.qr_revision = qr_revision_;
    }
    std::string status;
    if (qr_creating_) status = "正在获取二维码…";
    else {
        switch (qr_code_) {
        case 800: status = "二维码已过期"; break;
        case 801: status = "请使用网易云音乐 App 扫码"; break;
        case 802: status = "已扫码，请在手机上确认"; break;
        case 803: status = "登录成功"; break;
        case -1: status = "连接异常，正在重试"; break;
        default: status = "扫码登录"; break;
        }
    }
    setLabel(view_.qr_status, status);
    setLabel(view_.qr_error, qr_error_);
    const double remaining = refresh_allowed_at_ - clockSeconds();
    const bool ready = remaining <= 0 && !qr_creating_;
    setLabel(view_.qr_button.label, remaining > 0 ? "刷新二维码（" + std::to_string(static_cast<int>(std::ceil(remaining))) + " 秒）" : "刷新二维码");
    tv::enabled(view_.qr_button.box, ready);
    focusView(ready ? view_.qr_button.box : view_.back);
}

void App::buildSettingsView() {
    auto *root = view_.root;
    tv::gradient(root, 0x352b40, tv::bg);
    buildBack(root, "设置");
    constexpr std::array<const char *, layout::settings_tabs.size()> tabs{"播放", "按键说明", "关于与账号", "存储"};
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
        view_.settings_tabs[i] = makeButton(root, layout::settings_tabs[i], {ViewCommand::SettingsTab, i},
                                            tabs[i], nullptr, i == settings_focus_.tab).box;
    }
    const auto area = layout::settings_viewport;
    auto *body = tv::panel(root, area, 23, tv::surface);
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(body, 20, 0);
    lv_obj_set_style_pad_row(body, 10, 0);
    const int width = area.w - 40;
    auto row = [&](const char *label, const char *description, int action, ViewCommand command = ViewCommand::SettingsAction) {
        auto *item = tv::panel(body, {0, 0, width, 59}, 13, tv::card);
        makeLabel(item, {19, 15, 400, 34}, label, 21);
        auto *value = makeLabel(item, {424, 17, width - 449, 32}, description, 18, tv::secondary);
        lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
        tv::focusStyle(item);
        if (action >= 0)
            bindClick(item, {command, action, static_cast<int>(view_.settings_rows.size())});
        view_.settings_rows.push_back(item);
        view_.settings_values.push_back(value);
        return value;
    };
    if (settings_focus_.tab == 0) {
        for (int i = 0; i < static_cast<int>(playback_settings.size()); ++i) {
            row(playback_settings[i], "", i);
            if (i == 3) row("自动息屏", "", 0, ViewCommand::AutoScreenOff);
        }
        view_.settings_handoff = row("发送当前队列到后台播放", "", 7);
        view_.settings_sleep_timer = row("定时关闭", "", 0, ViewCommand::SleepTimerCycle);
    } else if (settings_focus_.tab == 1) {
        row("方向键 / 左摇杆", "移动焦点 · 纯歌词页进度条按上进入纯净模式", -1);
        row("查看当前歌手 / 更多", "右摇杆向上聚焦歌手名 · 再按方向键上至更多 · A 打开", -1);
        row("自建歌单", "选中曲目后按 X 移出歌单", -1);
        row("右摇杆向左 / 向下", "播放页进入纯净模式 / 息屏", -1);
        row("A / B", "确认或输入 / 返回或关闭抽屉", -1);
        row("X / Y", "播放暂停、换一批或发送队列 / 打开播放页或切换样式", -1);
        row("L / R", "上一首 / 下一首", -1);
        row("ZL / ZR", "降低 / 提高音量", -1);
        row("按下左 / 右摇杆", "为下次播放选择音质 / 喜欢", -1);
        row("+ / −", "刷新当前列表或打开队列 / 切换播放模式", -1);
        row("息屏点亮", "A / B / + / − 或双击屏幕", -1);
        row("息屏盲操", "L / R 切歌 · X 播放或暂停 · ZL / ZR 音量", -1);
    } else if (settings_focus_.tab == 3) {
        view_.settings_cache_size = row("管理已缓存歌曲", "", 12);
        row("清除歌曲缓存", "清除", 8);
        row("清除本地最近播放与断点", "清除", 9);
        row("清除图片缓存", "清除", 10);
    } else {
        row("网易云音乐 · Switch", "原生 Homebrew · TV 1.1.80 接口", -1);
        row("账号状态", "", 11);
        row("界面框架", "LVGL 9.2.2", -1);
    }
}

void App::syncSettingsView() {
    if (settings_focus_.tab == 0) {
        constexpr const char *lyrics[]{"翻译与罗马音", "仅翻译", "仅主歌词"};
        setLabel(view_.settings_values[0], qualityFullLabel(settings_.quality_index));
        setLabel(view_.settings_values[1], modeLabel());
        setLabel(view_.settings_values[2], styleLabel());
        setLabel(view_.settings_values[3], settings_.auto_immersive ? "开启 · 8 秒" : "关闭");
        const int minutes = playback::screen_off_minutes[settings_.auto_screen_off];
        setLabel(view_.settings_values[4], minutes ? std::to_string(minutes) + " 分钟" : "关闭");
        setLabel(view_.settings_values[5], lyrics[settings_.lyric_display]);
        setLabel(view_.settings_values[6], AudioDsp::eqName(settings_.eq_preset));
        setLabel(view_.settings_values[7], AudioDsp::reverbName(settings_.reverb_preset));
        setLabel(view_.settings_sleep_timer, sleepTimerLabel());
        setLabel(view_.settings_handoff, handoff_pending_ ? "发送中…" : "将缓存 MP3 和在线歌曲交接到后台");
    } else if (settings_focus_.tab == 3) {
        const auto cache = player_.cache().stats();
        setLabel(view_.settings_cache_size, audio_cache_clearing_ ? "正在清除…" :
            std::to_string(cache.songs) + " 首 · " + cacheSizeLabel(cache.bytes));
    } else if (settings_focus_.tab == 2) {
        setLabel(view_.settings_values[1], uid_ ? nickname_ + " · 退出登录" : "立即登录");
    }
    const int row = settings_focus_.row;
    const bool in_body = row >= 0 && row < static_cast<int>(view_.settings_rows.size());
    focusView(in_body ? view_.settings_rows[row] : view_.settings_tabs[settings_focus_.tab], in_body, LV_ANIM_ON);
}

void App::showVolumeHud() { volume_until_ = clockSeconds() + 1.8; }

void App::syncOverlays() {
    if (!toast_box_) {
        auto *layer = lv_display_get_layer_top(lv_port_.display());
        toast_box_ = tv::panel(layer, {420, 83, 440, 48}, 24, 0x413744, 242);
        toast_label_ = makeLabel(toast_box_, {18, 11, 404, 28}, {}, 18, tv::white, true);
        volume_box_ = tv::panel(layer, {921, 85, 303, 87}, 23, 0x413744, 242);
        volume_label_ = makeLabel(volume_box_, {19, 11, 265, 30}, {}, 18, tv::white, true);
        volume_bar_ = lv_bar_create(volume_box_);
        tv::sliderStyle(volume_bar_);
        tv::place(volume_bar_, {24, 54, 255, 9});
        lv_bar_set_range(volume_bar_, 0, 100);
    }
    const double now = clockSeconds();
    const bool toast_visible = !toast_text_.empty() && now < toast_until_;
    tv::shown(toast_box_, toast_visible);
    if (toast_visible) {
        const auto it = view_.labels.find(toast_label_);
        if (it == view_.labels.end() || it->second != toast_text_) {
            const int width = std::clamp(measureTextWidth(lv_font_.font(18), toast_text_) + 44, 180, 1010);
            tv::place(toast_box_, {(layout::width - width) / 2, 83, width, 48});
            lv_obj_set_width(toast_label_, width - 36);
            setLabel(toast_label_, toast_text_);
        }
    }
    const bool volume_visible = screen_ != Screen::Login && now < volume_until_;
    tv::shown(volume_box_, volume_visible);
    if (volume_visible) {
        const auto value = static_cast<int>(std::lround(player_.volume() * 100));
        setLabel(volume_label_, "音量 " + std::to_string(value) + "%");
        lv_bar_set_value(volume_bar_, value, LV_ANIM_OFF);
    }
}

} // namespace ntv
