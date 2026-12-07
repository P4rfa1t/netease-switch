#include "ui.hpp"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <list>
#include <map>
#include <new>
#include <utility>
#include <unordered_map>
#include <unordered_set>

#include "util.hpp"

namespace ntv {
namespace {

using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;

Surface scaleSurface(SDL_Surface *source, int width, int height) {
    Surface dest(SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_RGBA32), SDL_FreeSurface);
    if (!dest) return dest;
    SDL_SetSurfaceBlendMode(source, SDL_BLENDMODE_NONE);
    if (SDL_BlitScaled(source, nullptr, dest.get(), nullptr) != 0) {
        Surface converted(SDL_ConvertSurfaceFormat(source, SDL_PIXELFORMAT_RGBA32, 0), SDL_FreeSurface);
        if (converted) SDL_SetSurfaceBlendMode(converted.get(), SDL_BLENDMODE_NONE);
        if (!converted || SDL_BlitScaled(converted.get(), nullptr, dest.get(), nullptr) != 0) dest.reset();
    }
    return dest;
}

SDL_Color sampleAccent(SDL_Surface *surface) {
    constexpr int side = 12;
    auto sample = scaleSurface(surface, side, side);
    if (!sample || SDL_LockSurface(sample.get()) != 0) return {25, 25, 30, 255};
    const auto *pixels = static_cast<const uint8_t *>(sample->pixels);
    unsigned red = 0, green = 0, blue = 0, weights = 0;
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const auto *p = pixels + y * sample->pitch + x * 4;
            red += p[0] * p[3];
            green += p[1] * p[3];
            blue += p[2] * p[3];
            weights += p[3];
        }
    }
    SDL_UnlockSurface(sample.get());
    if (!weights) return {25, 25, 30, 255};
    const auto dark = [weights](unsigned value) { return static_cast<uint8_t>(17 + value * 4 / (weights * 15)); };
    return {dark(red), dark(green), dark(blue), 255};
}

} // namespace

LvImage::LvImage(int width, int height) : pixels_(static_cast<size_t>(width) * height) {
    descriptor_.header.magic = LV_IMAGE_HEADER_MAGIC;
    descriptor_.header.cf = LV_COLOR_FORMAT_ARGB8888;
    descriptor_.header.w = width;
    descriptor_.header.h = height;
    descriptor_.header.stride = width * sizeof(uint32_t);
    descriptor_.data_size = static_cast<uint32_t>(pixels_.size() * sizeof(uint32_t));
    descriptor_.data = reinterpret_cast<const uint8_t *>(pixels_.data());
}

std::unique_ptr<LvImage> LvAssets::fromSurface(SDL_Surface *surface) {
    if (!surface || surface->w <= 0 || surface->h <= 0) return {};
    Surface resized(nullptr, SDL_FreeSurface);
    const int longest = std::max(surface->w, surface->h);
    if (longest > 2048) {
        const auto scaled = [longest](int n) {
            return std::max(1, static_cast<int>(static_cast<int64_t>(n) * 1024 / longest));
        };
        resized = scaleSurface(surface, scaled(surface->w), scaled(surface->h));
        if (!resized) return {};
        surface = resized.get();
    }
    Surface converted(nullptr, SDL_FreeSurface);
    if (surface->format->format != SDL_PIXELFORMAT_ARGB8888) {
        converted.reset(SDL_ConvertSurfaceFormat(surface, SDL_PIXELFORMAT_ARGB8888, 0));
        if (!converted) return {};
        surface = converted.get();
    }
    auto image = std::unique_ptr<LvImage>(new LvImage(surface->w, surface->h));
    if (SDL_LockSurface(surface) != 0) return {};
    const auto *pixels = static_cast<const uint8_t *>(surface->pixels);
    const size_t stride = image->descriptor_.header.stride;
    for (int y = 0; y < surface->h; ++y) {
        memcpy(image->pixels_.data() + static_cast<size_t>(y) * surface->w,
               pixels + static_cast<size_t>(y) * surface->pitch, stride);
    }
    SDL_UnlockSurface(surface);
    return image;
}

