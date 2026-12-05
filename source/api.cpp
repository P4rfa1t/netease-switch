#include "api.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <set>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "crypto.hpp"
#include "util.hpp"

namespace ntv {
namespace {

// nlohmann's value()/at()/get() throw on null or type mismatch; an uncaught
// exception aborts on libnx. Always use these null-safe helpers.
std::string jsonStr(const nlohmann::json &j, const char *key, const char *fallback = "") {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null() || !it->is_string()) return fallback;
    return it->get<std::string>();
}

long long jsonInt(const nlohmann::json &j, const char *key, long long fallback = 0) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    if (it->is_number_unsigned()) {
        const auto v = it->get<uint64_t>();
        return v > static_cast<uint64_t>(LLONG_MAX) ? fallback : static_cast<long long>(v);
    }
    if (it->is_number_integer()) return it->get<long long>();
    if (it->is_number_float()) {
        const double value = it->get<double>();
        if (value >= static_cast<double>(LLONG_MIN) && value < static_cast<double>(LLONG_MAX))
            return static_cast<long long>(value);
    }
    if (it->is_string()) {
        const auto s = it->get<std::string>();
        long long v = fallback;
        const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
        if (r.ec == std::errc{} && r.ptr == s.data() + s.size()) return v;
    }
    return fallback;
}

uint64_t jsonId(const nlohmann::json &j, const char *key) {
    if (!j.is_object()) return 0;
    const auto it = j.find(key);
    if (it == j.end() || it->is_null()) return 0;
    if (it->is_number_unsigned()) return it->get<uint64_t>();
    if (it->is_number_integer()) {
        const auto value = it->get<int64_t>();
        return value > 0 ? static_cast<uint64_t>(value) : 0;
    }
    if (it->is_string()) {
        const auto s = it->get<std::string>();
        uint64_t value = 0;
        const auto r = std::from_chars(s.data(), s.data() + s.size(), value);
        if (r.ec == std::errc{} && r.ptr == s.data() + s.size()) return value;
    }
    return 0;
}

bool jsonBool(const nlohmann::json &j, const char *key, bool fallback = false) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null() || !it->is_boolean()) return fallback;
    return it->get<bool>();
}

void appendSong(std::vector<Song> &songs, const nlohmann::json &item) {
    Song song = NetEaseApi::parseSong(item);
    if (song.id != 0) songs.push_back(std::move(song));
}

const char *kHost = "https://interface3.music.163.com";
const char *kAppVer = "1.1.80";
const char *kVersionCode = "1001080";
const char *kDeviceIdPath = "sdmc:/switch/netease-switch/device_id.txt";
const char *kMusicUPath = "sdmc:/switch/netease-switch/music_u.txt";

std::string joinArtists(const nlohmann::json &song) {
    std::string out;
    const char *keys[] = {"ar", "artists"};
    for (const char *key : keys) {
        if (!song.contains(key) || !song[key].is_array()) continue;
        for (const auto &artist : song[key]) {
            const auto name = jsonStr(artist, "name");
            if (name.empty()) continue;
            if (!out.empty()) out += " / ";
            out += name;
        }
        if (!out.empty()) return out;
    }
    if (song.contains("dj") && song["dj"].is_object()) {
        return jsonStr(song["dj"], "nickname");
    }
    return out;
}

std::string albumName(const nlohmann::json &song) {
    if (song.contains("al") && song["al"].is_object()) return jsonStr(song["al"], "name");
    if (song.contains("album") && song["album"].is_object()) return jsonStr(song["album"], "name");
    return "";
}

std::string coverUrl(const nlohmann::json &song) {
    std::string url;
    if (song.contains("al") && song["al"].is_object()) url = jsonStr(song["al"], "picUrl");
    if (url.empty() && song.contains("album") && song["album"].is_object()) url = jsonStr(song["album"], "picUrl");
    if (url.empty()) url = jsonStr(song, "picUrl");
    if (url.empty()) url = jsonStr(song, "coverUrl");
    return url;
}

std::string readFile(const std::string &path) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return {};
    char buf[8193];
    const size_t n = fread(buf, 1, sizeof(buf), f);
    const bool readable = !ferror(f);
    fclose(f);
    if (!readable || n == sizeof(buf)) return {};
    std::string data(buf, n);
    while (!data.empty() && (data.back() == '\n' || data.back() == '\r' || data.back() == ' ')) {
        data.pop_back();
    }
    return data;
}

void writeFile(const std::string &path, const std::string &value) {
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return;
    fwrite(value.data(), 1, value.size(), f);
    fclose(f);
}

std::string trimUrl(std::string url) {
    if (url.find_first_not_of(" \t\r\n") == std::string::npos) url.clear();
    return url;
}

CardKind classifyResourceType(const std::string &rt, const std::string &target, const std::string &block_show) {
    std::string lower = rt;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "playlist" || lower == "toplist") return CardKind::Playlist;
    if (lower == "voicelist" || lower == "podcast_radio" || lower == "podcast_voice" || lower == "radio") {
        return CardKind::Radio;
    }
    if (lower == "dragon_ball" || lower == "dailysongs" || lower == "daily_recommend" || lower == "router") {
        return CardKind::Entry;
    }
    if (lower == "mv" || lower == "mlog" || lower == "video") return CardKind::Video;
    if (lower == "album") return CardKind::Album;
    if (lower == "artist") return CardKind::Artist;
    if (lower == "song" || lower == "music") {
        if (target.find("needDailyRecommend=true") != std::string::npos ||
            target.find("daily/recommend") != std::string::npos) {
            return CardKind::Entry;
        }
        return CardKind::Song;
    }
    if (block_show == "MUSIC") return CardKind::Song;
    if (!target.empty()) {
        if (target.find("daily/recommend") != std::string::npos ||
            target.find("private/fm") != std::string::npos ||
            target.find("heart") != std::string::npos) {
            return CardKind::Entry;
        }
        if (target.find("PODCAST_ID=") != std::string::npos) return CardKind::Radio;
        if (target.find("LIST_ID=") != std::string::npos) return CardKind::Playlist;
    }
    return CardKind::Other;
}

