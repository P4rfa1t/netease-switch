#pragma once

#include <memory>
#include <string>

#include <lvgl.h>

namespace ntv {

// Main-thread font owner. Delete the widgets and styles that use it before shutdown.
class LvFontFt {
public:
    LvFontFt();
    ~LvFontFt();
    LvFontFt(const LvFontFt &) = delete;
    LvFontFt &operator=(const LvFontFt &) = delete;

    bool init();
    void shutdown();
    const lv_font_t *font(unsigned pixels);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

int measureTextWidth(const lv_font_t *font, const std::string &utf8);

} // namespace ntv