struct LvAssets::Impl {
    using Image = std::shared_ptr<LvImage>;
    struct CachedImage {
        Image image;
        SDL_Color accent;
        std::list<std::string>::iterator recent;
    };
    struct Binding {
        std::string url;
        Image source;
        lv_event_dsc_t *deletion = nullptr;
    };

    bool owns_image_library = false;
    std::map<std::string, Image> icons;
    Image placeholder;
    std::unordered_map<std::string, CachedImage> images;
    std::unordered_map<std::string, std::unordered_set<lv_obj_t *>> image_widgets;
    std::list<std::string> recent;
    size_t image_bytes = 0;
    std::map<lv_obj_t *, Binding> bindings;

    ~Impl() {
        if (lv_is_initialized()) {
            while (!bindings.empty()) {
                auto item = bindings.begin();
                auto *obj = item->first;
                auto binding = std::move(item->second);
                bindings.erase(item);
                lv_obj_remove_event_dsc(obj, binding.deletion);
                setSource(obj, nullptr);
                if (binding.source) dropCache(*binding.source);
            }
            for (const auto &item : images) dropCache(*item.second.image);
            for (const auto &item : icons) dropCache(*item.second);
        }
        if (owns_image_library) IMG_Quit();
    }

    static void dropCache(const LvImage &image) {
        if (lv_image_cache_is_enabled()) lv_image_cache_drop(image.descriptor());
        else if (lv_image_header_cache_is_enabled()) lv_image_header_cache_drop(image.descriptor());
    }

    static void setSource(lv_obj_t *obj, const lv_image_dsc_t *src) {
        if (lv_image_get_src(obj) == src) return;
        lv_image_set_src(obj, src);
        // A failed decoder allocation can leave LVGL's earlier source installed.
        if (src && lv_image_get_src(obj) != src) lv_image_set_src(obj, nullptr);
    }

    Image lookup(const std::string &url) {
        auto item = images.find(url);
        if (item == images.end()) return {};
        recent.splice(recent.begin(), recent, item->second.recent);
        return item->second.image;
    }

    static void widgetDeleted(lv_event_t *event) {
        auto &self = *static_cast<Impl *>(lv_event_get_user_data(event));
        auto item = self.bindings.find(lv_event_get_current_target_obj(event));
        if (item == self.bindings.end()) return;
        if (item->second.source) dropCache(*item->second.source);
        self.unindex(item->second.url, item->first);
        self.bindings.erase(item);
    }

    void assign(lv_obj_t *obj, Binding &binding, const Image &src) {
        auto previous = std::exchange(binding.source, src);
        // Retain both images until LVGL has switched its source.
        const auto current = binding.source;
        setSource(obj, current ? current->descriptor() : nullptr);
        if (previous && previous != current) dropCache(*previous);
    }

    void unindex(const std::string &key, lv_obj_t *obj) {
        if (key.empty()) return;
        auto group = image_widgets.find(key);
        if (group == image_widgets.end()) return;
        group->second.erase(obj);
        if (group->second.empty()) image_widgets.erase(group);
    }

    bool bind(lv_obj_t *obj, std::string url, const Image &src) {
        if (!obj || !lv_obj_is_valid(obj) || !lv_obj_has_class(obj, &lv_image_class)) return false;
        auto [item, inserted] = bindings.try_emplace(obj);
        if (inserted) {
            item->second.deletion = lv_obj_add_event_cb(obj, &Impl::widgetDeleted, LV_EVENT_DELETE, this);
            if (!item->second.deletion) {
                bindings.erase(item);
                return false;
            }
        }
        if (item->second.url != url) {
            if (!url.empty()) image_widgets[url].insert(obj);
            unindex(item->second.url, obj);
            item->second.url = std::move(url);
        }
        assign(obj, item->second, src);
        return true;
    }

    void refresh(const std::string &url, const Image &src) {
        const auto group = image_widgets.find(url);
        if (group == image_widgets.end()) return;
        for (auto *obj : group->second) assign(obj, bindings.at(obj), src);
    }

    void evictOldest() {
        auto old = images.find(recent.back());
        refresh(old->first, placeholder);
        dropCache(*old->second.image);
        image_bytes -= old->second.image->descriptor()->data_size;
        images.erase(old);
        recent.pop_back();
    }
};