HomeCard parseHomepageV2Card(const nlohmann::json &item, const std::string &block_show) {
    HomeCard c;
    c.showType = jsonStr(item, "showType");
    c.resourceType = jsonStr(item, "resourceType");
    c.title = jsonStr(item, "title");
    c.subtitle = jsonStr(item, "subTitle");
    c.id = jsonId(item, "resourceId");
    c.play_count = jsonInt(item, "playCount");
    const auto duration = jsonInt(item, "duration");
    if (duration > 0 && duration <= INT_MAX) c.duration_ms = static_cast<int>(duration);

    auto img = item.find("imageInfo");
    if (img != item.end() && img->is_object()) {
        c.cover = trimUrl(jsonStr(*img, "url"));
        if (c.cover.empty()) c.cover = trimUrl(jsonStr(*img, "onImageIconUrl"));
        if (c.subtitle.empty()) c.subtitle = jsonStr(*img, "onImageText");
    }
    if (c.cover.empty()) c.cover = trimUrl(jsonStr(item, "coverImgUrl"));
    if (c.cover.empty()) c.cover = trimUrl(jsonStr(item, "picUrl"));
    if (const auto block = item.find("block"); block != item.end() && block->is_object()) {
        if (!c.id) c.id = jsonId(*block, "id");
        if (c.title.empty()) c.title = jsonStr(*block, "name");
        if (c.cover.empty()) c.cover = trimUrl(jsonStr(*block, "coverImgUrl"));
        if (c.cover.empty()) c.cover = trimUrl(jsonStr(*block, "picUrl"));
        if (!c.play_count) c.play_count = jsonInt(*block, "playCount");
        if (block_show == "MUSIC" || c.resourceType == "SONG") {
            const auto song = NetEaseApi::parseSong(*block);
            if (c.cover.empty()) c.cover = song.cover_url;
            if (c.subtitle.empty()) c.subtitle = song.artist;
            if (!c.duration_ms) c.duration_ms = song.duration_ms;
        }
    }

    auto inter = item.find("interactive");
    if (inter != item.end() && inter->is_object()) {
        c.target = jsonStr(*inter, "target");
    }
    if (c.id == 0 && !c.target.empty()) {
        c.id = NetEaseApi::queryParamU64(c.target, "LIST_ID");
        if (c.id == 0) c.id = NetEaseApi::queryParamU64(c.target, "PODCAST_ID");
        if (c.id == 0) c.id = NetEaseApi::queryParamU64(c.target, "ARTIST_ID");
        if (c.id == 0) c.id = NetEaseApi::queryParamU64(c.target, "id");
    }
    c.kind = classifyResourceType(c.resourceType, c.target, block_show);
    if (c.title == "每日推荐" && c.kind == CardKind::Other) c.kind = CardKind::Entry;
    return c;
}

void collectHomepageV2Cards(const nlohmann::json &item, HomeBlock &block, int depth = 0) {
    if (!item.is_object()) return;
    const auto type = jsonStr(item, "showType");
    if (type == "CHECK_MORE") return;
    const auto children = item.find("subscribeList");
    if (depth < 2 && children != item.end() && children->is_array() && !children->empty()) {
        for (const auto &child : *children) collectHomepageV2Cards(child, block, depth + 1);
        return;
    }
    auto card = parseHomepageV2Card(item, block.showType);
    if (card.title.empty() && card.cover.empty()) return;
    if (card.resourceType.empty() && block.showType == "MUSIC" && card.id) {
        card.resourceType = "song";
        card.kind = CardKind::Song;
    }
    block.cards.push_back(std::move(card));
}

HomeCard parseTvBlockResource(const nlohmann::json &rb) {
    HomeCard c;
    c.id = jsonId(rb, "resourceId");
    c.resourceType = jsonStr(rb, "resourceType");
    c.target = jsonStr(rb, "targetUrl");
    const auto info_it = rb.find("resourceInfo");
    if (info_it == rb.end() || !info_it->is_object()) return c;
    const auto &info = *info_it;

    if (c.resourceType == "dragon_ball") {
        c.kind = CardKind::Entry;
        c.title = jsonStr(info, "name");
        c.subtitle = jsonStr(info, "text");
        c.cover = trimUrl(jsonStr(info, "iconUrl"));
        if (c.target.empty()) c.target = jsonStr(info, "url");
        return c;
    }
    if (c.resourceType == "mv" || c.resourceType == "mlog") {
        c.kind = CardKind::Video;
        if (info.contains("resource") && info["resource"].is_object() &&
            info["resource"].contains("mlogBaseData") && info["resource"]["mlogBaseData"].is_object()) {
            const auto &mbd = info["resource"]["mlogBaseData"];
            c.title = jsonStr(mbd, "text");
            c.cover = trimUrl(jsonStr(mbd, "coverUrl"));
            c.play_count = jsonInt(mbd, "playCount");
        }
        if (c.title.empty()) c.title = jsonStr(info, "name");
        if (c.cover.empty()) c.cover = trimUrl(jsonStr(info, "coverUrl"));
        if (c.cover.empty()) c.cover = trimUrl(jsonStr(info, "picUrl"));
        if (c.id == 0) c.id = jsonId(info, "id");
        return c;
    }
    if (c.resourceType == "playlist" || c.resourceType == "voicelist") {
        c.kind = (c.resourceType == "voicelist") ? CardKind::Radio : CardKind::Playlist;
        c.title = jsonStr(info, "name");
        c.cover = trimUrl(jsonStr(info, "coverImgUrl"));
        c.subtitle = jsonStr(info, "description");
        c.play_count = jsonInt(info, "playCount");
        if (c.id == 0) c.id = jsonId(info, "id");
        if (c.id == 0) c.id = NetEaseApi::queryParamU64(c.target, "PODCAST_ID");
        if (c.id == 0) c.id = NetEaseApi::queryParamU64(c.target, "LIST_ID");
        return c;
    }

    c.kind = classifyResourceType(c.resourceType, c.target, {});
    c.title = jsonStr(info, "longTitle");
    c.subtitle = jsonStr(info, "shortTitle");
    c.cover = trimUrl(jsonStr(info, "videoCoverUrl"));
    if (c.cover.empty()) c.cover = trimUrl(jsonStr(info, "coverImgUrl"));
    if (c.cover.empty()) c.cover = trimUrl(jsonStr(info, "picUrl"));
    if (c.id == 0 && c.resourceType == "PLAYLIST") {
        c.id = NetEaseApi::queryParamU64(c.target, "LIST_ID");
    }
    if (c.title.empty()) c.title = jsonStr(info, "name");
    if (c.title.empty()) c.title = jsonStr(info, "title");
    if (!c.id) c.id = jsonId(info, "id");
    return c;
}

void parsePlaylistArray(const nlohmann::json &arr, std::vector<Playlist> &out, bool subscribed_default = false) {
    if (!arr.is_array()) return;
    for (const auto &item : arr) {
        if (!item.is_object()) continue;
        Playlist p;
        p.id = jsonId(item, "id");
        if (p.id == 0) p.id = jsonId(item, "voiceListId");
        p.name = jsonStr(item, "name");
        if (p.name.empty()) p.name = jsonStr(item, "voiceListName");
        p.track_count = static_cast<int>(jsonInt(item, "trackCount"));
        if (p.track_count == 0) p.track_count = static_cast<int>(jsonInt(item, "size"));
        p.play_count = jsonInt(item, "playCount");
        p.special_type = static_cast<int>(jsonInt(item, "specialType"));
        p.subscribed = jsonBool(item, "subscribed", subscribed_default);
        p.cover_url = trimUrl(jsonStr(item, "coverImgUrl"));
        if (p.cover_url.empty()) p.cover_url = trimUrl(jsonStr(item, "coverUrl"));
        if (p.cover_url.empty()) p.cover_url = trimUrl(jsonStr(item, "picUrl"));
        if (item.contains("creator") && item["creator"].is_object()) {
            p.creator = jsonStr(item["creator"], "nickname");
        }
        if (p.creator.empty()) p.creator = jsonStr(item, "updateFrequency");
        if (p.creator.empty()) p.creator = jsonStr(item, "copywriter");
        if (p.creator.empty()) p.creator = jsonStr(item, "artistName");
        if (p.id != 0 && !p.name.empty()) out.push_back(std::move(p));
    }
}

} // namespace

