#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <SDL2/SDL.h>
#include <lvgl.h>

#include "cover_pixels.hpp"

namespace ntv {

// Owns an LVGL descriptor and its pixels at a stable address.
class LvImage {
public:
    LvImage(const LvImage &) = delete;
    LvImage &operator=(const LvImage &) = delete;
    const lv_image_dsc_t *descriptor() const { return &descriptor_; }

private:
    friend class LvAssets;
    LvImage(int width, int height);
    std::vector<uint32_t> pixels_;
    lv_image_dsc_t descriptor_{};
};

struct CoverRequest {
    std::string url;
    std::string key;
    CoverStyle style;
};

struct DecodedCover {
    std::shared_ptr<LvImage> image;
    SDL_Color accent{};
};

// Main-thread asset store. Use the bind methods so widgets cannot outlive their image sources.
class LvAssets {
public:
    LvAssets();
    ~LvAssets();
    LvAssets(const LvAssets &) = delete;
    LvAssets &operator=(const LvAssets &) = delete;

    bool init(const char *icon_directory = "romfs:/icons");
    void shutdown();
    void clearImages();
    bool bindImage(lv_obj_t *img, const std::string &sized_url);
    bool hasBoundImage(lv_obj_t *img) const;
    bool bindIcon(lv_obj_t *img, const std::string &name);
    bool bindQrImage(lv_obj_t *img, std::unique_ptr<LvImage> image);
    bool hasImage(const std::string &sized_url);
    bool imageAccent(const std::string &sized_url, uint8_t &r, uint8_t &g, uint8_t &b) const;
    bool onImageReady(const std::string &key, const DecodedCover &cover);
    // Single cover worker, after init() and before shutdown(). Uses only SDL surfaces and CPU pixels.
    static DecodedCover decodeCover(const std::vector<unsigned char> &bytes, CoverStyle style);
    static std::unique_ptr<LvImage> makeQrImage(const std::vector<unsigned char> &matrix, int modules, int target_px);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    static std::unique_ptr<LvImage> fromSurface(SDL_Surface *surface);
};

} // namespace ntv
