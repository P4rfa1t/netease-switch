#include "app.hpp"

#include <algorithm>
#include <cmath>

#include "util.hpp"

namespace ntv {

void App::restoreBacklight() {
    if (lbl_initialized_ && backlight_off_) {
        const Result rc = lblSwitchBacklightOn(0);
        if (R_SUCCEEDED(rc)) {
            backlight_off_ = false;
            backlight_retry_at_ = 0;
        } else {
            backlight_retry_at_ = clockSeconds() + 0.25;
            logf("[screen] lbl backlight restore failed: 0x%x", rc);
        }
    }
    if (screen_focus_notify_) {
        screen_focus_notify_ = R_FAILED(appletSetFocusHandlingMode(AppletFocusHandlingMode_SuspendHomeSleep));
    }
}

void App::shutdownScreenOff() {
    restoreBacklight();
    if (screen_hook_registered_) {
        appletUnhook(&screen_hook_);
        screen_hook_registered_ = false;
    }
    if (lbl_initialized_) {
        lblExit();
        lbl_initialized_ = false;
    }
    screen_off_ = false;
    media_retry_at_ = 0;
    syncMediaPlayback(false);
}

void App::screenAppletHook(AppletHookType type, void *arg) {
    if (type != AppletHookType_OnFocusState && type != AppletHookType_OnOperationMode &&
        type != AppletHookType_OnExitRequest && type != AppletHookType_OnResume) return;
    auto &app = *static_cast<App *>(arg);
    const double now = clockSeconds();
    // libnx dispatches these hooks from appletMainLoop on the calling thread.
    if (app.screen_off_) app.wakeScreen(now);
    else {
        app.restoreBacklight();
        app.idle_screen_ = {};
    }
}

void App::syncMediaPlayback(bool active) {
    if (active == media_playback_) return;
    const double now = clockSeconds();
    if (active == media_retry_target_ && now < media_retry_at_) return;
    if (R_SUCCEEDED(appletSetMediaPlaybackState(active))) {
        media_playback_ = active;
        media_retry_at_ = 0;
    } else {
        media_retry_target_ = active;
        media_retry_at_ = now + 1;
    }
}

void App::enterScreenOff(double now) {
    if (screen_off_ || screen_ != Screen::Player || playerModalOpen() || queue_drawer_open_ ||
        appletGetFocusState() != AppletFocusState_InFocus) return;
    if (artist_request_ || detail_request_) cancelBrowseTasks();
    cancelDiscGesture(now);
    clearDiscMotion();
    cancelTouch();
    view_.slider_drag = false;
    lv_port_.blockPointer(true);
    wake_taps_.reset(raw_touch_.count > 0);
    std::fill(std::begin(repeat_next_), std::end(repeat_next_), 0);
    screen_off_ = true;
    screen_black_presented_ = false;
    screen_off_at_ = -1;
    idle_screen_ = {};
    volume_until_ = 0;
    syncMediaPlayback(true);
}

void App::wakeScreen(double now) {
    restoreBacklight();
    screen_off_ = false;
    player_last_input_ = now;
    player_frame_at_ = 0;
    wake_taps_.reset();
    lockInput(now, 0.18);
    const auto state = player_.state();
    syncMediaPlayback(state == Player::State::Playing);
}

void App::syncScreenOff(double now) {
    if (!screen_off_) {
        if (backlight_off_ && now >= backlight_retry_at_) restoreBacklight();
        if (screen_off_layer_) {
            lv_obj_delete(screen_off_layer_);
            screen_off_layer_ = nullptr;
            screen_off_labels_ = {};
        }
        return;
    }
    if (screen_black_presented_) return;
    if (!screen_off_layer_) {
        auto *top = lv_display_get_layer_top(lv_port_.display());
        screen_off_layer_ = tv::panel(top, {0, 0, layout::width, layout::height}, 0, 0x000000);
        lv_obj_add_flag(screen_off_layer_, LV_OBJ_FLAG_CLICKABLE);
        screen_off_labels_[0] = makeLabel(screen_off_layer_, {150, 311, 980, 45},
            "黑屏听歌中 · 按 A / B / + / - 或双击屏幕点亮", 28, 0xaaa6ab, true);
        screen_off_labels_[1] = makeLabel(screen_off_layer_, {150, 367, 980, 35},
            "盲操：L/R 切歌 · X 播放/暂停 · ZL/ZR 音量", 20, 0x77747a, true);
        screen_off_hint_opa_ = -1;
    }
    const double elapsed = screen_off_at_ < 0 ? 0 : now - screen_off_at_;
    const int opacity = static_cast<int>(std::lround(255 * (1 - playback::ease((elapsed - 0.92) / 0.28))));
    if (opacity != screen_off_hint_opa_) {
        screen_off_hint_opa_ = opacity;
        for (auto *label : screen_off_labels_) {
            tv::shown(label, opacity > 0);
            lv_obj_set_style_text_opa(label, static_cast<lv_opa_t>(opacity), 0);
        }
    }
    // Refresh only the overlay, without running LVGL's input or animation timers.
    const bool presented = lv_port_.renderOverlay();
    if (presented && screen_off_at_ < 0) screen_off_at_ = clockSeconds();
    if (elapsed >= 1.2 && presented) {
        screen_black_presented_ = true;
        if (lbl_initialized_ && appletGetOperationMode() == AppletOperationMode_Handheld &&
            appletGetFocusState() == AppletFocusState_InFocus) {
            if (appletGetAppletType() == AppletType_Application) {
                // Deliver the HOME focus hook even when the applet will be suspended.
                const Result rc = appletSetFocusHandlingMode(AppletFocusHandlingMode_SuspendHomeSleepNotify);
                if (R_FAILED(rc)) {
                    logf("[screen] cannot enable focus notification: 0x%x", rc);
                    return;
                }
                screen_focus_notify_ = true;
            }
            const Result rc = lblSwitchBacklightOff(150);
            if (R_SUCCEEDED(rc)) {
                backlight_off_ = true;
            } else {
                logf("[screen] lbl backlight off failed: 0x%x", rc);
                restoreBacklight();
            }
        }
    }
}

} // namespace ntv