LvAssets::LvAssets() = default;
LvAssets::~LvAssets() = default;

bool LvAssets::init(const char *icon_directory) {
    if (impl_) return true;
    if (!icon_directory || !lv_is_initialized()) return false;
    try {
        auto impl = std::make_unique<Impl>();
        constexpr int required = IMG_INIT_PNG | IMG_INIT_JPG;
        impl->owns_image_library = IMG_Init(0) == 0;
        const int loaded = IMG_Init(required | IMG_INIT_WEBP);
        if ((loaded & required) != required) {
            logf("[lvassets] SDL_image initialization failed: %s", IMG_GetError());
            return false;
        }
        if (!(loaded & IMG_INIT_WEBP)) logf("[lvassets] WebP decoder unavailable");
        constexpr std::array<const char *, 29> names{
            "search", "logout", "back", "play", "pause", "prev", "next", "like", "like_filled",
            "mode_seq", "mode_one", "mode_shuffle", "lyrics", "playing", "recent", "playlist",
            "toplist", "artist", "album", "cover_placeholder", "disc", "tonearm",
            "settings", "queue", "style", "effect", "podcast", "heart_mode", "refresh",
        };
        for (const char *name : names) {
            const std::string path = std::string(icon_directory) + "/" + name + ".png";
            Surface surface(IMG_Load(path.c_str()), SDL_FreeSurface);
            if (surface && std::strcmp(name, "cover_placeholder") == 0) {
                const auto small = scaleSurface(surface.get(), 24, 24);
                impl->placeholder = fromSurface(small.get());
            }
            auto image = fromSurface(surface.get());
            if (!image) {
                logf("[lvassets] cannot load %s: %s", path.c_str(), IMG_GetError());
                return false;
            }
            impl->icons.emplace(name, std::move(image));
        }
        if (!impl->placeholder) return false;
        impl_ = std::move(impl);
        return true;
    } catch (const std::bad_alloc &) {
        logf("[lvassets] insufficient memory to load icons");
        return false;
    }
}

void LvAssets::shutdown() {
    impl_.reset();
}

void LvAssets::clearImages() {
    if (!impl_) return;
    if (!lv_is_initialized()) {
        impl_->images.clear();
        impl_->recent.clear();
        impl_->image_bytes = 0;
        return;
    }
    while (!impl_->recent.empty()) impl_->evictOldest();
}

bool LvAssets::bindImage(lv_obj_t *img, const std::string &sized_url) {
    if (!impl_ || !lv_is_initialized()) return false;
    auto source = impl_->lookup(sized_url);
    return impl_->bind(img, sized_url, source ? source : impl_->placeholder);
}

bool LvAssets::hasBoundImage(lv_obj_t *img) const {
    if (!impl_) return false;
    const auto it = impl_->bindings.find(img);
    return it != impl_->bindings.end() && it->second.source && it->second.source != impl_->placeholder &&
           lv_image_get_src(img) == it->second.source->descriptor();
}

bool LvAssets::bindIcon(lv_obj_t *img, const std::string &name) {
    if (!impl_ || !lv_is_initialized()) return false;
    const auto found = impl_->icons.find(name);
    return found != impl_->icons.end() && impl_->bind(img, {}, found->second);
}

bool LvAssets::bindQrImage(lv_obj_t *img, std::unique_ptr<LvImage> image) {
    if (!impl_ || !lv_is_initialized()) return false;
    return impl_->bind(img, {}, std::move(image));
}

bool LvAssets::hasImage(const std::string &sized_url) {
    return impl_ && impl_->lookup(sized_url) != nullptr;
}

bool LvAssets::imageAccent(const std::string &sized_url, uint8_t &r, uint8_t &g, uint8_t &b) const {
    if (!impl_) return false;
    const auto it = impl_->images.find(sized_url);
    if (it == impl_->images.end()) return false;
    const auto &accent = it->second.accent;
    r = accent.r;
    g = accent.g;
    b = accent.b;
    return true;
}