uint64_t NetEaseApi::queryParamU64(const std::string &url, const std::string &key) {
    const size_t q = url.find('?');
    if (q == std::string::npos) return 0;
    size_t pos = q + 1;
    const std::string needle = key + "=";
    while (pos < url.size()) {
        size_t amp = url.find('&', pos);
        if (amp == std::string::npos) amp = url.size();
        if (amp - pos > needle.size() && url.compare(pos, needle.size(), needle) == 0) {
            const std::string val = url.substr(pos + needle.size(), amp - pos - needle.size());
            uint64_t out = 0;
            const auto r = std::from_chars(val.data(), val.data() + val.size(), out);
            if (r.ec == std::errc{} && r.ptr == val.data() + val.size()) return out;
            return 0;
        }
        pos = amp + 1;
    }
    return 0;
}

NetEaseApi::NetEaseApi(HttpClient &http, std::string device, std::string session, uint64_t uid)
    : http_(http), device_id_(std::move(device)), music_u_(std::move(session)), uid_(uid) {}

void NetEaseApi::loadSession() {
    device_id_ = readFile(kDeviceIdPath);
    if (device_id_.empty()) {
        device_id_ = crypto::randomHex(16);
        mkdir("sdmc:/switch", 0777);
        mkdir("sdmc:/switch/netease-switch", 0777);
        writeFile(kDeviceIdPath, device_id_);
    }
    music_u_ = readFile(kMusicUPath);
    if (music_u_.empty()) music_u_ = http_.cookie("MUSIC_U");
    if (!music_u_.empty()) http_.setCookie("MUSIC_U", music_u_);
}

void NetEaseApi::setMusicU(const std::string &value) {
    music_u_ = value;
    http_.setCookie("MUSIC_U", value);
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/netease-switch", 0777);
    writeFile(kMusicUPath, value);
}

void NetEaseApi::logoutRemote(const std::atomic<bool> *cancel) {
    if (!music_u_.empty()) call("logout", nullptr, nullptr, cancel);
}

void NetEaseApi::clearSession() {
    music_u_.clear();
    uid_ = 0;
    http_.clearCookies();
    if (remove(kMusicUPath) != 0 && errno != ENOENT) {
        logf("[login] failed to remove stored session");
    }
}

std::string NetEaseApi::cookieHeader() const {
    std::string out = "os=android; appver=" + std::string(kAppVer) +
                      "; versioncode=" + kVersionCode + "; deviceId=" + device_id_ +
                      "; osver=9; mobilename=NintendoSwitch; resolution=1920x1080; "
                      "channel=netease; packageType=official; sn=";
    if (!music_u_.empty()) out += "; MUSIC_U=" + music_u_;
    return out;
}

nlohmann::json NetEaseApi::headerJson() {
    nlohmann::json header = {
        {"os", "android"},
        {"appver", kAppVer},
        {"versioncode", kVersionCode},
        {"deviceId", device_id_},
        {"osver", "9"},
        {"mobilename", "NintendoSwitch"},
        {"resolution", "1920x1080"},
        {"channel", "netease"},
        {"packageType", "official"},
        {"sn", ""},
        {"requestId", std::to_string(static_cast<uint64_t>(clockSeconds() * 1000.0)) +
                          "_" + std::to_string(++request_sequence_)},
    };
    if (!music_u_.empty()) header["MUSIC_U"] = music_u_;
    return header;
}

nlohmann::json NetEaseApi::call(const std::string &path, const nlohmann::json &body,
                                const nlohmann::json &query, const std::atomic<bool> *cancel) {
    last_error_.clear();
    if (cancel && cancel->load()) return nlohmann::json::object();
    nlohmann::json payload = body.is_null() ? nlohmann::json::object() : body;

    std::string qs;
    if (query.is_object()) {
        for (auto it = query.begin(); it != query.end(); ++it) {
            std::string value = it.value().is_string() ? it.value().get<std::string>()
                                                       : it.value().dump();
            if (!qs.empty()) qs += "&";
            qs += urlEncode(it.key()) + "=" + urlEncode(value);
            payload[it.key()] = value;
        }
    }

    payload["header"] = headerJson();
    payload["e_r"] = "true";

    std::string inner = "/api/" + path;
    std::string params = crypto::eapiEncrypt(inner, payload.dump());
    if (params.empty()) {
        last_error_ = "API 请求加密失败";
        return nlohmann::json::object();
    }
    std::string url = std::string(kHost) + "/eapi/" + path;
    if (!qs.empty()) url += "?" + qs;

    HttpResult r = http_.postFormWithCookie(url, "params=" + params, cookieHeader(), cancel);
    if (!r.ok()) {
        last_error_ = r.error.empty() ? "HTTP " + std::to_string(r.status) : r.error;
        logf("[api] %s: %s", path.c_str(), last_error_.c_str());
        return nlohmann::json::object();
    }

    try {
        auto parsed = nlohmann::json::parse(r.body, nullptr, false);
        if (parsed.is_discarded()) {
            std::string decoded;
            if (crypto::eapiDecrypt(r.body, decoded)) {
                parsed = nlohmann::json::parse(decoded, nullptr, false);
            }
        }
        if (parsed.is_object()) return parsed;
        last_error_ = "API 响应解析失败";
    } catch (const std::bad_alloc &) {
        last_error_ = "解析 API 响应时内存不足";
    }
    logf("[api] %s: %s", path.c_str(), last_error_.c_str());
    return nlohmann::json::object();
}

Song NetEaseApi::parseSong(const nlohmann::json &j) {
    Song s;
    if (!j.is_object()) return s;
    s.id = jsonId(j, "id");
    s.name = jsonStr(j, "name");
    s.artist = joinArtists(j);
    s.album = albumName(j);
    s.cover_url = coverUrl(j);
    auto duration = jsonInt(j, "dt");
    if (duration <= 0) duration = jsonInt(j, "duration");
    if (duration > 0 && duration <= INT_MAX) s.duration_ms = static_cast<int>(duration);
    return s;
}

bool NetEaseApi::loggedIn() const {
    return !music_u_.empty();
}

bool NetEaseApi::account(uint64_t &uid, std::string &nickname, std::string *avatar,
                         std::string *vip, const std::atomic<bool> *cancel) {
    auto j = call("nuser/account/get", nullptr, nullptr, cancel);
    if (!j.contains("account") || j["account"].is_null()) return false;
    uid = jsonId(j["account"], "id");
    uid_ = uid;
    if (j.contains("profile") && j["profile"].is_object()) {
        const auto &p = j["profile"];
        nickname = jsonStr(p, "nickname");
        if (avatar) *avatar = jsonStr(p, "avatarUrl");
        if (vip) {
            int vip_type = static_cast<int>(jsonInt(p, "vipType"));
            if (vip_type > 0) *vip = "黑胶 VIP";
        }
    }
    return uid != 0;
}

bool NetEaseApi::qrCreate(std::string &unikey, const std::atomic<bool> *cancel) {
    auto j = call("login/qrcode/unikey", {{"type", "2"}}, nullptr, cancel);
    if (static_cast<int>(jsonInt(j, "code")) != 200) return false;
    unikey = jsonStr(j, "unikey");
    return !unikey.empty();
}

