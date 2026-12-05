#include "app.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <limits>
#include <string_view>

#include "util.hpp"

namespace ntv {
namespace {

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

bool startsWith(std::string_view text, std::string_view prefix) {
    return text.substr(0, prefix.size()) == prefix;
}

std::string decodedRoute(std::string_view url) {
    std::string decoded;
    decoded.reserve(url.size());
    for (size_t i = 0; i < url.size(); ++i) {
        if (url[i] != '%') {
            decoded += url[i];
            continue;
        }
        if (i + 2 >= url.size()) return {};
        unsigned byte = 0;
        const char *end = url.data() + i + 3;
        const auto value = std::from_chars(url.data() + i + 1, end, byte, 16);
        if (value.ec != std::errc{} || value.ptr != end || byte <= 32 || byte == 127) return {};
        decoded += static_cast<char>(byte);
        i += 2;
    }
    return decoded;
}

std::string lowerCase(std::string text) {
    for (auto &ch : text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return text;
}

uint64_t routeId(const HomeCard &card, std::initializer_list<const char *> keys) {
    const auto decoded = lowerCase(decodedRoute(card.target));
    if (!startsWith(decoded, "nmcloudmusictv://ng/")) return card.id;
    const auto url = decoded.substr(0, decoded.find('#'));
    for (const auto *key : keys) {
        const auto id = NetEaseApi::queryParamU64(url, lowerCase(key));
        if (id) return id;
    }
    const auto path = std::string_view(url).substr(0, url.find('?'));
    const auto slash = path.rfind('/');
    if (slash == std::string_view::npos || slash + 1 == path.size()) return card.id;
    uint64_t id = 0;
    const auto parsed = std::from_chars(path.data() + slash + 1, path.data() + path.size(), id);
    return parsed.ec == std::errc{} && parsed.ptr == path.data() + path.size() && id ? id : card.id;
}

std::string failure(const ApiResponse &response, const char *fallback) {
    return response.error.empty() ? fallback : response.error;
}

} // namespace

void App::requestHomeBlocks(bool load_more) {
    if (load_more && (home_loading_ || home_next_tokens_.empty())) return;
    ApiTask task;
    task.kind = load_more ? ApiTaskKind::HomeBlocksMore : ApiTaskKind::HomeBlocks;
    if (load_more) {
        task.int_arg = home_cursor_ + 1;
        task.text_arg = home_next_tokens_;
    }
    home_request_ = postAuxTask(std::move(task), load_more || home_failed_ || (!home_loading_ && home_request_ != 0));
    home_loading_ = home_request_ != 0;
    home_failed_ = !home_loading_;
    home_error_ = home_failed_ ? net_error_ : std::string{};
    ++ui_revision_;
}

void App::requestDiscoverCategory(int chip_index, bool refresh) {
    if (chip_index < 0 || chip_index >= static_cast<int>(discover_categories.size())) return;
    const bool same = discover_chip_ == chip_index;
    if (same && refresh && chip_index == 3 && !discover_songs_.empty()) {
        auto &songs = discover_songs_;
        std::rotate(songs.begin(), songs.begin() + std::min<size_t>(12, songs.size() - 1), songs.end());
        ++discover_batch_;
        discover_sel_ = 0;
        home_scroll_.erase({Page::Discover, HomeView::Main});
        ++ui_revision_;
        return;
    }
    discover_chip_ = discover_chip_focus_ = chip_index;
    if (!same || !refresh) {
        discover_batch_ = 1;
        heart_seen_ids_.clear();
        discover_songs_.clear();
        discover_playlists_.clear();
    }
    discover_sel_ = 0;
    home_scroll_.erase({Page::Discover, HomeView::Main});
    discover_error_.clear();
    ApiTask task;
    task.kind = ApiTaskKind::DiscoverCategory;
    task.int_arg = chip_index;
    task.int_arg2 = refresh && same && !discover_songs_.empty() ? discover_batch_ + 1 : 1;
    task.text_arg = discover_categories[chip_index];
    task.id_list = heart_seen_ids_;
    discover_loading_ = postBrowseTask(std::move(task)) != 0;
    if (!discover_loading_) discover_error_ = net_error_;
    ++ui_revision_;
}

void App::requestMineData() {
    if (!uid_) return;
    ApiTask task;
    task.kind = ApiTaskKind::MineData;
    if (mine_request_) return;
    mine_request_ = postAuxTask(std::move(task));
    if (!mine_request_) mine_error_ = net_error_;
    ++ui_revision_;
}

void App::applyMineData(ApiResponse &res) {
    if (res.ok) {
        playlists_ = std::move(res.playlists);
        if (!created_loaded_) created_.clear();
        if (!collected_loaded_) collected_.clear();
        liked_covers_ = std::move(res.liked_covers);
        liked_playlist_id_ = 0;
        liked_track_count_ = static_cast<int>(liked_ids_.size());
        for (const auto &list : playlists_) {
            if (list.special_type == 5) {
                liked_playlist_id_ = list.id;
                liked_track_count_ = list.track_count;
                if (liked_covers_.empty() && !list.cover_url.empty()) liked_covers_.push_back(list.cover_url);
            } else if (!list.subscribed && !created_loaded_) {
                created_.push_back(list);
            } else if (list.subscribed && !collected_loaded_) {
                collected_.push_back(list);
            }
        }
    }
    mine_loaded_ = res.ok;
    if (home_view_ == HomeView::Main) {
        mine_error_ = res.ok ? std::string{} : failure(res, "我的歌单加载失败");
    }
    if (!res.banners.empty()) mine_banners_ = std::move(res.banners);
    if (!res.background.empty()) profile_bg_url_ = std::move(res.background);
    cloud_recent_loaded_ = true;
    if (res.bool_val && !suppress_cloud_recent_) {
        cloud_recent_ = std::move(res.recent);
        mergeRecent();
    }
    if (!res.daily.empty()) daily_ = std::move(res.daily);
    if (!mine_preview_request_ && (artists_.empty() || albums_.empty() || voices_.empty())) {
        ApiTask task;
        task.kind = ApiTaskKind::MinePreview;
        mine_preview_request_ = postAuxTask(std::move(task));
    }
    ++ui_revision_;
}

void App::requestMineSubView(HomeView view) {
    if (!uid_) { startLogin(); return; }
    if (view == HomeView::Main) return;
    ApiTask task;
    switch (view) {
    case HomeView::Playlists: task.kind = mine_section_ == 0 ? ApiTaskKind::MineCreated : ApiTaskKind::MineCollected; break;
    case HomeView::Artists: task.kind = ApiTaskKind::MineArtists; break;
    case HomeView::Albums: task.kind = ApiTaskKind::MineAlbums; break;
    case HomeView::Voices: task.kind = ApiTaskKind::MineVoices; break;
    case HomeView::Main: return;
    }
    mine_error_.clear();
    mine_loading_ = postBrowseTask(std::move(task)) != 0;
    if (!mine_loading_) mine_error_ = net_error_;
    ++ui_revision_;
}

void App::selectMineSection(int section, bool force) {
    if (section == mine_section_ && !force) return;
    cancelBrowseTasks();
    mine_section_ = section;
    sub_playlist_sel_ = 0;
    home_scroll_.erase({Page::Mine, HomeView::Playlists});
    mine_error_.clear();
    if (force || (section == 0 ? !created_loaded_ : !collected_loaded_)) requestMineSubView(HomeView::Playlists);
    ++ui_revision_;
}

void App::refreshBrowsePage() {
    if (page_ == Page::Recommend) {
        if (api_.loggedIn() && !uid_) requestBootstrap();
        else requestHomeBlocks();
    } else if (page_ == Page::Discover) {
        requestDiscoverCategory(discover_chip_, true);
    } else if (page_ == Page::Mine) {
        if (!uid_) toast("登录后可同步账号内容");
        else if (home_view_ == HomeView::Main) requestMineData();
        else requestMineSubView(home_view_);
    } else if (!search_keyword_.empty()) {
        runSearch(search_keyword_, search_tab_, search_offset_);
    } else {
        ApiTask task;
        task.kind = ApiTaskKind::SearchDefault;
        postAuxTask(std::move(task));
    }
}

void App::routeHomeCard(const HomeBlock &block, int card_idx) {
    if (card_idx < 0 || card_idx >= static_cast<int>(block.cards.size())) return;
    const auto &card = block.cards[card_idx];
    if (card.kind == CardKind::Resume) { resumePlayback(); return; }
    const auto target = lowerCase(decodedRoute(card.target));
    constexpr std::string_view scheme = "nmcloudmusictv://ng/";
    const bool internal = startsWith(target, scheme);
    const auto path = internal ? std::string_view(target).substr(scheme.size()).substr(
        0, target.find_first_of("?#", scheme.size()) - scheme.size()) : std::string_view{};
    const auto type = lowerCase(card.resourceType);
    if (block.showType == "VIDEO" || type == "mv" || type == "mlog" || type == "video" ||
        path == "videoplayer" || path == "video/square" || startsWith(path, "mv/")) {
        toast("Switch 端暂不支持视频播放");
    } else if (!card.target.empty() && !internal && (!card.id || type == "router" || type == "dragon_ball")) {
        toast("该链接无法在 Switch 上打开");
    } else if (path == "daily/recommend" || (path == "player" && contains(target, "needdailyrecommend=true")) ||
               type == "dailysongs" || type == "daily_recommend" || card.title == "每日推荐") {
        openDailyAsync();
    } else if (path == "private/fm" || card.title == "私人 FM" || card.title == "私人漫游") {
        if (!uid_) startLogin();
        else openDetailAsync(ApiTaskKind::OpenFm, 0, "私人 FM", card.cover);
    } else if (path == "play/similarfm" || path == "heart/beat" || card.title == "心动模式") {
        switchPage(Page::Discover);
        requestDiscoverCategory(1);
    } else if (path == "tvrankinglistactivity" || path == "toplist" || card.title == "排行榜") {
        switchPage(Page::Discover);
        requestDiscoverCategory(2);
    } else if (path == "tvplaylistsquareactivity") {
        switchPage(Page::Discover);
        requestDiscoverCategory(0);
    } else if (path == "tvloginactivity") {
        if (!uid_) startLogin();
    } else if (card.kind == CardKind::Radio || type == "voicelist" || type == "radio" || type == "podcast_radio" ||
               type == "podcast_voice" || path == "v6/dj/program/byradio" || path == "tvpodcastdetailactivity") {
        openRadioAsync(routeId(card, {"PODCAST_ID", "RADIO_ID", "VOICELIST_ID", "radioId", "id"}), card.title, card.cover);
    } else if (card.kind == CardKind::Album || type == "album" || path == "playlist/albumplaylistactivity" ||
               startsWith(path, "v1/album/") || startsWith(path, "album/")) {
        openAlbumAsync(routeId(card, {"ALBUM_ID", "albumId", "LIST_ID", "id"}), card.title, card.cover);
    } else if (card.kind == CardKind::Artist || type == "artist" || path == "tvartistdetailactivity" ||
               startsWith(path, "artist/")) {
        openArtistAsync(routeId(card, {"ARTIST_ID", "artistId", "id"}), card.title, card.cover);
    } else if (card.kind == CardKind::Playlist || type == "playlist" || type == "toplist" ||
               path == "playlist/detail" || startsWith(path, "toplist/")) {
        openPlaylistAsync(routeId(card, {"LIST_ID", "listId", "id"}), card.title, card.cover);
    } else if (card.kind == CardKind::Song || type == "song" || type == "music" ||
               path == "player" || path == "song/detail") {
        std::vector<Song> queue;
        int selected = -1;
        const int begin = block.showType == "MUSIC" ? 0 : card_idx;
        const int end = block.showType == "MUSIC" ? static_cast<int>(block.cards.size()) : card_idx + 1;
        for (int i = begin; i < end; ++i) {
            const auto &item = block.cards[i];
            const auto id = routeId(item, {"SONG_ID", "songId", "id"});
            if (!id || (i != card_idx && item.kind != CardKind::Song)) continue;
            if (i == card_idx) selected = static_cast<int>(queue.size());
            queue.push_back({id, item.title, item.subtitle, {}, item.cover, item.duration_ms});
        }
        if (selected >= 0) playSong(queue, selected);
        else toast("歌曲信息不完整");
    } else if (card.kind == CardKind::Video) {
        toast("Switch 端暂不支持视频播放");
    } else {
        toast("该入口暂不可用");
    }
}

void App::routeBanner(const BannerItem &banner) {
    HomeCard card;
    card.id = banner.resource_id;
    card.resourceType = banner.resource_type;
    card.title = banner.title;
    card.subtitle = banner.subtitle;
    card.cover = banner.pic_url;
    card.target = banner.target_url;
    routeHomeCard({{}, "BANNER", {}, {std::move(card)}}, 0);
}

void App::openPlaylistAsync(uint64_t id, const std::string &title, const std::string &cover) {
    openDetailAsync(ApiTaskKind::OpenPlaylist, id, title, cover);
}

void App::openDailyAsync() {
    if (!uid_) { startLogin(); return; }
    if (!daily_.empty()) { showTracks(daily_, "每日推荐", {}, "每日推荐"); return; }
    openDetailAsync(ApiTaskKind::OpenDaily, 0, "每日推荐", {});
}

void App::openAlbumAsync(uint64_t id, const std::string &title, const std::string &cover) {
    openDetailAsync(ApiTaskKind::OpenAlbum, id, title, cover);
}

void App::openArtistAsync(uint64_t id, const std::string &title, const std::string &cover) {
    openDetailAsync(ApiTaskKind::OpenArtist, id, title, cover);
}

void App::openRadioAsync(uint64_t id, const std::string &title, const std::string &cover) {
    openDetailAsync(ApiTaskKind::OpenRadio, id, title, cover);
}

void App::openDetailAsync(ApiTaskKind kind, uint64_t id, const std::string &title, const std::string &cover) {
    if (!id && kind != ApiTaskKind::OpenDaily && kind != ApiTaskKind::OpenFm) {
        toast("内容信息不完整");
        return;
    }
    ApiTask task;
    task.kind = kind;
    task.target_id = id;
    task.text_arg = title;
    task.cover = cover;
    detail_request_ = postBrowseTask(std::move(task));
    toast(detail_request_ ? "正在加载曲目…" : net_error_);
}

void App::openRecentTracks() {
    if (!uid_ || suppress_cloud_recent_ || cloud_recent_loaded_) {
        showTracks(recent_, "最近播放", {}, "播放记录");
        return;
    }
    ApiTask task;
    task.kind = ApiTaskKind::OpenRecent;
    detail_request_ = postBrowseTask(std::move(task));
    if (detail_request_) toast("正在同步最近播放…");
    else showTracks(recent_, "最近播放", {}, "播放记录");
}

void App::showTracks(std::vector<Song> songs, std::string title, std::string cover, std::string kind_label) {
    if (cover.empty() && !songs.empty()) cover = songs.front().cover_url;
    tracks_ = std::move(songs);
    tracks_title_ = title.empty() ? kind_label : std::move(title);
    tracks_cover_ = std::move(cover);
    tracks_kind_label_ = std::move(kind_label);
    track_sel_ = 0;
    play_all_focused_ = !tracks_.empty();
    ++track_revision_;
    enter(Screen::Playlist);
}

void App::startSearchKeyboard() {
    cancelTouch();
    SwkbdConfig config;
    if (R_FAILED(swkbdCreate(&config, 0))) { toast("无法打开键盘"); return; }
    swkbdConfigMakePresetDefault(&config);
    swkbdConfigSetGuideText(&config, search_default_kw_.empty() ? "搜索单曲、歌手或歌单" : search_default_kw_.c_str());
    if (!search_keyword_.empty()) swkbdConfigSetInitialText(&config, search_keyword_.c_str());
    char input[256] = {};
    const Result result = swkbdShow(&config, input, sizeof(input));
    swkbdClose(&config);
    cancelTouch();
    if (R_FAILED(result)) return;
    runSearch(input, search_tab_, 0);
}

void App::runSearch(const std::string &keyword, SearchTab tab, int offset) {
    const auto first = keyword.find_first_not_of(" \t\r\n");
    const auto last = keyword.find_last_not_of(" \t\r\n");
    std::string clean = first == std::string::npos ? std::string{} : keyword.substr(first, last - first + 1);
    search_tab_ = tab;
    if (!clean.empty() && clean != search_keyword_) storage::pushSearchHistory(search_history_, clean);
    search_keyword_ = std::move(clean);
    search_offset_ = std::clamp(offset, 0, search_offset_limit - search_page_size);
    search_sel_ = 0;
    search_total_ = 0;
    search_completed_ = false;
    search_error_.clear();
    search_songs_.clear();
    search_artists_.clear();
    search_playlists_.clear();
    home_scroll_.erase({Page::Search, HomeView::Main});
    if (search_keyword_.empty()) {
        cancelBrowseTasks();
        search_zone_ = search_top_idx_ = 0;
    } else {
        ApiTask task;
        task.kind = ApiTaskKind::SearchQuery;
        task.int_arg = search_offset_;
        task.int_arg2 = static_cast<int>(tab);
        task.text_arg = search_keyword_;
        search_loading_ = postBrowseTask(std::move(task)) != 0;
        if (!search_loading_) search_error_ = net_error_;
    }
    ++ui_revision_;
}

void App::setSearchTab(SearchTab tab) {
    if (search_tab_ != tab || (!search_loading_ && !search_error_.empty())) runSearch(search_keyword_, tab, 0);
}

const std::vector<Playlist> &App::mineSectionPlaylists() const {
    return mine_section_ == 0 ? created_ : collected_;
}

const layout::Grid &App::activeSubGrid() const {
    return home_view_ == HomeView::Artists ? layout::artist_grid : layout::sub_cover_grid;
}

int App::subGridCount() const {
    switch (home_view_) {
    case HomeView::Playlists: return static_cast<int>(mineSectionPlaylists().size());
    case HomeView::Artists: return static_cast<int>(artists_.size());
    case HomeView::Albums: return static_cast<int>(albums_.size());
    case HomeView::Voices: return static_cast<int>(voices_.size());
    case HomeView::Main: return 0;
    }
    return 0;
}

int &App::subGridSel() {
    switch (home_view_) {
    case HomeView::Artists: return sub_artist_sel_;
    case HomeView::Albums: return sub_album_sel_;
    case HomeView::Voices: return sub_voice_sel_;
    default: return sub_playlist_sel_;
    }
}

std::string App::recommendHeroCover() const {
    for (const auto &block : home_blocks_) {
        if (block.showType != "BANNER" && block.showType != "BIG_CARD") continue;
        for (const auto &card : block.cards)
            if (card.title == "每日推荐" && !card.cover.empty()) return card.cover;
        for (const auto &card : block.cards) if (!card.cover.empty()) return card.cover;
    }
    for (const auto &block : home_blocks_) {
        if (block.showType == "GREETING" || block.showType == "ENTRY") continue;
        for (const auto &card : block.cards) if (!card.cover.empty()) return card.cover;
    }
    return daily_.empty() ? std::string{} : daily_.front().cover_url;
}

void App::handleApiResponse(ApiResponse &&res) {
    using Kind = ApiTaskKind;
    switch (res.kind) {
    case Kind::AccountBootstrap: {
        bootstrap_pending_ = false;
        if (res.ok) {
            uid_ = res.target_id;
            api_.setUid(uid_);
            nickname_ = std::move(res.text);
            avatar_url_ = std::move(res.text2);
            vip_text_ = std::move(res.text3);
            liked_ids_ = {res.ids.begin(), res.ids.end()};
            liked_ids_loaded_ = res.bool_val;
            liked_track_count_ = static_cast<int>(liked_ids_.size());
            if (screen_ == Screen::Home && page_ == Page::Mine && home_view_ != HomeView::Main) {
                requestMineSubView(home_view_);
            } else if (screen_ == Screen::Home && page_ == Page::Discover && discover_chip_ == 1) {
                requestDiscoverCategory(1);
            }
        } else if (res.error.empty()) {
            api_.clearSession();
            toast("会话已失效，可重新扫码登录");
        } else {
            toast("账号校验暂不可用，继续匿名浏览");
        }
        if (res.ok) {
            requestHomeBlocks();
            requestMineData();
        }
        break;
    }
    case Kind::Logout: break;
    case Kind::QrCreate:
        qr_creating_ = false;
        if (!res.ok) { qr_error_ = failure(res, "获取二维码失败，请重试"); break; }
        qr_key_ = std::move(res.text);
        if (!updateQrMatrix("https://music.163.com/st/platform/scanlogin?codekey=" + urlEncode(qr_key_) +
                            "&hdw_deviceid=" + urlEncode(api_.deviceId()) +
                            "&hdw_device=switch&hdw_brand=official&hdw_model=NintendoSwitch&hdw_ip=&hdw_token=")) {
            qr_key_.clear();
            qr_error_ = "二维码生成失败，请重试";
            break;
        }
        qr_code_ = 801;
        next_qr_poll_ = clockSeconds() + 2;
        break;
    case Kind::QrPoll:
        qr_poll_in_flight_ = false;
        qr_code_ = res.ok ? res.int_val : -1;
        if (!res.ok) {
            qr_error_ = failure(res, "连接失败，请检查网络");
            qr_retry_count_ = std::min(4U, qr_retry_count_ + 1);
            next_qr_poll_ = clockSeconds() + (1U << qr_retry_count_);
            break;
        }
        qr_error_.clear();
        qr_retry_count_ = 0;
        next_qr_poll_ = clockSeconds() + 2;
        if (qr_code_ == 800 || qr_code_ == 803) {
            qr_key_.clear();
            updateQrMatrix({});
        }
        if (qr_code_ == 803) {
            invalidateSession();
            api_.setMusicU(res.text);
            goBack();
            if (screen_ == Screen::Player && playing_id_) loadLyrics(playing_id_);
            requestBootstrap();
            toast("扫码确认成功，正在同步账号");
        }
        break;
    case Kind::HomeBlocks:
    case Kind::HomeBlocksMore: {
        if (res.serial != home_request_) break;
        home_loading_ = false;
        home_failed_ = !res.ok;
        home_error_ = res.ok ? std::string{} : failure(res, "推荐内容加载失败，请重试");
        const bool more = res.kind == Kind::HomeBlocksMore;
        if (res.ok) {
            if (!more) {
                home_blocks_.resize(1);
                rec_card_.assign(1, 0);
                rec_block_ = home_cursor_ = 0;
                rec_load_more_focused_ = false;
                home_scroll_.erase({Page::Recommend, HomeView::Main});
                recommend_scroll_.clear();
            } else {
                ++home_cursor_;
                if (rec_load_more_focused_ && !res.blocks.empty()) rec_block_ = static_cast<int>(home_blocks_.size());
                rec_load_more_focused_ = false;
            }
            for (auto &block : res.blocks) home_blocks_.push_back(std::move(block));
            rec_card_.resize(home_blocks_.size());
            home_next_tokens_ = more && home_next_tokens_ == res.text ? std::string{} : std::move(res.text);
        }
        ++ui_revision_;
        break;
    }
    case Kind::DiscoverCategory:
        discover_loading_ = false;
        if (res.ok) {
            discover_playlists_ = std::move(res.playlists);
            discover_songs_ = std::move(res.songs);
            discover_batch_ = res.int_val2;
            if (res.int_val == 1) {
                for (const auto &song : discover_songs_) heart_seen_ids_.push_back(song.id);
                if (heart_seen_ids_.size() > 40) heart_seen_ids_.erase(heart_seen_ids_.begin(), heart_seen_ids_.end() - 40);
            }
        } else {
            discover_error_ = failure(res, res.int_val == 1 && !uid_ ? "登录后可获取心动推荐" : "暂时没有可加载的内容");
        }
        ++ui_revision_;
        break;
    case Kind::MineData:
        if (res.serial == mine_request_) { mine_request_ = 0; applyMineData(res); }
        break;
    case Kind::MinePreview:
        if (res.serial != mine_preview_request_) break;
        mine_preview_request_ = 0;
        if (res.ok && artists_.empty()) artists_ = std::move(res.artists);
        if (res.bool_val && albums_.empty()) albums_ = std::move(res.playlists);
        if (res.int_val && voices_.empty()) voices_ = std::move(res.playlists2);
        ++ui_revision_;
        break;
    case Kind::MineCreated:
    case Kind::MineCollected:
    case Kind::MineArtists:
    case Kind::MineAlbums:
    case Kind::MineVoices:
        mine_loading_ = false;
        mine_error_ = res.ok ? std::string{} : failure(res, "加载失败，按 + 重试");
        if (res.ok) {
            if (res.kind == Kind::MineCreated) {
                created_ = std::move(res.playlists);
                created_.erase(std::remove_if(created_.begin(), created_.end(), [](const Playlist &list) {
                    return list.special_type == 5;
                }), created_.end());
                created_loaded_ = true;
            } else if (res.kind == Kind::MineCollected) { collected_ = std::move(res.playlists); collected_loaded_ = true; }
            else if (res.kind == Kind::MineArtists) artists_ = std::move(res.artists);
            else if (res.kind == Kind::MineAlbums) albums_ = std::move(res.playlists);
            else voices_ = std::move(res.playlists);
        }
        ++ui_revision_;
        break;
    case Kind::OpenPlaylist:
    case Kind::OpenDaily:
    case Kind::OpenAlbum:
    case Kind::OpenArtist:
    case Kind::OpenRadio:
    case Kind::OpenFm:
        detail_request_ = 0;
        if (!res.ok) { toast(failure(res, "暂无可播放曲目")); break; }
        if (res.kind == Kind::OpenDaily) daily_ = res.songs;
        if (res.kind == Kind::OpenPlaylist && res.target_id == liked_playlist_id_) {
            liked_covers_.clear();
            for (const auto &song : res.songs) {
                if (!song.cover_url.empty() && std::find(liked_covers_.begin(), liked_covers_.end(), song.cover_url) == liked_covers_.end()) {
                    liked_covers_.push_back(song.cover_url);
                    if (liked_covers_.size() == 2) break;
                }
            }
        }
        toast({});
        showTracks(std::move(res.songs), std::move(res.text), std::move(res.text2), std::move(res.text3));
        break;
    case Kind::OpenRecent:
        detail_request_ = 0;
        cloud_recent_loaded_ = res.ok;
        if (res.ok && !suppress_cloud_recent_) { cloud_recent_ = std::move(res.songs); mergeRecent(); }
        toast({});
        showTracks(recent_, "最近播放", {}, "播放记录");
        break;
    case Kind::SearchDefault:
        if (res.ok) {
            search_default_kw_ = std::move(res.text);
            search_default_query_ = std::move(res.text2);
            ++ui_revision_;
        }
        break;
    case Kind::SearchQuery:
        search_loading_ = false;
        search_completed_ = res.ok;
        search_error_ = res.ok ? std::string{} : failure(res, "搜索失败，按 + 重试");
        search_total_ = std::max(0, res.int_val2);
        search_songs_ = std::move(res.songs);
        search_artists_ = std::move(res.artists);
        search_playlists_ = std::move(res.playlists);
        if (search_top_idx_ == 4 && search_offset_ == 0) search_top_idx_ = static_cast<int>(search_tab_) + 1;
        if (search_top_idx_ == 5 && search_offset_ + search_page_size >= std::min(search_total_, search_offset_limit)) {
            search_top_idx_ = search_offset_ > 0 ? 4 : static_cast<int>(search_tab_) + 1;
        }
        ++ui_revision_;
        break;
    case Kind::ResolvePlayUrl: {
        serial_play_pending_ = false;
        if (!res.ok) { toast(failure(res, "歌曲暂不可播放")); break; }
        const int index = res.int_val2;
        const bool replace_queue = !res.queue_payload.empty();
        const auto &queue = replace_queue ? res.queue_payload : play_queue_;
        if (index < 0 || index >= static_cast<int>(queue.size()) || queue[index].id != res.target_id) break;
        tickResumeSave(true);
        if (replace_queue) {
            play_queue_ = std::move(res.queue_payload);
            heartbeat_first_ = -1;
            ++queue_revision_;
        }
        playing_index_ = index;
        if (!queue_drawer_open_ || replace_queue) queue_sel_ = index;
        const auto &song = play_queue_[index];
        playing_id_ = song.id;
        cover_url_ = song.cover_url;
        active_quality_ = res.int_val;
        starting_quality_refresh_ = res.bool_val;
        int start_ms = 0;
        std::from_chars(res.text4.data(), res.text4.data() + res.text4.size(), start_ms);
        player_.play(song.id, res.text, song.name, song.artist, start_ms / 1000.0, false, !res.bool_val);
        last_resume_save_ = clockSeconds();
        keep_resume_during_start_ = start_ms > 0;
        record_play_start_ = true;
        resume_suppressed_ = false;
        auto_next_at_ = clockSeconds() + 0.5;
        last_player_error_.clear();
        disc_angle_ = 0;
        if (screen_ == Screen::Player && lyrics_song_ != song.id) loadLyrics(song.id);
        requestHeartbeat();
        break;
    }
    case Kind::ExtendHeartbeat: {
        if (res.serial != heartbeat_request_ || settings_.play_mode != static_cast<int>(PlayMode::Heartbeat)) break;
        heartbeat_request_ = 0;
        const bool advance = heartbeat_advance_;
        heartbeat_advance_ = false;
        const int first = static_cast<int>(play_queue_.size());
        if (res.ok) {
            std::set<uint64_t> seen;
            for (const auto &song : play_queue_) seen.insert(song.id);
            for (auto &song : res.songs) {
                if (song.id && seen.insert(song.id).second) play_queue_.push_back(std::move(song));
            }
        }
        if (static_cast<int>(play_queue_.size()) == first) {
            if (advance) toast(failure(res, "暂无新的心动歌曲，按 R 重试"));
            break;
        }
        if (heartbeat_first_ < 0) heartbeat_first_ = first;
        ++queue_revision_;
        if (advance && !serial_play_pending_ && playing_index_ + 1 == first) playSong(play_queue_, first);
        break;
    }
    case Kind::SyncLikedIds:
        if (res.ok) {
            liked_ids_ = {res.ids.begin(), res.ids.end()};
            liked_ids_loaded_ = true;
            liked_track_count_ = static_cast<int>(liked_ids_.size());
        }
        break;
    case Kind::ToggleLike:
        pending_likes_.erase(res.target_id);
        if (!res.ok) { toast(failure(res, "喜欢操作失败")); break; }
        if (res.bool_val) liked_ids_.insert(res.target_id);
        else liked_ids_.erase(res.target_id);
        liked_track_count_ = static_cast<int>(liked_ids_.size());
        toast(res.bool_val ? "已加入我喜欢的音乐" : "已取消喜欢");
        break;
    case Kind::ClearAudioCache:
        audio_cache_clearing_ = false;
        toast(res.ok ? "已清除 " + std::to_string(res.int_val) + " 首歌曲缓存" : "歌曲缓存清除失败");
        break;
    }
}

} // namespace ntv