DecodedCover LvAssets::decodeCover(const std::vector<unsigned char> &bytes, CoverStyle style) {
    if (bytes.empty() || bytes.size() > static_cast<size_t>(std::numeric_limits<int>::max()) ||
        style.width <= 0 || style.height <= 0 || style.width > max_cover_side || style.height > max_cover_side) return {};
    auto *rw = SDL_RWFromConstMem(bytes.data(), static_cast<int>(bytes.size()));
    if (!rw) return {};
    Surface source(IMG_Load_RW(rw, 1), SDL_FreeSurface);
    if (!source || source->w <= 0 || source->h <= 0) return {};
    if (source->format->format != SDL_PIXELFORMAT_ARGB8888) {
        source.reset(SDL_ConvertSurfaceFormat(source.get(), SDL_PIXELFORMAT_ARGB8888, 0));
        if (!source) return {};
    }
    auto image = std::shared_ptr<LvImage>(new LvImage(style.width, style.height));
    Surface dest(SDL_CreateRGBSurfaceWithFormatFrom(image->pixels_.data(), style.width, style.height, 32,
                 image->descriptor_.header.stride, SDL_PIXELFORMAT_ARGB8888), SDL_FreeSurface);
    if (!dest) return {};
    SDL_SetSurfaceBlendMode(source.get(), SDL_BLENDMODE_NONE);
    auto crop = coverCrop(source->w, source->h, style);
    if (SDL_BlitScaled(source.get(), &crop, dest.get(), nullptr) != 0) return {};
    const auto accent = sampleAccent(dest.get());
    bakeCover(image->pixels_.data(), style);
    return {std::move(image), accent};
}

bool LvAssets::onImageReady(const std::string &sized_url, const DecodedCover &cover) {
    constexpr size_t image_limit = 128;
    constexpr size_t byte_limit = 48 * 1024 * 1024;
    if (!impl_ || !lv_is_initialized() || sized_url.empty() || !cover.image) return false;
    try {
        const auto &owned = cover.image;
        const auto accent = cover.accent;
        auto &store = *impl_;
        auto item = store.images.find(sized_url);
        Impl::Image retired;
        if (item != store.images.end()) {
            retired = std::exchange(item->second.image, owned);
            store.image_bytes -= retired->descriptor()->data_size;
            item->second.accent = accent;
            store.recent.splice(store.recent.begin(), store.recent, item->second.recent);
        } else {
            auto recent = store.recent.insert(store.recent.begin(), sized_url);
            try {
                store.images.emplace(sized_url, Impl::CachedImage{owned, accent, recent});
            } catch (...) {
                store.recent.erase(recent);
                throw;
            }
        }
        store.image_bytes += owned->descriptor()->data_size;
        store.refresh(sized_url, owned);
        if (retired) Impl::dropCache(*retired);
        while (store.images.size() > image_limit || store.image_bytes > byte_limit) store.evictOldest();
        return true;
    } catch (const std::bad_alloc &) {
        logf("[lvassets] insufficient memory for image");
        return false;
    }
}

std::unique_ptr<LvImage> LvAssets::makeQrImage(const std::vector<unsigned char> &matrix, int modules, int target_px) {
    constexpr int quiet = 4;
    constexpr int max_qr_modules = 177;
    if (modules < 1 || modules > max_qr_modules || target_px < modules + 2 * quiet || target_px > 2048 ||
        matrix.size() != static_cast<size_t>(modules) * modules) return {};
    try {
        auto image = std::unique_ptr<LvImage>(new LvImage(target_px, target_px));
        std::fill(image->pixels_.begin(), image->pixels_.end(), 0xffffffffU);
        const int scale = target_px / (modules + 2 * quiet);
        const int offset = (target_px - modules * scale) / 2;
        for (int y = 0; y < modules; ++y) {
            for (int x = 0; x < modules; ++x) {
                if (!matrix[y * modules + x]) continue;
                for (int row = 0; row < scale; ++row) {
                    auto *out = image->pixels_.data() + (offset + y * scale + row) * target_px + offset + x * scale;
                    std::fill_n(out, scale, 0xff000000U);
                }
            }
        }
        return image;
    } catch (const std::bad_alloc &) {
        return {};
    }
}

} // namespace ntv
