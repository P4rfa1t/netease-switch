#pragma once

#include "api.hpp"
#include "api_json.hpp"
#include "tv_features.hpp"

namespace ntv::tv {

inline nlohmann::json artistAlbumRequest(const std::string &id, int limit, const ArtistAlbumPage &page) {
    return {{"artistId", id}, {"page", {
        {"cursor", page.cursor}, {"more", page.more}, {"size", limit}, {"total", page.total}
    }}};
}

inline bool parseArtistAlbumPage(const nlohmann::json &response, int limit, ArtistAlbumPage &page,
                                 std::vector<Playlist> &out) {
    const auto code = jsonInt(response, "code");
    if (code < 200 || code >= 300) return false;
    const auto &data = field(response, "data");
    for (const auto *wrapper : {&data, &response}) {
        for (const auto *items : {&field(*wrapper, "albumlist"), &field(*wrapper, "albumList"),
                                  &field(*wrapper, "hotAlbums"), &field(*wrapper, "albums"),
                                  &field(*wrapper, "list"), wrapper}) {
            if (!items->is_array()) continue;
            std::vector<Playlist> albums;
            for (const auto &entry : *items) {
                const auto &nested = field(entry, "album");
                const auto &src = nested.is_object() ? nested : entry;
                Playlist item;
                item.id = jsonId(src, "id");
                if (!item.id) item.id = jsonId(src, "albumId");
                item.name = jsonStr(src, "name");
                if (item.name.empty()) item.name = jsonStr(src, "albumName");
                if (!item.id || item.name.empty()) continue;
                item.track_count = static_cast<int>(std::clamp(jsonInt(src, "size", jsonInt(src, "trackCount")),
                                                              0LL, 1LL * INT_MAX));
                item.publish_time_ms = std::max(0LL, jsonInt(src, "publishTime"));
                for (const auto *key : {"coverUrl", "picUrl", "blurPicUrl", "coverImgUrl"}) {
                    auto url = jsonStr(src, key);
                    if (url.find_first_not_of(" \t\r\n") == std::string::npos) continue;
                    item.cover_url = std::move(url);
                    break;
                }
                albums.push_back(std::move(item));
            }
            if (!items->empty() && albums.empty()) continue;

            const auto &wire_page = field(field(*wrapper, "albumids"), "page");
            const auto decoded = wire_page.is_string()
                ? nlohmann::json::parse(wire_page.get_ref<const std::string &>(), nullptr, false) : wire_page;
            page.cursor = jsonStr(decoded, "cursor");
            page.total = static_cast<int>(std::clamp(jsonInt(decoded, "total", page.total), 0LL, 1LL * INT_MAX));
            const int next = nextPageOffset(page.offset, items->size());
            const bool inferred = items->size() >= static_cast<std::size_t>(limit);
            page.more = next > page.offset && jsonBool(decoded, "more", jsonBool(*wrapper, "more",
                jsonBool(*wrapper, "hasMore", jsonBool(response, "more", jsonBool(response, "hasMore", inferred)))));
            page.offset = next;
            out.clear();
            appendUniqueById(out, albums);
            return true;
        }
    }
    return false;
}

} // namespace ntv::tv
