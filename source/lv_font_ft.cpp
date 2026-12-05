#include "lv_font_ft.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <list>
#include <map>
#include <new>

#include <ft2build.h>
#include FT_FREETYPE_H
#include <switch.h>

#include "util.hpp"

namespace ntv {
namespace {

constexpr size_t kGlyphLimit = 1024;
constexpr unsigned kMaxFontPixels = 128;
using Bitmap = std::unique_ptr<lv_draw_buf_t, decltype(&lv_draw_buf_destroy)>;

struct Glyph {
    lv_font_glyph_dsc_t metrics{};
    Bitmap bitmap{nullptr, lv_draw_buf_destroy};
    std::list<FT_UInt>::iterator recent;
};

class FontFace {
public:
    ~FontFace() {
        glyphs_.clear();
        if (face_) FT_Done_Face(face_);
    }

    bool open(FT_Library library, const PlFontData &data, unsigned pixels, const lv_font_t *fallback) {
        if (!data.address || !data.size ||
            FT_New_Memory_Face(library, static_cast<const FT_Byte *>(data.address), data.size, 0, &face_) ||
            FT_Select_Charmap(face_, FT_ENCODING_UNICODE) || FT_Set_Pixel_Sizes(face_, 0, pixels)) return false;
        const auto &metrics = face_->size->metrics;
        const auto ascent = static_cast<int32_t>((metrics.ascender + 63) / 64);
        const auto descent = static_cast<int32_t>((63 - metrics.descender) / 64);
        font_.line_height = std::max<int32_t>((metrics.height + 63) / 64, ascent + descent);
        font_.base_line = descent;
        font_.subpx = LV_FONT_SUBPX_NONE;
        font_.kerning = FT_HAS_KERNING(face_) ? LV_FONT_KERNING_NORMAL : LV_FONT_KERNING_NONE;
        font_.underline_position = static_cast<int8_t>(std::clamp<FT_Pos>(
            FT_MulFix(face_->underline_position, metrics.y_scale) / 64, -128, 127));
        font_.underline_thickness = static_cast<int8_t>(std::clamp<FT_Pos>(
            FT_MulFix(face_->underline_thickness, metrics.y_scale) / 64, 1, 127));
        font_.fallback = fallback;
        font_.dsc = this;
        font_.get_glyph_dsc = &FontFace::describe;
        font_.get_glyph_bitmap = &FontFace::bitmap;
        return true;
    }

    const lv_font_t *font() const { return &font_; }

private:
    Glyph *load(FT_UInt index) {
        auto it = glyphs_.find(index);
        if (it != glyphs_.end()) {
            recent_.splice(recent_.begin(), recent_, it->second.recent);
            return &it->second;
        }
        if (FT_Load_Glyph(face_, index, FT_LOAD_RENDER | FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_NORMAL)) return nullptr;
        const auto *slot = face_->glyph;
        const FT_Bitmap &src = slot->bitmap;
        if (src.width > UINT16_MAX || src.rows > UINT16_MAX) return nullptr;

        Glyph glyph;
        glyph.metrics.gid.index = index;
        glyph.metrics.adv_w = static_cast<uint16_t>(std::clamp<FT_Pos>((slot->advance.x + 32) / 64, 0, UINT16_MAX));
        glyph.metrics.box_w = static_cast<uint16_t>(src.width);
        glyph.metrics.box_h = static_cast<uint16_t>(src.rows);
        glyph.metrics.ofs_x = static_cast<int16_t>(slot->bitmap_left);
        glyph.metrics.ofs_y = static_cast<int16_t>(slot->bitmap_top - static_cast<int>(src.rows));
        glyph.metrics.format = LV_FONT_GLYPH_FORMAT_A8;
        if (src.width && src.rows) {
            if (!src.buffer || (src.pixel_mode != FT_PIXEL_MODE_GRAY && src.pixel_mode != FT_PIXEL_MODE_MONO)) {
                return nullptr;
            }
            glyph.bitmap.reset(lv_draw_buf_create_ex(lv_draw_buf_get_font_handlers(), src.width, src.rows,
                                                     LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO));
            if (!glyph.bitmap) return nullptr;
            for (unsigned y = 0; y < src.rows; ++y) {
                const auto *in = src.buffer + static_cast<ptrdiff_t>(y) * src.pitch;
                auto *out = glyph.bitmap->data + y * glyph.bitmap->header.stride;
                if (src.pixel_mode == FT_PIXEL_MODE_GRAY && src.num_grays == 256) {
                    memcpy(out, in, src.width);
                } else {
                    for (unsigned x = 0; x < src.width; ++x) {
                        out[x] = src.pixel_mode == FT_PIXEL_MODE_MONO
                            ? (in[x / 8] & (0x80U >> (x % 8)) ? 255 : 0)
                            : static_cast<uint8_t>(in[x] * 255U / std::max(1, src.num_grays - 1));
                    }
                }
            }
        }
        recent_.push_front(index);
        glyph.recent = recent_.begin();
        try {
            it = glyphs_.emplace(index, std::move(glyph)).first;
        } catch (...) {
            recent_.pop_front();
            throw;
        }
        if (glyphs_.size() > kGlyphLimit) {
            glyphs_.erase(recent_.back());
            recent_.pop_back();
        }
        return &it->second;
    }

