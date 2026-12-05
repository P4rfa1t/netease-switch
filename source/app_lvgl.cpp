#include "app.hpp"
#include "dsp.hpp"

#include <algorithm>
#include <cmath>

#include "util.hpp"

namespace ntv {
namespace {

constexpr std::array<const char *, 7> playback_settings{
    "默认音质", "播放模式", "默认播放样式", "自动隐藏沉浸底栏",
    "歌词翻译和罗马音", "EQ 音效预设", "混响预设"
};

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

void App::bindClick(lv_obj_t *obj, ViewAction action) {
    if (view_.actions.insert_or_assign(obj, action).second) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(obj, &App::viewClicked, LV_EVENT_CLICKED, this);
        lv_obj_add_event_cb(obj, &App::viewDeleted, LV_EVENT_DELETE, this);
    }
}

void App::viewClicked(lv_event_t *event) {
    auto &app = *static_cast<App *>(lv_event_get_user_data(event));
    auto *target = lv_event_get_current_target_obj(event);
    if (lv_obj_has_state(target, LV_STATE_DISABLED)) return;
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

lv_obj_t *App::makeArtwork(lv_obj_t *parent, SDL_Rect box, const std::string &url, int size, int radius) {
    auto *clip = tv::panel(parent, box, radius, tv::card);
    lv_obj_set_style_clip_corner(clip, radius != 0, 0);
    auto *img = lv_image_create(clip);
    lv_obj_remove_flag(img, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    tv::place(img, {0, 0, box.w, box.h});
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_CENTER);
    lv_image_set_antialias(img, true);
    view_.art.emplace(img, LvArtwork{box.w, box.h, size, {}, {}, 0, 0});
    lv_obj_add_event_cb(img, &App::viewDeleted, LV_EVENT_DELETE, this);
    assets_.bindImage(img, {});
    setArtwork(img, url);
    return img;
}

lv_obj_t *App::makeCoverCard(lv_obj_t *parent, int w, int h, const std::string &cover,
                            const std::string &title, const std::string &badge, ViewAction action) {
    auto *box = tv::panel(parent, {0, 0, w, h}, 18);
    lv_obj_set_style_clip_corner(box, true, 0);
    tv::focusStyle(box);
    bindClick(box, action);
    makeArtwork(box, {0, 0, w, h}, cover, 360, 0);
    const int fade_height = std::min(h, 100);
    auto *mask = tv::panel(box, {0, h - fade_height, w, fade_height});
    tv::gradient(mask, 0x0c1016, 0x0c1016, LV_OPA_TRANSP, LV_OPA_COVER);
    makeLabel(box, {14, h - 42, w - 28, 33}, title, h >= 180 ? 22 : 19);
    if (!badge.empty()) {
        const int width = std::clamp(measureTextWidth(lv_font_.font(15), badge) + 24, 58, w - 24);
        auto *pill = tv::panel(box, {w - width - 10, 10, width, 28}, LV_RADIUS_CIRCLE, 0x1b1521, LV_OPA_80);
        makeLabel(pill, {3, 4, width - 6, 21}, badge, 15, tv::white, true);
    }
    return box;
}

void App::setArtwork(lv_obj_t *img, const std::string &url) {
    if (!img) return;
    auto item = view_.art.find(img);
    if (item == view_.art.end() || item->second.url == url) return;
    auto &art = item->second;
    art.url = url;
    art.key = sizedImageUrl(url, art.size);
    assets_.bindImage(img, art.key);
}

void App::syncArtwork() {
    const double now = clockSeconds();
    const bool scan = now >= artwork_scan_at_;
    if (scan) {
        artwork_scan_at_ = now + 0.12;
        lv_obj_update_layout(view_.root);
    }
    for (auto &[img, art] : view_.art) {
        if (!lv_obj_is_visible(img)) continue;
        const auto *source = static_cast<const lv_image_dsc_t *>(lv_image_get_src(img));
        const int w = source ? source->header.w : 0;
        const int h = source ? source->header.h : 0;
        if (w > 0 && h > 0 && (w != art.source_width || h != art.source_height)) {
            const unsigned scale = std::max((art.width * LV_SCALE_NONE + w - 1) / w,
                                            (art.height * LV_SCALE_NONE + h - 1) / h);
            lv_image_set_scale(img, scale);
        }
        art.source_width = w;
        art.source_height = h;
        if (scan && !art.key.empty()) requestCover(art.key, art.size == 640);
    }
}

void App::setAtmosphere(lv_obj_t *obj, const std::string &url, int size) {
    if (!obj) return;
    uint8_t r = 39, g = 46, b = 58;
    const auto key = sizedImageUrl(url, size);
    if (!assets_.imageAccent(key, r, g, b)) {
        if (size != 360) assets_.imageAccent(sizedImageUrl(url, 360), r, g, b);
        requestCover(key, size == 640);
    }
    const lv_color_t color{b, g, r};
    if (!lv_color_eq(lv_obj_get_style_bg_color(obj, LV_PART_MAIN), color)) {
        lv_obj_set_style_bg_color(obj, color, 0);
    }
}

void App::focusView(lv_obj_t *obj, bool scroll) {
    if (quality_picker_index_ >= 0 && obj != view_.quality_choices[quality_picker_index_]) return;
    if (view_.focus == obj) return;
    if (view_.focus) {
        lv_obj_remove_state(view_.focus, LV_STATE_FOCUSED);
        lv_obj_invalidate(view_.focus);
    }
    view_.focus = obj;
    if (!obj) return;
    lv_obj_add_state(obj, LV_STATE_FOCUSED);
    lv_obj_invalidate(obj);
    if (scroll) lv_obj_scroll_to_view_recursive(obj, LV_ANIM_ON);
}

void App::buildBack(lv_obj_t *parent, const char *title) {
    view_.back = makeButton(parent, layout::back, {ViewCommand::Back}, {}, "back").box;
    makeLabel(parent, {126, 23, 900, 42}, title, 26);
}

void App::shutdownLvglView() {
    if (!lv_is_initialized()) return;
    if (view_.root) lv_obj_delete(view_.root);
    if (toast_box_) lv_obj_delete(toast_box_);
    if (volume_box_) lv_obj_delete(volume_box_);
    view_ = {};
    view_key_.reset();
    toast_box_ = toast_label_ = volume_box_ = volume_label_ = volume_bar_ = nullptr;
}

void App::syncLvglView() {
    if (!lv_port_.display() || refreshing_view_) return;
    refreshing_view_ = true;
    const auto key = std::make_tuple(screen_, screen_ == Screen::Home ? page_ : Page::Recommend,
        screen_ == Screen::Home ? home_view_ : HomeView::Main,
        screen_ == Screen::Home && home_view_ == HomeView::Playlists ? mine_section_ :
            screen_ == Screen::Settings ? settings_tab_ : 0,
        screen_ == Screen::Player ? settings_.player_style : 0,
        screen_ == Screen::Home ? ui_revision_ : screen_ == Screen::Playlist ? track_revision_ : 0);
    if (view_key_ != key) {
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
        makeLabel(card, {24, 19, box.w - 48, 42}, "选择音质", 27);
        makeLabel(card, {24, 65, box.w - 48, 28}, "确认后将在下次切歌或起播时生效", 18, tv::secondary);
        for (int i = 0; i < static_cast<int>(view_.quality_choices.size()); ++i) {
            const auto w = box.w - 48;
            auto *choice = makeButton(card, {24, 111 + i * 54, w, 45}, {ViewCommand::QualityChoose, i}, {}).box;
            view_.quality_choices[i] = choice;
            makeLabel(choice, {16, 9, w - 187, 29}, qualityFullLabel(i), 19);
            view_.quality_choice_details[i] = makeLabel(choice, {w - 160, 10, 146, 28}, {}, 17, tv::secondary);
            lv_obj_set_style_text_align(view_.quality_choice_details[i], LV_TEXT_ALIGN_RIGHT, 0);
        }
    }
    for (int i = 0; i < static_cast<int>(view_.quality_choices.size()); ++i) {
        std::string detail = i == settings_.quality_index ? "已选" : "";
        if (!uid_ && i >= 3) detail += detail.empty() ? "需登录" : " · 需登录";
        setLabel(view_.quality_choice_details[i], detail);
    }
    tv::shown(view_.quality_scrim, true);
    focusView(view_.quality_choices[quality_picker_index_]);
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
    constexpr std::array<const char *, 3> tabs{"播放选项", "按键说明", "关于与账号"};
    for (int i = 0; i < 3; ++i) {
        view_.settings_tabs[i] = makeButton(root, layout::settings_tabs[i], {ViewCommand::SettingsTab, i},
                                            tabs[i], nullptr, i == settings_tab_).box;
    }
    const auto area = layout::settings_viewport;
    auto *body = tv::panel(root, area, 23, tv::surface);
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(body, 20, 0);
    lv_obj_set_style_pad_row(body, 10, 0);
    const int width = area.w - 40;
    auto row = [&](const char *label, const char *description, int action) {
        auto *item = tv::panel(body, {0, 0, width, 59}, 13, tv::card);
        makeLabel(item, {19, 15, 400, 34}, label, 21);
        auto *value = makeLabel(item, {424, 17, width - 449, 32}, description, 18, tv::secondary);
        lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
        if (action >= 0) {
            tv::focusStyle(item);
            bindClick(item, {ViewCommand::SettingsAction, action});
            view_.settings_rows.push_back(item);
            view_.settings_values.push_back(value);
        }
    };
    if (settings_tab_ == 0) {
        for (int i = 0; i < static_cast<int>(playback_settings.size()); ++i) row(playback_settings[i], "", i);
        row("清除歌曲缓存", "", 7);
        row("清除本地最近播放与断点", "清除", 8);
        row("清除图片缓存", "清除", 9);
    } else if (settings_tab_ == 1) {
        row("方向键 / 左摇杆", "移动焦点 · 纯歌词页进度条按上进入纯净模式", -1);
        row("A / B", "确认或输入 / 返回或关闭抽屉", -1);
        row("X / Y", "播放暂停或换一批 / 打开播放页或切换样式", -1);
        row("L / R", "上一首 / 下一首", -1);
        row("ZL / ZR", "降低 / 提高音量", -1);
        row("按下左 / 右摇杆", "为下次播放选择音质 / 喜欢", -1);
        row("+ / −", "刷新当前列表或打开队列 / 切换播放模式", -1);
    } else {
        row("网易云音乐 · Switch", "原生 Homebrew · TV 1.1.80 接口", -1);
        row("账号状态", "", 10);
        row("界面框架", "LVGL 9.2.2", -1);
    }
}

void App::syncSettingsView() {
    if (settings_tab_ == 0) {
        constexpr const char *lyrics[]{"翻译与罗马音", "仅翻译", "仅主歌词"};
        setLabel(view_.settings_values[0], qualityFullLabel(settings_.quality_index));
        setLabel(view_.settings_values[1], modeLabel());
        setLabel(view_.settings_values[2], styleLabel());
        setLabel(view_.settings_values[3], settings_.auto_immersive ? "开启 · 8 秒" : "关闭");
        setLabel(view_.settings_values[4], lyrics[settings_.lyric_display]);
        setLabel(view_.settings_values[5], AudioDsp::eqName(settings_.eq_preset));
        setLabel(view_.settings_values[6], AudioDsp::reverbName(settings_.reverb_preset));
        const auto cache = player_.cache().stats();
        const auto tenths = cache.bytes * 10 / (1024 * 1024);
        setLabel(view_.settings_values[7], audio_cache_clearing_ ? "正在清除…" :
            std::to_string(cache.songs) + " 首 · " + std::to_string(tenths / 10) + "." +
            std::to_string(tenths % 10) + " MiB");
    } else if (settings_tab_ == 2) {
        setLabel(view_.settings_values[0], uid_ ? nickname_ + " · 退出登录" : "立即登录");
    }
    focusView(settings_tabs_focused_ || view_.settings_rows.empty() ? view_.settings_tabs[settings_tab_] :
              view_.settings_rows[std::clamp(settings_row_, 0, static_cast<int>(view_.settings_rows.size()) - 1)], true);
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
