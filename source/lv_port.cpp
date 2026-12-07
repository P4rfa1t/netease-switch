#include "lv_port.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <new>

#include <switch.h>

#include <src/core/lv_refr_private.h>

#include "util.hpp"

namespace ntv {
namespace {
uint32_t ticks() {
    return static_cast<uint32_t>(static_cast<uint64_t>(clockSeconds() * 1000.0));
}
} // namespace

struct LvPort::Buffers {
    static constexpr size_t Size = Width * Height * 4;
    alignas(64) std::array<uint8_t, Size> pixels;
};

LvPort::LvPort() = default;
LvPort::~LvPort() { shutdown(); }

bool LvPort::init(SDL_Renderer *renderer) {
    if (display_) return renderer_ == renderer;
    if (!renderer) return false;
    try {
        buffers_ = std::make_unique<Buffers>();
    } catch (const std::bad_alloc &) {
        return false;
    }
    renderer_ = renderer;
    frame_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, Width, Height);
    if (!frame_ || SDL_SetTextureBlendMode(frame_, SDL_BLENDMODE_NONE) != 0) {
        logf("[lvgl] frame texture failed: %s", SDL_GetError());
        shutdown();
        return false;
    }
    owns_lvgl_ = !lv_is_initialized();
    if (owns_lvgl_) lv_init();
    lv_tick_set_cb(&ticks);
    display_ = lv_display_create(Width, Height);
    if (display_) {
        lv_display_set_user_data(display_, this);
        lv_display_set_color_format(display_, LV_COLOR_FORMAT_ARGB8888);
        lv_display_set_buffers(display_, buffers_->pixels.data(), nullptr,
                               Buffers::Size, LV_DISPLAY_RENDER_MODE_PARTIAL);
        lv_display_set_flush_cb(display_, &LvPort::flush);
        pointer_ = lv_indev_create();
    }
    if (!display_ || !pointer_) {
        shutdown();
        return false;
    }
    hidInitializeTouchScreen();
    lv_indev_set_type(pointer_, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer_, display_);
    lv_indev_set_user_data(pointer_, this);
    lv_indev_set_read_cb(pointer_, &LvPort::readPointer);
    return true;
}

void LvPort::shutdown() {
    if (lv_is_initialized()) {
        if (pointer_) lv_indev_delete(pointer_);
        if (display_) lv_display_delete(display_);
        if (owns_lvgl_) lv_deinit();
    }
    pointer_ = nullptr;
    display_ = nullptr;
    owns_lvgl_ = false;
    if (frame_) SDL_DestroyTexture(frame_);
    frame_ = nullptr;
    renderer_ = nullptr;
    buffers_.reset();
    touch_active_ = wait_all_up_ = frame_failed_ = repaint_ = false;
    pointer_blocked_ = false;
    touch_state_ = {};
    touch_id_ = 0;
    touch_point_ = {};
}

void LvPort::cancelPointer() {
    if (pointer_ && touch_active_) lv_indev_wait_release(pointer_);
    wait_all_up_ = touch_state_.count > 0;
    touch_active_ = false;
}

void LvPort::blockPointer(bool blocked) {
    if (blocked && !pointer_blocked_) cancelPointer();
    pointer_blocked_ = blocked;
}

playback::Touch LvPort::sampleTouch() {
    if (!hidGetTouchScreenStates(&touch_state_, 1)) touch_state_ = {};
    const int count = std::clamp(touch_state_.count, 0, static_cast<int>(std::size(touch_state_.touches)));
    if (!count) wait_all_up_ = false;
    const auto &first = touch_state_.touches[0];
    return {count, std::clamp<int>(first.x, 0, Width - 1),
            std::clamp<int>(first.y, 0, Height - 1), first.finger_id};
}

bool LvPort::renderOverlay() {
    if (!display_) return false;
    if (repaint_) {
        repaint_ = false;
        lv_obj_invalidate(lv_display_get_layer_top(display_));
    }
    // lv_refr_now also advances every LVGL animation. Only run the display refresh here.
    if (auto *timer = lv_display_get_refr_timer(display_)) lv_display_refr_timer(timer);
    else return false;
    return !repaint_;
}

uint32_t LvPort::tickAndRender() {
    if (!display_) return std::numeric_limits<uint32_t>::max();
    if (repaint_) {
        repaint_ = false;
        lv_obj_invalidate(lv_display_get_screen_active(display_));
    }
    return lv_timer_handler();
}

void LvPort::flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
    auto &port = *static_cast<LvPort *>(lv_display_get_user_data(display));
    const SDL_Rect rect{area->x1, area->y1, lv_area_get_width(area), lv_area_get_height(area)};
    if (SDL_UpdateTexture(port.frame_, &rect, pixels, rect.w * 4) != 0) {
        if (!port.frame_failed_) logf("[lvgl] frame upload failed: %s", SDL_GetError());
        port.frame_failed_ = true;
    }
    if (lv_display_flush_is_last(display)) {
        if (!port.frame_failed_) {
            if (SDL_RenderCopy(port.renderer_, port.frame_, nullptr, nullptr) == 0) {
                SDL_RenderPresent(port.renderer_);
            } else {
                logf("[lvgl] frame present failed: %s", SDL_GetError());
                port.frame_failed_ = true;
            }
        }
        port.repaint_ = port.frame_failed_;
        port.frame_failed_ = false;
    }
    lv_display_flush_ready(display);
}

void LvPort::readPointer(lv_indev_t *indev, lv_indev_data_t *data) {
    auto &port = *static_cast<LvPort *>(lv_indev_get_user_data(indev));
    const auto &state = port.touch_state_;
    const int count = std::clamp(state.count, 0, static_cast<int>(std::size(state.touches)));
    const HidTouchState *sample = nullptr;
    if (port.pointer_blocked_ || port.wait_all_up_) {
        if (!count) port.wait_all_up_ = false;
    } else if (port.touch_active_) {
        for (int i = 0; i < count; ++i) {
            if (state.touches[i].finger_id == port.touch_id_) {
                sample = &state.touches[i];
                break;
            }
        }
        if (!sample) port.wait_all_up_ = count > 0;
    } else if (count) {
        sample = &state.touches[0];
        port.touch_id_ = sample->finger_id;
    }
    port.touch_active_ = sample != nullptr;
    if (sample) {
        port.touch_point_.x = std::clamp<int>(sample->x, 0, Width - 1);
        port.touch_point_.y = std::clamp<int>(sample->y, 0, Height - 1);
    }
    data->point = port.touch_point_;
    data->state = sample ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

} // namespace ntv