    static FontFace &from(const lv_font_t *font) {
        return *const_cast<FontFace *>(static_cast<const FontFace *>(font->dsc));
    }

    static bool describe(const lv_font_t *font, lv_font_glyph_dsc_t *out, uint32_t cp, uint32_t next) noexcept {
        try {
            auto &self = from(font);
            const FT_UInt index = FT_Get_Char_Index(self.face_, cp);
            if (!index) return false;
            const auto *glyph = self.load(index);
            if (!glyph) return false;
            *out = glyph->metrics;
            if (font->kerning == LV_FONT_KERNING_NORMAL && next) {
                FT_Vector delta{};
                const auto next_index = FT_Get_Char_Index(self.face_, next);
                if (next_index && !FT_Get_Kerning(self.face_, index, next_index, FT_KERNING_DEFAULT, &delta)) {
                    out->adv_w = static_cast<uint16_t>(std::clamp<FT_Pos>(out->adv_w + delta.x / 64, 0, UINT16_MAX));
                }
            }
            return true;
        } catch (const std::bad_alloc &) {
            return false;
        }
    }

    static const void *bitmap(lv_font_glyph_dsc_t *glyph, lv_draw_buf_t *scratch) noexcept {
        if (!glyph->resolved_font || !glyph->box_w || !glyph->box_h) return nullptr;
        try {
            const auto *cached = from(glyph->resolved_font).load(glyph->gid.index);
            if (!cached || !cached->bitmap) return nullptr;
            const auto &draw = *cached->bitmap;
            if (scratch && scratch->header.cf == LV_COLOR_FORMAT_A8 &&
                scratch->header.w == draw.header.w && scratch->header.h == draw.header.h) {
                for (unsigned y = 0; y < draw.header.h; ++y) {
                    memcpy(scratch->data + y * scratch->header.stride,
                           draw.data + y * draw.header.stride, draw.header.w);
                }
                return scratch;
            }
            // With no scratch buffer, LVGL's synchronous software renderer can borrow the cached draw buffer.
            return &draw;
        } catch (const std::bad_alloc &) {
            return nullptr;
        }
    }

    FT_Face face_ = nullptr;
    lv_font_t font_{};
    std::list<FT_UInt> recent_;
    std::map<FT_UInt, Glyph> glyphs_;
};

struct FontSize {
    std::unique_ptr<FontFace> standard;
    std::unique_ptr<FontFace> chinese;
};

} // namespace

struct LvFontFt::Impl {
    FT_Library library = nullptr;
    bool pl_initialized = false;
    PlFontData chinese{};
    PlFontData standard{};
    std::map<unsigned, FontSize> sizes;

    ~Impl() {
        sizes.clear();
        if (library) FT_Done_FreeType(library);
        if (pl_initialized) plExit();
    }
};

LvFontFt::LvFontFt() = default;
LvFontFt::~LvFontFt() = default;

bool LvFontFt::init() {
    if (impl_) return true;
    if (!lv_is_initialized()) return false;
    try {
        auto impl = std::make_unique<Impl>();
        if (R_FAILED(plInitialize(PlServiceType_User))) return false;
        impl->pl_initialized = true;
        if (FT_Init_FreeType(&impl->library)) return false;
        const auto chinese = plGetSharedFontByType(&impl->chinese, PlSharedFontType_ChineseSimplified);
        const auto standard = plGetSharedFontByType(&impl->standard, PlSharedFontType_Standard);
        if (R_FAILED(chinese)) impl->chinese = {};
        if (R_FAILED(standard)) impl->standard = {};
        if (!impl->chinese.address && !impl->standard.address) return false;
        impl_ = std::move(impl);
        if (font(14) != LV_FONT_DEFAULT) return true;
        shutdown();
    } catch (const std::bad_alloc &) {
        shutdown();
    }
    return false;
}

void LvFontFt::shutdown() {
    impl_.reset();
}

const lv_font_t *LvFontFt::font(unsigned pixels) {
    if (!impl_ || pixels == 0 || pixels > kMaxFontPixels) return LV_FONT_DEFAULT;
    try {
        auto it = impl_->sizes.find(pixels);
        if (it == impl_->sizes.end()) {
            FontSize size;
            size.standard = std::make_unique<FontFace>();
            if (!size.standard->open(impl_->library, impl_->standard, pixels, LV_FONT_DEFAULT)) size.standard.reset();
            size.chinese = std::make_unique<FontFace>();
            const auto *fallback = size.standard ? size.standard->font() : LV_FONT_DEFAULT;
            if (!size.chinese->open(impl_->library, impl_->chinese, pixels, fallback)) size.chinese.reset();
            it = impl_->sizes.emplace(pixels, std::move(size)).first;
        }
        const FontSize &size = it->second;
        if (size.chinese) return size.chinese->font();
        if (size.standard) return size.standard->font();
    } catch (const std::bad_alloc &) {
        logf("[lvfont] insufficient memory for %u px font", pixels);
    }
    return LV_FONT_DEFAULT;
}

int measureTextWidth(const lv_font_t *font, const std::string &utf8) {
    if (utf8.empty()) return 0;
    const auto bytes = std::min<size_t>(utf8.size(), std::numeric_limits<uint32_t>::max());
    return lv_text_get_width(utf8.c_str(), static_cast<uint32_t>(bytes), font ? font : LV_FONT_DEFAULT, 0);
}

} // namespace ntv
