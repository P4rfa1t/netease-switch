#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ntv::bg {
namespace json_lite {

class Scan {
public:
    explicit Scan(std::string_view input) : rest_(input) {}

    char peek() {
        while (!rest_.empty() && std::string_view(" \t\r\n").find(rest_.front()) != std::string_view::npos)
            rest_.remove_prefix(1);
        return rest_.empty() ? '\0' : rest_.front();
    }
    bool done() { peek(); return rest_.empty(); }
    bool take(char c) {
        if (peek() != c || rest_.empty()) return false;
        rest_.remove_prefix(1);
        return true;
    }

    bool string(std::string* out = nullptr, std::size_t capacity = 4096) {
        if (!take('"')) return false;
        if (out) out->clear();
        while (!rest_.empty()) {
            uint32_t code = static_cast<unsigned char>(rest_.front());
            rest_.remove_prefix(1);
            if (code == '"') return true;
            if (code < 0x20) return false;
            if (code != '\\') {
                if (out && out->size() < capacity) out->push_back(static_cast<char>(code));
                continue;
            }
            if (rest_.empty()) return false;
            const char escape = rest_.front();
            rest_.remove_prefix(1);
            switch (escape) {
                case '"': case '\\': case '/': code = escape; break;
                case 'b': code = '\b'; break;
                case 'f': code = '\f'; break;
                case 'n': code = '\n'; break;
                case 'r': code = '\r'; break;
                case 't': code = '\t'; break;
                case 'u': {
                    if (!hex4(code)) return false;
                    if (code >= 0xD800 && code <= 0xDBFF) {
                        uint32_t low;
                        if (!literal("\\u") || !hex4(low) || low < 0xDC00 || low > 0xDFFF) return false;
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                    } else if (code >= 0xDC00 && code <= 0xDFFF) return false;
                    break;
                }
                default: return false;
            }
            if (out) {
                const unsigned width = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
                if (out->size() + width <= capacity) {
                    constexpr unsigned lead[] = {0, 0, 0xC0, 0xE0, 0xF0};
                    out->push_back(static_cast<char>(lead[width] | (code >> (6 * (width - 1)))));
                    for (unsigned i = width - 1; i; --i)
                        out->push_back(static_cast<char>(0x80 | ((code >> (6 * (i - 1))) & 0x3F)));
                } else capacity = out->size();
            }
        }
        return false;
    }

    bool value(std::string_view& span, unsigned depth = 0) {
        const auto kind = peek();
        const auto start = rest_;
        if (depth > 32) return false;
        if (kind == '{' || kind == '[') {
            rest_.remove_prefix(1);
            const auto close = kind == '{' ? '}' : ']';
            if (!take(close)) {
                do {
                    std::string_view child;
                    if (kind == '{' && (!string() || !take(':'))) return false;
                    if (!value(child, depth + 1)) return false;
                } while (take(','));
                if (!take(close)) return false;
            }
        } else if (kind == '"') {
            if (!string()) return false;
        } else if (kind == 'n' || kind == 't' || kind == 'f') {
            if (!literal(kind == 'n' ? "null" : kind == 't' ? "true" : "false")) return false;
        } else {
            if (!number()) return false;
        }
        span = start.substr(0, start.size() - rest_.size());
        return true;
    }

private:
    bool literal(std::string_view text) {
        if (rest_.substr(0, text.size()) != text) return false;
        rest_.remove_prefix(text.size());
        return true;
    }
    bool hex4(uint32_t& code) {
        if (rest_.size() < 4) return false;
        code = 0;
        for (const char c : rest_.substr(0, 4)) {
            if (c >= '0' && c <= '9') code = code * 16 + c - '0';
            else if (c >= 'a' && c <= 'f') code = code * 16 + c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') code = code * 16 + c - 'A' + 10;
            else return false;
        }
        rest_.remove_prefix(4);
        return true;
    }
    bool digits() {
        const auto size = rest_.size();
        while (!rest_.empty() && rest_.front() >= '0' && rest_.front() <= '9') rest_.remove_prefix(1);
        return size != rest_.size();
    }
    bool number() {
        literal("-");
        if (!literal("0") && !digits()) return false;
        if (literal(".") && !digits()) return false;
        if (literal("e") || literal("E")) {
            if (!literal("+")) literal("-");
            return digits();
        }
        return true;
    }
    std::string_view rest_;
};

inline std::string_view document(std::string_view json) {
    Scan scan(json);
    std::string_view out;
    return scan.value(out) && scan.done() ? out : std::string_view{};
}

inline std::string_view field(std::string_view object, std::string_view key) {
    Scan scan(object);
    if (!scan.take('{') || scan.peek() == '}') return {};
    std::string name;
    do {
        std::string_view value;
        if (!scan.string(&name, 128) || !scan.take(':') || !scan.value(value)) return {};
        if (name == key) return value;
    } while (scan.take(','));
    return {};
}

inline uint64_t integer(std::string_view value) {
    if (value.empty()) return 0;
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
        value = value.substr(1, value.size() - 2);
    uint64_t out = 0;
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, out);
    return parsed.ec == std::errc{} && parsed.ptr == end ? out : 0;
}

