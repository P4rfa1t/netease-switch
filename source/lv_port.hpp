#pragma once

#include <cstdint>
#include <memory>

#include <SDL2/SDL.h>
#include <lvgl.h>
#include <switch.h>

#include "playback_interaction.hpp"

namespace ntv {

// Main-thread LVGL display owner. The borrowed SDL renderer must outlive this port.
class LvPort {
public:
    static constexpr int Width = 1280;
    static constexpr int Height = 720;

    LvPort();
    ~LvPort();
    LvPort(const LvPort &) = delete;
    LvPort &operator=(const LvPort &) = delete;

    bool init(SDL_Renderer *renderer);
    void shutdown();
    uint32_t tickAndRender();
    bool renderOverlay();
    playback::Touch sampleTouch();
    void cancelPointer();
    void blockPointer(bool blocked);
    lv_display_t *display() const { return display_; }
    bool touchActive() const { return touch_active_; }
    lv_indev_t *pointer() const { return pointer_; }

private:
    struct Buffers;
    static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels);
    static void readPointer(lv_indev_t *indev, lv_indev_data_t *data);

    SDL_Renderer *renderer_ = nullptr;
    SDL_Texture *frame_ = nullptr;
    std::unique_ptr<Buffers> buffers_;
    lv_display_t *display_ = nullptr;
    lv_indev_t *pointer_ = nullptr;
    bool owns_lvgl_ = false;
    bool frame_failed_ = false;
    bool repaint_ = false;
    bool touch_active_ = false;
    bool wait_all_up_ = false;
    bool pointer_blocked_ = false;
    HidTouchScreenState touch_state_{};
    uint32_t touch_id_ = 0;
    lv_point_t touch_point_{};
};

} // namespace ntv