int NetEaseApi::qrCheck(const std::string &unikey, std::string *new_music_u,
                        const std::atomic<bool> *cancel) {
    auto j = call("login/qrcode/client/login", {{"type", "2"}, {"key", unikey}}, nullptr, cancel);
    int code = static_cast<int>(jsonInt(j, "code", -1));
    if (code == 803) {
        std::string cookie = http_.cookie("MUSIC_U");
        if (cookie.empty()) {
            last_error_ = "扫码确认成功，但响应未提供会话凭证";
            return -1;
        }
        if (new_music_u) *new_music_u = cookie;
        else if (cookie != music_u_) setMusicU(cookie);
    }
    return code;
}

bool NetEaseApi::homeBlocks(std::vector<HomeBlock> &out, int cursor,
                            const std::string &next_tokens, std::string *out_next,
                            const std::atomic<bool> *cancel) {
    out.clear();
    if (out_next) out_next->clear();

    // Logged-in TV homepage stream (supports cursor/next pagination & personalized blocks).
    if (loggedIn()) {
        auto j = call("music/multi/terminal/tv/homepage/get", nlohmann::json(),
                      {{"cursor", std::to_string(cursor)},
                       {"next", next_tokens},
                       {"positionCode", "IOT_TV_HOME_RECOMMEND_PAGE"},
                       {"sendVipScene", ""}},
                      cancel);
        if (j.contains("data") && j["data"].is_object() &&
            j["data"].contains("blocks") && j["data"]["blocks"].is_array()) {
            if (out_next && j["data"].contains("next") && j["data"]["next"].is_array()) {
                std::string joined;
                for (const auto &tok : j["data"]["next"]) {
                    if (!tok.is_string()) continue;
                    if (!joined.empty()) joined += ",";
                    joined += tok.get<std::string>();
                }
                *out_next = std::move(joined);
            }
            for (const auto &item : j["data"]["blocks"]) {
                if (!item.is_object()) continue;
                HomeBlock b;
                b.blockCode = jsonStr(item, "blockCode");
                b.showType = jsonStr(item, "showType");
                b.title = jsonStr(item, "title");
                if (b.showType == "CHECK_MORE" || b.showType == "block_view_type_back_top") continue;
                collectHomepageV2Cards(item, b);
                if (!b.cards.empty() || b.showType == "GREETING") out.push_back(std::move(b));
            }
            if (!out.empty()) return true;
        }
    }

    if (cursor > 0) return false;

    // Fallback & anonymous TV homepage: homepage/tv/block/page returns 6 real blocks even anonymously.
    auto j = call("homepage/tv/block/page",
                  {{"positionCode", "IOT_TV_HOME_RECOMMEND_PAGE"}}, nullptr, cancel);
    if (!j.contains("data") || !j["data"].is_object() ||
        !j["data"].contains("blocks") || !j["data"]["blocks"].is_array()) {
        return false;
    }
    for (const auto &item : j["data"]["blocks"]) {
        if (!item.is_object()) continue;
        HomeBlock b;
        b.blockCode = jsonStr(item, "blockCode");
        b.title = jsonStr(item, "title");
        if (b.blockCode == "HOMEPAGE_BLOCK_TV_BANNER") b.showType = "BANNER";
        else if (b.blockCode == "HOMEPAGE_BLOCK_TV_YUNCUN_FEATURE") b.showType = "ENTRY";
        else if (b.blockCode == "TV_CHILDREN_ZONE" || b.blockCode == "TV_VOICE_BOOK_RCMD") b.showType = "RADIO";
        else if (b.blockCode == "HOMEPAGE_BLOCK_TV_EXC_MLOG") b.showType = "VIDEO";
        else b.showType = "PLAYLIST";

        if (item.contains("resources") && item["resources"].is_array()) {
            for (const auto &res : item["resources"]) {
                if (!res.is_object()) continue;
                HomeCard c = parseTvBlockResource(res);
                if (c.title.empty() && c.cover.empty()) continue;
                b.cards.push_back(std::move(c));
            }
        }
        if (!b.cards.empty()) out.push_back(std::move(b));
    }
    return true;
}

bool NetEaseApi::dailySongs(std::vector<Song> &out, const std::atomic<bool> *cancel) {
    auto j = call("v3/discovery/recommend/songs",
                  {{"ispush", "false"}, {"limit", "30"}, {"trialMode", "0"}}, nullptr, cancel);
    if (!j.contains("data") || !j["data"].is_object()) return false;
    if (!j["data"].contains("dailySongs") || !j["data"]["dailySongs"].is_array()) return false;
    out.clear();
    for (const auto &item : j["data"]["dailySongs"]) appendSong(out, item);
    return !out.empty();
}

bool NetEaseApi::recentSongs(std::vector<Song> &out, const std::atomic<bool> *cancel) {
    out.clear();
    if (!loggedIn()) return false;

    // Try TV recent play endpoint first
    auto tv = call("play-record/song/list", {{"limit", "50"}}, nullptr, cancel);
    if (tv.contains("data") && tv["data"].is_object() &&
        tv["data"].contains("list") && tv["data"]["list"].is_array()) {
        for (const auto &entry : tv["data"]["list"]) {
            if (!entry.is_object() || !entry.contains("data") || !entry["data"].is_object()) continue;
            appendSong(out, entry["data"]);
        }
        if (!out.empty()) return true;
    }

    if (uid_ == 0) return false;
    auto j = call("v1/play/record", {{"uid", std::to_string(uid_)}, {"type", "1"}}, nullptr, cancel);
    const nlohmann::json *items = nullptr;
    if (j.contains("allData") && j["allData"].is_array()) items = &j["allData"];
    else if (j.contains("weekData") && j["weekData"].is_array()) items = &j["weekData"];
    if (!items) return false;
    for (const auto &item : *items) {
        if (!item.is_object() || !item.contains("song") || !item["song"].is_object()) continue;
        appendSong(out, item["song"]);
    }
    return !out.empty();
}

bool NetEaseApi::userPlaylists(std::vector<Playlist> &out, const std::atomic<bool> *cancel) {
    out.clear();
    if (uid_ == 0) return recommendPlaylists(out, cancel);
    auto j = call("user/playlist",
                  {{"uid", std::to_string(uid_)},
                   {"limit", "1000"},
                   {"offset", "0"},
                   {"includeVideo", "true"}},
                  nullptr, cancel);
    if (j.contains("playlist")) parsePlaylistArray(j["playlist"], out);
    else if (j.contains("data") && j["data"].is_object() && j["data"].contains("playlist"))
        parsePlaylistArray(j["data"]["playlist"], out);
    return jsonInt(j, "code") == 200 || !out.empty();
}

bool NetEaseApi::minePlaylistSection(const char *path, bool subscribed, std::vector<Playlist> &out,
                                    const std::atomic<bool> *cancel) {
    out.clear();
    if (uid_ == 0) return false;
    auto j = call(path,
                  {{"userId", std::to_string(uid_)}, {"limit", "1000"}}, nullptr, cancel);
    if (j.contains("data") && j["data"].is_object() && j["data"].contains("playlist")) {
        const auto &pl = j["data"]["playlist"];
        if (pl.is_array()) {
            parsePlaylistArray(pl, out, subscribed);
        } else if (pl.is_string()) {
            auto parsed = nlohmann::json::parse(pl.get<std::string>(), nullptr, false);
            if (parsed.is_array()) parsePlaylistArray(parsed, out, subscribed);
        }
    }
    return jsonInt(j, "code") == 200 || !out.empty();
}