inline std::string text(std::string_view value, std::size_t capacity) {
    std::string out;
    return Scan(value).string(&out, capacity) ? out : std::string{};
}

inline uint32_t duration(std::string_view value) {
    return static_cast<uint32_t>(std::min<uint64_t>(UINT32_MAX, integer(value)));
}

} // namespace json_lite

struct ParsedSongUrl {
    std::string url;
    uint64_t code = 0;
    uint64_t fee = 0;
    uint64_t br = 0;
    std::string type;
    uint64_t size = 0;
    uint32_t time = 0;
    bool trial = false;
};

inline bool parseSongUrlResponse(std::string_view json, ParsedSongUrl& out) {
    using namespace json_lite;
    out = {};
    Scan items(field(document(json), "data"));
    std::string_view item;
    if (!items.take('[') || !items.value(item)) return false;
    out.url = text(field(item, "url"), 4097);
    out.code = integer(field(item, "code"));
    out.fee = integer(field(item, "fee"));
    out.br = integer(field(item, "br"));
    out.type = text(field(item, "type"), 16);
    out.size = integer(field(item, "size"));
    out.time = duration(field(item, "time"));
    const auto trial = field(item, "freeTrialInfo");
    out.trial = !trial.empty() && trial != "null";
    std::string_view url = out.url;
    const auto scheme = url.substr(0, 8) == "https://" ? 8u : url.substr(0, 7) == "http://" ? 7u : 0u;
    if (!scheme || url.size() <= scheme || url.size() > 4096) return false;
    url.remove_prefix(scheme);
    const auto authority = url.substr(0, url.find_first_of("/?#"));
    return out.code == 200 && !out.trial && (out.type == "mp3" || out.type == "MP3") &&
           !authority.empty() && authority.find('@') == std::string_view::npos &&
           std::none_of(url.begin(), url.end(), [](unsigned char c) { return c <= 32 || c >= 127 || c == '\\'; });
}

enum class HeartbeatResponseKind { Intelligence, Tv, Similar };
struct HeartbeatTrack {
    uint64_t song_id = 0;
    std::string title;
    std::string artist;
    uint32_t duration_ms = 0;
};

inline bool parseHeartbeatSongs(std::string_view json, HeartbeatResponseKind kind,
                                std::vector<HeartbeatTrack>& out, std::size_t limit) {
    using namespace json_lite;
    out.clear();
    const auto root = document(json);
    const auto code = field(root, "code");
    if (!code.empty() && integer(code) != 200) return false;
    auto data = field(root, kind == HeartbeatResponseKind::Similar ? "songs" : "data");
    if (kind == HeartbeatResponseKind::Tv) data = field(data, "spList");
    Scan list(data);
    if (!list.take('[')) return false;
    while (out.size() < limit && list.peek() != ']') {
        std::string_view item;
        if (!list.value(item)) return false;
        if (kind == HeartbeatResponseKind::Intelligence) item = field(item, "songInfo");
        if (kind == HeartbeatResponseKind::Tv) item = field(item, "simpleSongData");
        HeartbeatTrack track;
        track.song_id = integer(field(item, "id"));
        if (!track.song_id) track.song_id = integer(field(item, "songId"));
        if (track.song_id) {
            track.title = text(field(item, "name"), 128);
            if (track.title.empty()) track.title = text(field(item, "songName"), 128);
            track.duration_ms = duration(field(item, "dt"));
            if (!track.duration_ms) track.duration_ms = duration(field(item, "duration"));
            auto artists = field(item, "ar");
            if (artists.empty() || artists == "null") artists = field(item, "artists");
            Scan names(artists);
            if (names.take('[')) {
                std::string_view entry;
                while (track.artist.size() < 80 && names.value(entry)) {
                    auto name = text(field(entry, "name"), 80);
                    if (!name.empty()) {
                        if (!track.artist.empty()) track.artist += " / ";
                        track.artist += name;
                    }
                    if (!names.take(',')) break;
                }
            }
            if (track.artist.empty()) track.artist = text(field(item, "artistName"), 80);
            if (std::none_of(out.begin(), out.end(), [&](const auto& entry) { return entry.song_id == track.song_id; }))
                out.push_back(std::move(track));
        }
        if (!list.take(',')) break;
    }
    return true;
}

} // namespace ntv::bg