bool NetEaseApi::createdPlaylists(std::vector<Playlist> &out, const std::atomic<bool> *cancel) {
    return minePlaylistSection("user/playlist/create", false, out, cancel);
}

bool NetEaseApi::collectedPlaylists(std::vector<Playlist> &out, const std::atomic<bool> *cancel) {
    return minePlaylistSection("user/playlist/collect", true, out, cancel);
}

bool NetEaseApi::profileBackground(std::string &url, const std::atomic<bool> *cancel) {
    url.clear();
    if (uid_ == 0) return false;
    auto j = call("user/page/pretend/info", {{"userId", std::to_string(uid_)}}, nullptr, cancel);
    if (!j.contains("data") || !j["data"].is_object()) return false;
    const auto &d = j["data"];
    if (!d.contains("backgroundValue") || !d["backgroundValue"].is_object()) return false;
    const auto &bg = d["backgroundValue"];
    url = jsonStr(bg, "fullPicValue");
    if (url.empty()) url = jsonStr(bg, "singlePicValue");
    return !url.empty();
}

bool NetEaseApi::mineBanners(std::vector<BannerItem> &out, const std::atomic<bool> *cancel) {
    out.clear();
    auto j = call("music/multi/terminal/banner/list", nlohmann::json::object(), nullptr, cancel);
    if (!j.contains("data") || !j["data"].is_object() ||
        !j["data"].contains("banners") || !j["data"]["banners"].is_array()) {
        return false;
    }
    for (const auto &item : j["data"]["banners"]) {
        if (!item.is_object()) continue;
        BannerItem b;
        b.resource_id = jsonId(item, "resourceId");
        b.resource_type = jsonStr(item, "resourceType");
        b.title = jsonStr(item, "title");
        b.subtitle = jsonStr(item, "subtitle");
        b.pic_url = trimUrl(jsonStr(item, "picUrl"));
        b.target_url = jsonStr(item, "targetUrl");
        if (!b.pic_url.empty()) out.push_back(std::move(b));
        if (out.size() == 16) break;
    }
    return !out.empty();
}

bool NetEaseApi::toplists(std::vector<Playlist> &out, const std::atomic<bool> *cancel) {
    out.clear();
    auto j = call("toplist", nullptr, nullptr, cancel);
    if (!j.contains("list") || !j["list"].is_array()) {
        j = call("toplist/detail", nullptr, nullptr, cancel);
    }
    if (!j.contains("list") || !j["list"].is_array()) return false;
    parsePlaylistArray(j["list"], out, false);
    return !out.empty();
}

bool NetEaseApi::recommendPlaylists(std::vector<Playlist> &out, const std::atomic<bool> *cancel) {
    out.clear();
    auto j = call("personalized/playlist",
                  {{"limit", "30"}, {"total", "true"}, {"n", "1000"}}, nullptr, cancel);
    const nlohmann::json *items = nullptr;
    if (j.contains("result") && j["result"].is_array()) items = &j["result"];
    else if (j.contains("playlists") && j["playlists"].is_array()) items = &j["playlists"];
    if (!items) return false;
    parsePlaylistArray(*items, out, false);
    return !out.empty();
}

bool NetEaseApi::playlistSquare(const std::string &category, std::vector<Playlist> &out,
                                const std::atomic<bool> *cancel) {
    out.clear();
    nlohmann::json body = {{"n", "30"}};
    if (!category.empty() && category != "精选" && category != "全部") body["cat"] = category;
    auto j = call("playlist/tv/category/list", body, nullptr, cancel);
    if (j.contains("data") && j["data"].is_object() &&
        j["data"].contains("playlists") && j["data"]["playlists"].is_array()) {
        parsePlaylistArray(j["data"]["playlists"], out, false);
        if (!out.empty()) return true;
    }
    return category == "精选" && recommendPlaylists(out, cancel);
}

bool NetEaseApi::heartBeatSongs(const std::vector<uint64_t> &exclude_ids, int want,
                                std::vector<Song> &out, const std::atomic<bool> *cancel) {
    out.clear();
    if (want <= 0) want = 24;
    std::set<uint64_t> seen(exclude_ids.begin(), exclude_ids.end());
    std::vector<uint64_t> exclude = exclude_ids;

    for (int round = 0; round < 6 && static_cast<int>(out.size()) < want; ++round) {
        if (cancel && cancel->load()) return false;
        nlohmann::json body = {{"limit", "30"}};
        if (!exclude.empty()) {
            std::string arr = "[";
            const size_t limit = std::min<size_t>(exclude.size(), 40);
            for (size_t i = 0; i < limit; ++i) {
                if (i) arr += ",";
                arr += std::to_string(exclude[exclude.size() - 1 - i]);
            }
            arr += "]";
            body["unPlaySongIds"] = arr;
        }
        auto j = call("music/multi/terminal/tv/heart/beat/song/list", body, nullptr, cancel);
        if (!j.contains("data") || !j["data"].is_object() ||
            !j["data"].contains("spList") || !j["data"]["spList"].is_array()) {
            if (round == 0) return false;
            break;
        }
        int added = 0;
        for (const auto &entry : j["data"]["spList"]) {
            if (!entry.is_object() || !entry.contains("simpleSongData") || !entry["simpleSongData"].is_object()) {
                continue;
            }
            Song s = parseSong(entry["simpleSongData"]);
            if (s.id == 0 || seen.count(s.id)) continue;
            seen.insert(s.id);
            exclude.push_back(s.id);
            out.push_back(std::move(s));
            ++added;
            if (static_cast<int>(out.size()) >= want) break;
        }
        if (added == 0 && exclude.empty()) break;
    }
    return !out.empty();
}

bool NetEaseApi::newSongs(std::vector<Song> &out, const std::atomic<bool> *cancel) {
    out.clear();
    auto j = call("personalized/newsong", {{"limit", "100"}, {"areaId", "0"}}, nullptr, cancel);
    if (!j.contains("result") || !j["result"].is_array()) return false;
    for (const auto &entry : j["result"]) {
        if (!entry.is_object() || !entry.contains("song") || !entry["song"].is_object()) continue;
        Song s = parseSong(entry["song"]);
        if (s.cover_url.empty()) s.cover_url = trimUrl(jsonStr(entry, "picUrl"));
        if (s.id != 0) out.push_back(std::move(s));
    }
    return !out.empty();
}

bool NetEaseApi::playlistDetail(uint64_t id, std::vector<Song> &out, std::string &name,
                                std::string *cover, const std::atomic<bool> *cancel) {
    out.clear();
    const std::string sid = std::to_string(id);

    auto extract = [&](const nlohmann::json &j) -> bool {
        if (!j.contains("playlist") || !j["playlist"].is_object()) return false;
        const auto &pl = j["playlist"];
        if (name.empty()) name = jsonStr(pl, "name");
        if (cover && cover->empty()) *cover = trimUrl(jsonStr(pl, "coverImgUrl"));
        if (!pl.contains("tracks") || !pl["tracks"].is_array()) return false;
        out.clear();
        for (const auto &item : pl["tracks"]) appendSong(out, item);
        return !out.empty();
    };

    // playlist/tv/detail works both anonymously and logged-in.
    if (extract(call("playlist/tv/detail", {{"id", sid}, {"n", "1000"}}, nullptr, cancel))) {
        return true;
    }
    if (cancel && cancel->load()) return false;

    std::string cache_key = crypto::cacheKey({{"id", sid}, {"n", "1000"}, {"s", "8"}});
    if (extract(call("playlist/v4/detail",
                     {{"id", sid}, {"n", "1000"}, {"s", "8"}, {"cache_key", cache_key}},
                     nullptr, cancel))) {
        return true;
    }
    if (cancel && cancel->load()) return false;

    return extract(call("v3/playlist/detail", {{"id", sid}, {"n", "1000"}, {"s", "8"}}, nullptr, cancel));
}

bool NetEaseApi::radioPrograms(uint64_t radio_id, std::vector<Song> &out,
                               const std::atomic<bool> *cancel) {
    out.clear();
    auto j = call("v6/dj/program/byradio",
                  {{"radioId", std::to_string(radio_id)},
                   {"limit", "50"},
                   {"offset", "0"},
                   {"asc", "false"}},
                  nullptr, cancel);
    const nlohmann::json *programs = nullptr;
    if (j.contains("data") && j["data"].is_object() &&
        j["data"].contains("programs") && j["data"]["programs"].is_array()) {
        programs = &j["data"]["programs"];
    } else if (j.contains("programs") && j["programs"].is_array()) {
        programs = &j["programs"];
    }
    if (!programs) return false;
    for (const auto &prog : *programs) {
        if (!prog.is_object() || !prog.contains("mainSong") || !prog["mainSong"].is_object()) continue;
        Song s = parseSong(prog["mainSong"]);
        if (s.name.empty()) s.name = jsonStr(prog, "name");
        if (s.cover_url.empty()) s.cover_url = trimUrl(jsonStr(prog, "coverUrl"));
        if (s.artist.empty() && prog.contains("dj") && prog["dj"].is_object()) {
            s.artist = jsonStr(prog["dj"], "nickname");
        }
        if (s.id != 0) out.push_back(std::move(s));
    }
    return !out.empty();
}

bool NetEaseApi::privateFm(std::vector<Song> &out, const std::atomic<bool> *cancel) {
    out.clear();
    std::set<uint64_t> seen;
    for (int round = 0; round < 4 && out.size() < 12; ++round) {
        if (cancel && *cancel) return false;
        const auto response = call("v1/radio/get", {{"trialMode", "0"}}, nullptr, cancel);
        if (jsonInt(response, "code") != 200 || !response.contains("data") || !response["data"].is_array()) break;
        for (const auto &item : response["data"]) {
            auto song = parseSong(item);
            if (song.id && seen.insert(song.id).second) out.push_back(std::move(song));
            if (out.size() == 12) break;
        }
    }
    return !out.empty();
}

std::vector<std::string> NetEaseApi::playlistPreview(uint64_t id, const std::atomic<bool> *cancel) {
    std::vector<std::string> covers;
    const auto response = call("v6/playlist/detail", {{"id", std::to_string(id)}, {"n", "2"}}, nullptr, cancel);
    if (!response.contains("playlist") || !response["playlist"].is_object()) return covers;
    const auto &playlist = response["playlist"];
    if (!playlist.contains("tracks") || !playlist["tracks"].is_array()) return covers;
    for (const auto &item : playlist["tracks"]) {
        auto cover = parseSong(item).cover_url;
        if (!cover.empty() && std::find(covers.begin(), covers.end(), cover) == covers.end())
            covers.push_back(std::move(cover));
        if (covers.size() == 2) break;
    }
    return covers;
}

bool NetEaseApi::songUrl(uint64_t id, int br, std::string &url, std::string &error,
                         const std::atomic<bool> *cancel) {
    const char *level = br >= 1999000 ? "hires"
                        : br >= 999000 ? "lossless"
                        : br >= 320000 ? "exhigh"
                        : br >= 192000 ? "higher"
                                       : "standard";
    const char *encode = br >= 999000 ? "flac" : "mp3";

    auto tryIds = [&](const std::string &ids_str, int &fee_out, int &code_out) -> bool {
        auto j = call("song/enhance/player/url/v1", nlohmann::json(),
                      {{"ids", ids_str},
                       {"level", level},
                       {"encodeType", encode},
                       {"trialMode", "0"}},
                      cancel);
        if (j.contains("data") && j["data"].is_array() && !j["data"].empty()) {
            const auto &first = j["data"][0];
            url = jsonStr(first, "url");
            code_out = static_cast<int>(jsonInt(first, "code"));
            fee_out = static_cast<int>(jsonInt(first, "fee"));
            logf("[api] url id=%llu code=%d fee=%d br=%d type=%s level=%s size=%lld url=%d",
                 static_cast<unsigned long long>(id), code_out, fee_out,
                 static_cast<int>(jsonInt(first, "br")), jsonStr(first, "type").c_str(),
                 jsonStr(first, "level").c_str(),
                 static_cast<long long>(jsonInt(first, "size")), static_cast<int>(!url.empty()));
            if (code_out != 200 || (first.contains("freeTrialInfo") && first["freeTrialInfo"].is_object()))
                url.clear();
            return !url.empty();
        }
        return false;
    };

    int fee = 0, code = 0;
    if (tryIds("[" + std::to_string(id) + "]", fee, code)) return true;
    if (cancel && cancel->load()) {
        error = "请求已取消";
        return false;
    }
    nlohmann::json legacy = nlohmann::json::array();
    legacy.push_back({{"id", id}, {"v", 0}});
    if (tryIds(legacy.dump(), fee, code)) return true;
    if (cancel && *cancel) return false;
    legacy.clear();
    legacy.push_back(std::to_string(id) + "_0");
    if (tryIds(legacy.dump(), fee, code)) return true;

    if (code == 404 || fee != 0) {
        error = loggedIn() ? "该歌曲暂无版权或需要 VIP" : "该歌曲需要登录或 VIP 才能播放";
        return false;
    }
    error = last_error_.empty() ? "获取播放地址失败" : last_error_;
    return false;
}

bool NetEaseApi::lyricFull(uint64_t id, std::string &lrc, std::string &translated,
                           std::string &roman, bool &instrumental,
                           const std::atomic<bool> *cancel) {
    lrc.clear();
    translated.clear();
    roman.clear();
    instrumental = false;

    auto extract = [&](const nlohmann::json &j) -> bool {
        instrumental = jsonBool(j, "nolyric");
        if (!last_error_.empty()) return false;
        if (j.contains("yrc") && j["yrc"].is_object()) lrc = jsonStr(j["yrc"], "lyric");
        if (lrc.empty() && j.contains("klyric") && j["klyric"].is_object()) {
            auto karaoke = jsonStr(j["klyric"], "lyric");
            if (karaoke.find(",0)") != std::string::npos) lrc = std::move(karaoke);
        }
        if (lrc.empty() && j.contains("lrc") && j["lrc"].is_object()) lrc = jsonStr(j["lrc"], "lyric");
        if (j.contains("ytlrc") && j["ytlrc"].is_object()) translated = jsonStr(j["ytlrc"], "lyric");
        if (translated.empty() && j.contains("tlyric") && j["tlyric"].is_object()) translated = jsonStr(j["tlyric"], "lyric");
        if (j.contains("yromalrc") && j["yromalrc"].is_object()) roman = jsonStr(j["yromalrc"], "lyric");
        if (roman.empty() && j.contains("romalrc") && j["romalrc"].is_object()) roman = jsonStr(j["romalrc"], "lyric");
        return jsonInt(j, "code") == 200 || instrumental;
    };

    const auto v1 = call("song/lyric/v1",
                         {{"id", std::to_string(id)},
                          {"cp", "false"},
                          {"lv", "-1"}, {"kv", "-1"}, {"tv", "-1"}, {"rv", "-1"},
                          {"yv", "0"}, {"ytv", "0"}, {"yrv", "0"}},
                         nullptr, cancel);
    if (extract(v1) && (!lrc.empty() || instrumental)) return true;
    if (cancel && cancel->load()) return false;

    const auto j = call("song/lyric",
                        {{"id", std::to_string(id)},
                         {"lv", "-1"}, {"kv", "-1"}, {"tv", "-1"}, {"rv", "-1"}},
                        nullptr, cancel);
    return extract(j);
}

bool NetEaseApi::defaultSearchKeyword(std::string &label, std::string &keyword, const std::atomic<bool> *cancel) {
    label.clear();
    keyword.clear();
    auto j = call("search/defaultkeyword/get", {{"type", "1"}}, nullptr, cancel);
    if (j.contains("data") && j["data"].is_object()) {
        label = jsonStr(j["data"], "showKeyword");
        keyword = jsonStr(j["data"], "realkeyword");
        if (label.empty()) label = keyword;
        if (keyword.empty()) keyword = label;
    }
    return !label.empty();
}

bool NetEaseApi::searchSongs(const std::string &keyword, int limit, int offset,
                             std::vector<Song> &out, int &total,
                             const std::atomic<bool> *cancel) {
    out.clear();
    total = 0;
    if (keyword.empty()) return false;
    limit = std::clamp(limit, 1, 100);
    offset = std::max(0, offset);

    auto j = call("cloudsearch/pc", nlohmann::json(),
                  {{"s", keyword}, {"type", "1"},
                   {"limit", std::to_string(limit)},
                   {"offset", std::to_string(offset)}},
                  cancel);
    if (j.contains("result") && j["result"].is_object()) {
        total = static_cast<int>(std::clamp(jsonInt(j["result"], "songCount"), 0LL, static_cast<long long>(INT_MAX)));
        if (j["result"].contains("songs") && j["result"]["songs"].is_array()) {
            for (const auto &item : j["result"]["songs"]) appendSong(out, item);
        }
    }
    return jsonInt(j, "code") == 200 || !out.empty();
}

bool NetEaseApi::searchArtists(const std::string &keyword, int limit, int offset,
                               std::vector<Artist> &out, int &total,
                               const std::atomic<bool> *cancel) {
    out.clear();
    total = 0;
    if (keyword.empty()) return false;
    limit = std::clamp(limit, 1, 60);
    offset = std::max(0, offset);

    auto j = call("cloudsearch/pc", nlohmann::json(),
                  {{"s", keyword}, {"type", "100"},
                   {"limit", std::to_string(limit)},
                   {"offset", std::to_string(offset)}},
                  cancel);
    if (jsonInt(j, "code") != 200 && !(cancel && *cancel)) {
        j = call("search/get/web", nlohmann::json(),
                 {{"s", keyword}, {"type", "100"},
                  {"limit", std::to_string(limit)},
                  {"offset", std::to_string(offset)}},
                 cancel);
    }
    if (!j.contains("result") || !j["result"].is_object()) return jsonInt(j, "code") == 200;
    total = static_cast<int>(std::clamp(jsonInt(j["result"], "artistCount"), 0LL, static_cast<long long>(INT_MAX)));
    if (j["result"].contains("artists") && j["result"]["artists"].is_array()) {
        for (const auto &item : j["result"]["artists"]) {
            if (!item.is_object()) continue;
            Artist a;
            a.id = jsonId(item, "id");
            a.name = jsonStr(item, "name");
            a.avatar = trimUrl(jsonStr(item, "picUrl"));
            if (a.avatar.empty()) a.avatar = trimUrl(jsonStr(item, "img1v1Url"));
            a.track_count = static_cast<int>(jsonInt(item, "musicSize"));
            a.album_count = static_cast<int>(jsonInt(item, "albumSize"));
            if (item.contains("alias") && item["alias"].is_array()) {
                for (const auto &al : item["alias"]) {
                    if (!al.is_string()) continue;
                    const auto s = al.get<std::string>();
                    if (s.empty()) continue;
                    if (!a.alias.empty()) a.alias += " / ";
                    a.alias += s;
                }
            }
            if (a.id != 0) out.push_back(std::move(a));
        }
    }
    return jsonInt(j, "code") == 200 || !out.empty();
}

bool NetEaseApi::searchPlaylists(const std::string &keyword, int limit, int offset,
                                 std::vector<Playlist> &out, int &total,
                                 const std::atomic<bool> *cancel) {
    out.clear();
    total = 0;
    if (keyword.empty()) return false;
    limit = std::clamp(limit, 1, 60);
    offset = std::max(0, offset);

    auto j = call("cloudsearch/pc", nlohmann::json(),
                  {{"s", keyword}, {"type", "1000"},
                   {"limit", std::to_string(limit)},
                   {"offset", std::to_string(offset)}},
                  cancel);
    if (!j.contains("result") || !j["result"].is_object()) return jsonInt(j, "code") == 200;
    total = static_cast<int>(std::clamp(jsonInt(j["result"], "playlistCount"), 0LL, static_cast<long long>(INT_MAX)));
    if (j["result"].contains("playlists") && j["result"]["playlists"].is_array()) {
        parsePlaylistArray(j["result"]["playlists"], out, false);
    }
    return jsonInt(j, "code") == 200 || !out.empty();
}

bool NetEaseApi::likedSongIds(std::vector<uint64_t> &out, const std::atomic<bool> *cancel) {
    out.clear();
    if (!loggedIn()) return false;
    auto j = call("song/like/get", nullptr, nullptr, cancel);
    if (static_cast<int>(jsonInt(j, "code", -1)) != 200) return false;
    if (!j.contains("ids") || !j["ids"].is_array()) return false;
    for (const auto &item : j["ids"]) {
        uint64_t id = 0;
        if (item.is_number_unsigned()) id = item.get<uint64_t>();
        else if (item.is_number_integer()) {
            const auto v = item.get<int64_t>();
            if (v > 0) id = static_cast<uint64_t>(v);
        }
        if (id != 0) out.push_back(id);
    }
    return true;
}

bool NetEaseApi::likeSong(uint64_t id, bool like, const std::atomic<bool> *cancel) {
    if (!loggedIn()) return false;
    auto j = call("song/like",
                  {{"trackId", std::to_string(id)}, {"like", like ? "true" : "false"}},
                  nullptr, cancel);
    return static_cast<int>(jsonInt(j, "code")) == 200;
}

bool NetEaseApi::albumSongs(uint64_t album_id, std::vector<Song> &out, std::string &name,
                            std::string &cover, const std::atomic<bool> *cancel) {
    auto j = call("v1/album/" + std::to_string(album_id), nlohmann::json(), nullptr, cancel);
    out.clear();
    name.clear();
    cover.clear();
    if (!j.contains("album") || !j["album"].is_object()) return false;

    const auto &al = j["album"];
    name = jsonStr(al, "name");
    cover = trimUrl(jsonStr(al, "picUrl"));

    if (j.contains("songs") && j["songs"].is_array()) {
        for (const auto &item : j["songs"]) {
            Song s = parseSong(item);
            if (s.album.empty()) s.album = name;
            if (s.cover_url.empty()) s.cover_url = cover;
            if (s.id != 0) out.push_back(std::move(s));
        }
    }
    if (cover.empty() && !out.empty()) cover = out.front().cover_url;
    return !out.empty();
}

bool NetEaseApi::artistHotSongs(uint64_t artist_id, std::vector<Song> &out, std::string &name,
                                std::string *cover, const std::atomic<bool> *cancel) {
    out.clear();
    name.clear();
    if (cover) cover->clear();

    auto top = call("artist/top/song", {{"id", std::to_string(artist_id)}, {"limit", "50"}}, nullptr, cancel);
    if (top.contains("songs") && top["songs"].is_array()) {
        for (const auto &item : top["songs"]) appendSong(out, item);
        if (!out.empty()) {
            auto det = call("tv-artist-page/artistdetail", {{"artistId", std::to_string(artist_id)}}, nullptr, cancel);
            if (det.contains("data") && det["data"].is_object() &&
                det["data"].contains("artistDetail") && det["data"]["artistDetail"].is_object()) {
                name = jsonStr(det["data"]["artistDetail"], "name");
                if (cover) *cover = trimUrl(jsonStr(det["data"]["artistDetail"], "cover"));
            }
            if (cover && cover->empty()) *cover = out.front().cover_url;
            return true;
        }
    }
    if (cancel && cancel->load()) return false;

    auto j = call("v1/artist/" + std::to_string(artist_id), nlohmann::json(), nullptr, cancel);
    if (j.contains("artist") && j["artist"].is_object()) {
        name = jsonStr(j["artist"], "name");
        if (cover) *cover = trimUrl(jsonStr(j["artist"], "picUrl"));
    }
    if (j.contains("hotSongs") && j["hotSongs"].is_array()) {
        for (const auto &item : j["hotSongs"]) appendSong(out, item);
    }
    if (cover && cover->empty() && !out.empty()) *cover = out.front().cover_url;
    return !out.empty();
}

bool NetEaseApi::followedArtists(std::vector<Artist> &out, std::string &error,
                                 const std::atomic<bool> *cancel) {
    out.clear();
    error.clear();
    if (!loggedIn()) {
        error = "登录后可查看关注的歌手";
        return false;
    }
    auto parse = [&](const nlohmann::json &arr, bool records) {
        std::set<uint64_t> seen;
        for (const auto &item : arr) {
        if (!item.is_object()) continue;
        const nlohmann::json *src = &item;
        if (item.contains("artistInfo") && item["artistInfo"].is_object()) src = &item["artistInfo"];
        else if (item.contains("artist") && item["artist"].is_object()) src = &item["artist"];
        else if (records) continue;
        Artist a;
        a.id = jsonId(*src, "id");
        if (!a.id) a.id = jsonId(*src, "artistId");
        a.name = jsonStr(*src, "name");
        if (a.name.empty()) a.name = jsonStr(*src, "artistName");
        a.avatar = trimUrl(jsonStr(*src, "picUrl"));
        if (a.avatar.empty()) a.avatar = trimUrl(jsonStr(*src, "img1v1Url"));
        if (a.avatar.empty()) a.avatar = trimUrl(jsonStr(*src, "avatarUrl"));
        a.track_count = static_cast<int>(jsonInt(*src, "musicSize"));
        a.album_count = static_cast<int>(jsonInt(*src, "albumSize"));
        if (a.id != 0 && !a.name.empty() && seen.insert(a.id).second) out.push_back(std::move(a));
        }
        return arr.empty() || !out.empty();
    };
    const auto mixed = call("user/follow/users/mixed/get/v2", nlohmann::json(),
        {{"page", R"({"cursor":"","more":true,"size":50,"total":0})"}, {"scene", "1"}, {"sortType", "0"}}, cancel);
    if (jsonInt(mixed, "code", -1) == 200 && mixed.contains("data") && mixed["data"].is_object()) {
        const auto &data = mixed["data"];
        for (const char *key : {"records", "artists", "list"}) {
            const auto arr = data.find(key);
            if (arr != data.end() && arr->is_array() && parse(*arr, std::string_view(key) == "records")) return true;
        }
    }
    if (cancel && cancel->load()) return false;
    const auto classic = call("artist/sublist", {{"limit", "100"}, {"offset", "0"}}, nullptr, cancel);
    const auto code = jsonInt(classic, "code", -1);
    if (code == 200 && classic.contains("data") && classic["data"].is_array() && parse(classic["data"], false))
        return true;
    if (cancel && cancel->load()) return false;
    error = code == 200 ? "关注歌手列表格式异常" : code < 0 ? "关注歌手暂不可用，请检查网络" :
        "关注歌手暂不可用（code " + std::to_string(code) + "）";
    return false;
}

bool NetEaseApi::collectedAlbums(std::vector<Playlist> &out, std::string &error,
                                 const std::atomic<bool> *cancel) {
    out.clear();
    error.clear();
    if (!loggedIn()) {
        error = "登录后可查看收藏的专辑";
        return false;
    }
    auto j = call("album/sublist", nlohmann::json(), {{"limit", "100"}, {"offset", "0"}}, cancel);
    int code = static_cast<int>(jsonInt(j, "code", -1));
    if (code != 200) {
        error = "收藏专辑暂不可用（code " + std::to_string(code) + "）";
        return false;
    }
    const nlohmann::json *arr = nullptr;
    if (j.contains("data") && j["data"].is_array()) arr = &j["data"];
    else if (j.contains("albums") && j["albums"].is_array()) arr = &j["albums"];
    if (arr) parsePlaylistArray(*arr, out, true);
    return true;
}

bool NetEaseApi::subscribedVoices(std::vector<Playlist> &out, std::string &error,
                                  const std::atomic<bool> *cancel) {
    out.clear();
    error.clear();
    if (!loggedIn()) {
        error = "登录后可查看收藏的播单";
        return false;
    }
    auto j = call("social/my/subscribed/voicelist/v1", {{"limit", "100"}}, nullptr, cancel);
    int code = static_cast<int>(jsonInt(j, "code", -1));
    if (code != 200) {
        error = "收藏播单暂不可用（code " + std::to_string(code) + "）";
        return false;
    }
    const nlohmann::json *arr = nullptr;
    if (j.contains("data") && j["data"].is_array()) arr = &j["data"];
    else if (j.contains("data") && j["data"].is_object()) {
        for (const char *key : {"data", "list", "voiceLists"}) {
            const auto found = j["data"].find(key);
            if (found != j["data"].end() && found->is_array()) {
                arr = &*found;
                break;
            }
        }
    }
    if (arr) parsePlaylistArray(*arr, out, true);
    return true;
}

} // namespace ntv
