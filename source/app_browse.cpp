#include "app.hpp"
#include "app_logic.hpp"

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
    if (!res.daily.empty() && !res.daily_date.empty() && res.daily_date == localCalendarDate()) {
        daily_ = std::move(res.daily);
        daily_date_ = std::move(res.daily_date);
    }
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
    mine_more_focused_ = false;
    mine_loading_ = postBrowseTask(std::move(task)) != 0;
    if (!mine_loading_) mine_error_ = net_error_;
    ++ui_revision_;
}

bool App::minePageLoaded() const {
    switch (home_view_) {
    case HomeView::Artists: return followed_artists_page_.loaded;
    case HomeView::Albums: return collected_albums_page_.loaded;
    case HomeView::Voices: return subscribed_voices_page_.loaded;
    default: return subGridCount() != 0;
    }
}

bool App::mineHasMore() const {
    switch (home_view_) {
    case HomeView::Artists: return followed_artists_page_.more;
    case HomeView::Albums: return collected_albums_page_.more;
    case HomeView::Voices: return subscribed_voices_page_.more;
    default: return false;
    }
}

void App::requestMineMore() {
    if (!uid_ || mine_loading_ || !mineHasMore()) return;
    ApiTask task;
    task.bool_arg = true;
    switch (home_view_) {
    case HomeView::Artists:
        task.kind = ApiTaskKind::MineArtists;
        task.cursor = followed_artists_page_.cursor;
        followed_artists_page_.request = postBrowseTask(std::move(task));
        mine_loading_ = followed_artists_page_.request != 0;
        break;
    case HomeView::Albums:
    case HomeView::Voices: {
        const bool albums = home_view_ == HomeView::Albums;
        auto &page = albums ? collected_albums_page_ : subscribed_voices_page_;
        task.kind = albums ? ApiTaskKind::MineAlbums : ApiTaskKind::MineVoices;
        task.int_arg = page.offset;
        page.request = postBrowseTask(std::move(task));
        mine_loading_ = page.request != 0;
        break;
    }
    default: return;
    }
    mine_more_focused_ = true;
    if (!mine_loading_) toast(net_error_);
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
        requestSearchHotChart(true);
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
    if (!daily_.empty() && !daily_date_.empty() && daily_date_ == localCalendarDate()) {
        showTracks(ApiTaskKind::OpenDaily, 0, daily_, "每日推荐", {}, "每日推荐");
        return;
    }
    daily_.clear();
    daily_date_.clear();
    openDetailAsync(ApiTaskKind::OpenDaily, 0, "每日推荐", {});
}

void App::openAlbumAsync(uint64_t id, const std::string &title, const std::string &cover) {
    openDetailAsync(ApiTaskKind::OpenAlbum, id, title, cover);
}

void App::openArtistAsync(uint64_t id, const std::string &title, const std::string &cover) {
    openDetailAsync(ApiTaskKind::OpenArtist, id, title, cover);
}

Song *App::currentSong() {
    if (!playing_id_ || playing_index_ < 0 || playing_index_ >= static_cast<int>(play_queue_.size())) return nullptr;
    auto &song = play_queue_[playing_index_];
    return song.id == playing_id_ ? &song : nullptr;
}

void App::openCurrentArtist() {
    if (screen_ != Screen::Player || pure_mode_ || queue_drawer_open_ ||
        playerModalOpen() || serial_play_pending_ || artist_request_ || detail_request_) return;
    auto *song = currentSong();
    if (!song) return;
    player_artist_focused_ = true;
    player_controls_focused_ = false;
    player_last_input_ = clockSeconds();
    if (!song->artists.empty()) {
        showCurrentArtists(song->artists);
        return;
    }
    ApiTask task;
    task.kind = ApiTaskKind::ResolveSongArtists;
    task.target_id = song->id;
    artist_request_ = postBrowseTask(std::move(task));
    toast(artist_request_ ? "正在查询歌手…" : "暂无歌手信息");
}

void App::showCurrentArtists(const std::vector<SongArtist> &artists) {
    if (artists.empty()) {
        toast("暂无歌手信息");
    } else if (artists.size() == 1) {
        openArtistAsync(artists.front().id, artists.front().name);
    } else {
        toast({});
        cancelTouch();
        view_.slider_drag = false;
        artist_picker_index_ = 0;
        player_last_input_ = clockSeconds();
    }
}

void App::selectCurrentArtist(int index) {
    auto *song = currentSong();
    if (artist_picker_index_ < 0 || !song || index < 0 || index >= static_cast<int>(song->artists.size())) return;
    const auto &artist = song->artists[index];
    goBack();
    openArtistAsync(artist.id, artist.name);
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

void App::openCloudSongs() {
    if (!uid_) { startLogin(); return; }
    ApiTask task;
    task.kind = ApiTaskKind::OpenCloudSongs;
    detail_request_ = postBrowseTask(std::move(task));
    toast(detail_request_ ? "正在加载音乐云盘…" : net_error_);
}

void App::requestMoreTracks() {
    auto &pagination = track_pagination_;
    if (!pagination.page.more || pagination.page.request) return;
    if (detail_kind_ == ApiTaskKind::OpenPlaylist) {
        const auto pending = pending_playlist_edits_.lower_bound({detail_id_, 0});
        if (pending != pending_playlist_edits_.end() && pending->first == detail_id_) {
            toast("正在更新歌单，请稍后重试");
            return;
        }
    }
    ApiTask task;
    task.target_id = detail_id_;
    task.int_arg = pagination.page.offset;
    if (detail_kind_ == ApiTaskKind::OpenPlaylist) {
        const auto begin = static_cast<std::size_t>(task.int_arg);
        if (begin >= pagination.ids.size()) return;
        const auto end = std::min(begin + browse_page_size, pagination.ids.size());
        task.kind = ApiTaskKind::LoadPlaylistSongs;
        task.id_list.assign(pagination.ids.begin() + begin, pagination.ids.begin() + end);
    } else if (detail_kind_ == ApiTaskKind::OpenRadio) {
        task.kind = ApiTaskKind::LoadRadioPrograms;
    } else if (detail_kind_ == ApiTaskKind::OpenCloudSongs) {
        task.kind = ApiTaskKind::LoadCloudSongs;
    } else return;
    pagination.page.request = postBrowseTask(std::move(task));
    pagination.failed = !pagination.page.request;
    if (!pagination.page.request) toast(net_error_);
    ++track_revision_;
}

void App::openRecentTracks() {
    if (!uid_ || suppress_cloud_recent_ || cloud_recent_loaded_) {
        showTracks(ApiTaskKind::OpenRecent, 0, recent_, "最近播放", {}, "播放记录");
        return;
    }
    ApiTask task;
    task.kind = ApiTaskKind::OpenRecent;
    detail_request_ = postBrowseTask(std::move(task));
    if (detail_request_) toast("正在同步最近播放…");
    else showTracks(ApiTaskKind::OpenRecent, 0, recent_, "最近播放", {}, "播放记录");
}

void App::showTracks(ApiTaskKind kind, uint64_t id, std::vector<Song> songs, std::string title,
                     std::string cover, std::string kind_label) {
    if (screen_ == Screen::Playlist || std::find(history_.begin(), history_.end(), Screen::Playlist) != history_.end()) {
        detail_history_.push_back({detail_kind_, detail_id_, std::move(tracks_), std::move(tracks_title_),
            std::move(tracks_cover_), std::move(tracks_kind_label_), track_sel_, detail_focus_,
            compact_control_index_, std::move(detail_playlist_), std::move(artist_detail_), std::move(track_pagination_)});
    }
    detail_kind_ = kind;
    detail_id_ = id;
    detail_playlist_ = {};
    artist_detail_ = {};
    track_pagination_ = {};
    if (cover.empty() && !songs.empty()) cover = songs.front().cover_url;
    tracks_ = std::move(songs);
    tracks_title_ = title.empty() ? kind_label : std::move(title);
    tracks_cover_ = std::move(cover);
    tracks_kind_label_ = std::move(kind_label);
    track_sel_ = 0;
    detail_focus_ = kind == ApiTaskKind::OpenArtist ? DetailFocus::HotSongs : DetailFocus::PlayAll;
    compact_control_index_ = layout::controlIndex(layout::compact_control_order, layout::Control::Play);
    ++track_revision_;
    enter(Screen::Playlist, true);
}

bool App::canSubscribePlaylist() const {
    return detail_kind_ == ApiTaskKind::OpenPlaylist && detail_id_ && detail_id_ != liked_playlist_id_ &&
        (!uid_ || detail_playlist_.creator_id != uid_) &&
        std::none_of(created_.begin(), created_.end(), [&](const Playlist &p) { return p.id == detail_id_; });
}

void App::toggleSubscribeCurrentPlaylist() {
    if (!canSubscribePlaylist() || pending_subscriptions_.count(detail_id_)) return;
    if (!uid_) { startLogin(); return; }
    ApiTask task;
    task.kind = ApiTaskKind::SubscribePlaylist;
    task.target_id = detail_id_;
    task.bool_arg = !detail_playlist_.subscribed;
    task.playlist_payload = detail_playlist_;
    task.playlist_payload.name = tracks_title_;
    task.playlist_payload.cover_url = tracks_cover_;
    if (postAuxTask(std::move(task), true)) pending_subscriptions_.insert(detail_id_);
    else toast(net_error_);
}

bool App::canRemovePlaylistTrack() const {
    if (!uid_ || detail_kind_ != ApiTaskKind::OpenPlaylist || !detail_id_ || detail_id_ == liked_playlist_id_ ||
        detail_playlist_.special_type != 0) return false;
    return detail_playlist_.creator_id == uid_ ||
        std::any_of(created_.begin(), created_.end(), [&](const Playlist &p) { return p.id == detail_id_ && !p.special_type; });
}

void App::removeSelectedTrackFromPlaylist() {
    if (!canRemovePlaylistTrack() || track_sel_ < 0 || track_sel_ >= static_cast<int>(tracks_.size()) ||
        detail_focus_ != DetailFocus::Item) return;
    editPlaylistTrack(detail_id_, tracks_[track_sel_].id, false);
}

void App::editPlaylistTrack(uint64_t playlist_id, uint64_t song_id, bool add) {
    if (!uid_ || !playlist_id || !song_id) return;
    const auto key = std::make_pair(playlist_id, song_id);
    if (pending_playlist_edits_.count(key)) return;
    ApiTask task;
    task.kind = ApiTaskKind::ManipulatePlaylistTrack;
    task.target_id = song_id;
    task.playlist_id = playlist_id;
    task.bool_arg = add;
    if (add) {
        if (const auto *song = currentSong(); song && song->id == song_id) task.song_payload.push_back(*song);
    }
    if (postAuxTask(std::move(task), true)) pending_playlist_edits_.insert(key);
    else toast(net_error_);
}

void App::requestPlaylistTargets() {
    playlist_target_error_.clear();
    playlist_targets_ = created_;
    playlist_targets_.erase(std::remove_if(playlist_targets_.begin(), playlist_targets_.end(), [](const Playlist &p) {
        return p.special_type != 0 || p.subscribed;
    }), playlist_targets_.end());
    if (created_loaded_ || playlist_targets_request_) return;
    ApiTask task;
    task.kind = ApiTaskKind::ListPlaylistTargets;
    playlist_targets_request_ = postAuxTask(std::move(task), true);
    if (!playlist_targets_request_) playlist_target_error_ = net_error_;
}

void App::createPlaylistAndAdd(const std::string &name) {
    const auto clean = tv::trimKeyword(name);
    if (!uid_ || !playlist_target_song_ || clean.empty() || playlist_create_request_) return;
    ApiTask task;
    task.kind = ApiTaskKind::CreatePlaylist;
    task.target_id = playlist_target_song_;
    task.text_arg = clean;
    playlist_create_request_ = postAuxTask(std::move(task), true);
    if (!playlist_create_request_) toast(net_error_);
}

void App::setArtistTab(bool albums) {
    if (screen_ != Screen::Playlist || detail_kind_ != ApiTaskKind::OpenArtist) return;
    detail_focus_ = albums ? DetailFocus::Albums : DetailFocus::HotSongs;
    if (artist_detail_.albums_tab != albums) {
        if (artist_detail_.albums_tab && view_.artist_album_list)
            artist_detail_.album_scroll = std::max(0, lv_obj_get_scroll_y(view_.artist_album_list));
        artist_detail_.albums_tab = albums;
        ++track_revision_;
    }
    if (albums && !artist_detail_.albums_loaded) requestArtistAlbums();
}

void App::requestArtistAlbums() {
    if (screen_ != Screen::Playlist || detail_kind_ != ApiTaskKind::OpenArtist || artist_albums_request_ ||
        (artist_detail_.albums_loaded && !artist_detail_.album_page.more)) return;
    ApiTask task;
    task.kind = ApiTaskKind::ArtistAlbums;
    task.target_id = detail_id_;
    task.artist_album_page = artist_detail_.album_page;
    task.int_arg2 = 36;
    artist_detail_.album_error.clear();
    artist_albums_request_ = postAuxTask(std::move(task));
    if (!artist_albums_request_) artist_detail_.album_error = net_error_;
    ++track_revision_;
}

void App::requestSearchHotChart(bool force) {
    if (search_hot_request_ || (!force && search_hot_words_.size() >= tv::search_hot_minimum)) return;
    ApiTask task;
    task.kind = ApiTaskKind::SearchHotChart;
    search_hot_request_ = postAuxTask(std::move(task));
}

void App::openMoreActionsPicker() {
    if (screen_ != Screen::Player || pure_mode_ || queue_drawer_open_ || playerModalOpen()) return;
    cancelTouch();
    cancelDiscGesture(clockSeconds());
    view_.slider_drag = false;
    more_popup_ = MorePopup::Actions;
    more_index_ = 0;
    player_last_input_ = clockSeconds();
}

bool App::closeMorePopup() {
    if (more_popup_ == MorePopup::Closed) return false;
    more_popup_ = MorePopup::Closed;
    more_index_ = 0;
    playlist_target_song_ = 0;
    player_last_input_ = clockSeconds();
    cancelTouch();
    return true;
}

void App::cycleSleepTimer() {
    const int next = (static_cast<int>(sleep_timer_.mode()) + 1) % tv::SleepTimer::mode_count;
    setSleepTimer(static_cast<tv::SleepTimer::Mode>(next));
}

void App::openAddToPlaylistPicker() {
    if (!playing_id_ || serial_play_pending_) return;
    if (!uid_) { closeMorePopup(); startLogin(); return; }
    playlist_target_song_ = playing_id_;
    more_popup_ = MorePopup::PlaylistTargets;
    more_index_ = 0;
    cancelTouch();
    requestPlaylistTargets();
}

void App::createPlaylistViaKeyboard() {
    if (!playlist_target_song_ || playlist_create_request_) return;
    cancelTouch();
    SwkbdConfig config;
    if (R_FAILED(swkbdCreate(&config, 0))) { toast("无法打开键盘"); return; }
    swkbdConfigMakePresetDefault(&config);
    swkbdConfigSetGuideText(&config, "输入新歌单名称");
    char input[256]{};
    const Result result = swkbdShow(&config, input, sizeof(input));
    swkbdClose(&config);
    cancelTouch();
    if (R_FAILED(result)) return;
    const auto name = tv::trimKeyword(input);
    if (name.empty()) { toast("请输入歌单名称"); return; }
    createPlaylistAndAdd(name);
    if (playlist_create_request_) closeMorePopup();
}

void App::choosePlaylistTarget(int index) {
    if (more_popup_ != MorePopup::PlaylistTargets || !playlist_target_song_) return;
    if (index == 0) { createPlaylistViaKeyboard(); return; }
    if (index < 0 || index > static_cast<int>(playlist_targets_.size())) return;
    editPlaylistTrack(playlist_targets_[index - 1].id, playlist_target_song_, true);
    closeMorePopup();
}

void App::chooseMore(int index) {
    if (more_popup_ == MorePopup::SleepTimer) {
        if (index < 0 || index >= tv::SleepTimer::mode_count) return;
        setSleepTimer(static_cast<tv::SleepTimer::Mode>(index));
        closeMorePopup();
        return;
    }
    if (more_popup_ != MorePopup::Actions) return;
    switch (index) {
    case 0:
        more_popup_ = MorePopup::SleepTimer;
        more_index_ = static_cast<int>(sleep_timer_.mode());
        cancelTouch();
        break;
    case 1: openAddToPlaylistPicker(); break;
    case 2:
        if (!playing_id_ || serial_play_pending_) break;
        closeMorePopup();
        skipOrDislikeCurrent(true);
        break;
    case 3:
        if (!fm_mode_ || !playing_id_ || serial_play_pending_) break;
        closeMorePopup();
        skipOrDislikeCurrent(false);
        break;
    default: break;
    }
}

void App::requestSongChorus() {
    ApiTask task;
    task.kind = ApiTaskKind::SongChorus;
    task.target_id = playing_id_;
    chorus_request_ = postAuxTask(std::move(task));
}

void App::requestVipInfo() {
    if (!uid_ || vip_info_request_) return;
    ApiTask task;
    task.kind = ApiTaskKind::VipInfo;
    vip_info_request_ = postAuxTask(std::move(task));
}

void App::requestAudioCacheEntries() {
    if (audio_cache_clearing_ || audio_cache_removing_id_) return;
    audio_cache_list_open_ = true;
    audio_cache_selected_ = 0;
    audio_cache_entries_.clear();
    ++audio_cache_revision_;
    audio_cache_error_.clear();
    ApiTask task;
    task.kind = ApiTaskKind::ListAudioCache;
    audio_cache_request_ = postAuxTask(std::move(task), true);
    if (!audio_cache_request_) audio_cache_entries_ = player_.cache().listEntries();
    cancelTouch();
}

void App::closeAudioCachePopup() {
    if (!audio_cache_list_open_) return;
    audio_cache_list_open_ = false;
    if (!audio_cache_removing_id_) audio_cache_request_ = 0;
    cancelTouch();
}

void App::removeAudioCacheEntry(uint64_t id) {
    if (!audio_cache_list_open_ || !id || audio_cache_request_) return;
    ApiTask task;
    task.kind = ApiTaskKind::RemoveAudioCacheEntry;
    task.target_id = id;
    audio_cache_request_ = postAuxTask(std::move(task), true);
    if (audio_cache_request_) audio_cache_removing_id_ = id;
    else {
        const bool removed = player_.cache().eraseEntry(id);
        audio_cache_entries_ = player_.cache().listEntries();
        ++audio_cache_revision_;
        audio_cache_selected_ = std::clamp(audio_cache_selected_, 0, std::max(0, static_cast<int>(audio_cache_entries_.size()) - 1));
        toast(removed ? "已删除歌曲缓存" : "删除歌曲缓存失败");
    }
}

const Song *App::cachedSongMetadata(uint64_t id) const {
    for (const auto *list : {&play_queue_, &local_recent_}) {
        const auto found = std::find_if(list->begin(), list->end(), [id](const Song &item) { return item.id == id; });
        if (found != list->end()) return &*found;
    }
    if (resume_state_ && resume_state_->song.id == id) return &resume_state_->song;
    return nullptr;
}

void App::playCachedSongs(int index) {
    if (!audio_cache_list_open_ || audio_cache_request_ || index < 0 ||
        index >= static_cast<int>(audio_cache_entries_.size())) return;
    std::vector<Song> queue;
    queue.reserve(audio_cache_entries_.size());
    for (const auto &entry : audio_cache_entries_) {
        if (const auto *song = cachedSongMetadata(entry.id)) queue.push_back(*song);
        else queue.push_back({entry.id, "歌曲 " + std::to_string(entry.id), {}, {}, {}});
    }
    closeAudioCachePopup();
    playSong(queue, index, 0, 0, true);
    enter(Screen::Player);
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
    auto clean = tv::trimKeyword(keyword);
    const bool changed = clean != search_keyword_;
    search_tab_ = tab;
    if (changed) {
        if (!clean.empty()) storage::pushSearchHistory(search_history_, clean);
        search_suggestions_.clear();
        search_suggest_request_ = 0;
        std::lock_guard<std::mutex> lock(api_mutex_);
        api_queue_.erase(std::remove_if(api_queue_.begin(), api_queue_.end(), [](const ApiTask &queued) {
            return queued.kind == ApiTaskKind::SearchSuggest;
        }), api_queue_.end());
    }
    search_keyword_ = std::move(clean);
    search_offset_ = tab == SearchTab::Comprehensive ? 0 :
        std::clamp(offset, 0, search_offset_limit - search_page_size);
    search_sel_ = search_column_ = 0;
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
        requestSearchHotChart();
    } else {
        ApiTask task;
        task.kind = ApiTaskKind::SearchQuery;
        task.int_arg = search_offset_;
        task.int_arg2 = static_cast<int>(tab);
        task.text_arg = search_keyword_;
        search_loading_ = postBrowseTask(std::move(task)) != 0;
        if (!search_loading_) search_error_ = net_error_;
        if (changed || (!search_suggest_request_ && search_suggestions_.empty() && offset == 0)) {
            ApiTask suggest;
            suggest.kind = ApiTaskKind::SearchSuggest;
            suggest.text_arg = search_keyword_;
            search_suggest_request_ = postAuxTask(std::move(suggest));
        }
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
            ApiTask task;
            task.kind = Kind::BackgroundSessionDirty;
            postAuxTask(std::move(task), true);
            toast("会话已失效，可重新扫码登录");
        } else {
            toast("账号校验暂不可用，继续匿名浏览");
        }
        if (res.ok) {
            requestHomeBlocks();
            requestMineData();
            requestVipInfo();
        }
        break;
    }
    case Kind::Logout:
    case Kind::BackgroundSessionDirty: break;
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
            ApiTask task;
            task.kind = Kind::BackgroundSessionDirty;
            postAuxTask(std::move(task), true);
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
        mine_loading_ = false;
        mine_error_ = res.ok ? std::string{} : failure(res, "加载失败，按 + 重试");
        if (res.ok) {
            if (res.kind == Kind::MineCreated) {
                created_ = std::move(res.playlists);
                created_.erase(std::remove_if(created_.begin(), created_.end(), [](const Playlist &list) {
                    return list.special_type == 5;
                }), created_.end());
                created_loaded_ = true;
            } else {
                collected_ = std::move(res.playlists);
                collected_loaded_ = true;
            }
        }
        ++ui_revision_;
        break;
    case Kind::MineArtists:
    case Kind::MineAlbums:
    case Kind::MineVoices: {
        mine_loading_ = false;
        const int previous_count = subGridCount();
        bool more = false;
        if (res.kind == Kind::MineArtists) {
            auto &page = followed_artists_page_;
            page.request = 0;
            if (res.ok) {
                if (res.bool_val) tv::appendUniqueById(artists_, res.artists);
                else artists_ = std::move(res.artists);
                page.loaded = true;
                page.more = res.more;
                page.cursor = std::move(res.cursor);
            }
            more = page.more;
        } else {
            const bool albums = res.kind == Kind::MineAlbums;
            auto &list = albums ? albums_ : voices_;
            auto &page = albums ? collected_albums_page_ : subscribed_voices_page_;
            page.request = 0;
            if (res.ok) {
                if (res.bool_val) tv::appendUniqueById(list, res.playlists);
                else list = std::move(res.playlists);
                page.loaded = true;
                page.offset = res.int_val2;
                page.more = res.more && res.int_val2 > res.int_val;
            }
            more = page.more;
        }
        mine_error_ = res.ok || res.bool_val ? std::string{} : failure(res, "加载失败，按 + 重试");
        if (!res.ok && res.bool_val) toast(failure(res, "加载更多失败，请重试"));
        if (res.ok && res.bool_val && subGridCount() > previous_count) {
            subGridSel() = previous_count;
            mine_more_focused_ = false;
        } else if (!more) {
            mine_more_focused_ = false;
            subGridSel() = std::clamp(subGridSel(), 0, std::max(0, subGridCount() - 1));
        }
        ++ui_revision_;
        break;
    }
    case Kind::LoadPlaylistSongs:
    case Kind::LoadRadioPrograms:
    case Kind::LoadCloudSongs: {
        auto &page = track_pagination_.page;
        if (res.serial != page.request || res.target_id != detail_id_) break;
        page.request = 0;
        track_pagination_.failed = !res.ok;
        if (res.ok) {
            const int first = static_cast<int>(tracks_.size());
            if (res.kind == Kind::LoadPlaylistSongs) {
                for (auto &song : res.songs) tracks_.push_back(std::move(song));
            } else tv::appendUniqueById(tracks_, res.songs);
            page.offset = res.int_val2;
            page.more = res.kind == Kind::LoadPlaylistSongs
                ? static_cast<std::size_t>(page.offset) < track_pagination_.ids.size()
                : res.more && res.int_val2 > res.int_val;
            if (detail_focus_ == DetailFocus::More && static_cast<int>(tracks_.size()) > first) {
                track_sel_ = first;
                detail_focus_ = DetailFocus::Item;
            }
        } else toast(failure(res, "加载更多失败，请重试"));
        ++track_revision_;
        break;
    }
    case Kind::OpenCloudSongs:
    case Kind::OpenPlaylist:
    case Kind::OpenDaily:
    case Kind::OpenAlbum:
    case Kind::OpenArtist:
    case Kind::OpenRadio:
    case Kind::OpenFm:
        detail_request_ = 0;
        if (!res.ok) { toast(failure(res, "暂无可播放曲目")); break; }
        if (res.kind == Kind::OpenDaily) {
            const auto today = localCalendarDate();
            if (!today.empty() && !res.daily_date.empty() && today != res.daily_date) {
                openDailyAsync();
                break;
            }
            daily_ = res.songs;
            daily_date_ = std::move(res.daily_date);
        }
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
        showTracks(res.kind, res.target_id, std::move(res.songs), std::move(res.text), std::move(res.text2), std::move(res.text3));
        track_pagination_.ids = std::move(res.track_ids);
        track_pagination_.page.offset = res.kind == Kind::OpenArtist ? 0 : res.int_val2;
        track_pagination_.page.more = res.more;
        if (res.kind == Kind::OpenPlaylist) {
            detail_playlist_ = std::move(res.playlist);
            if (std::any_of(collected_.begin(), collected_.end(), [&](const Playlist &p) { return p.id == detail_id_; }))
                detail_playlist_.subscribed = true;
        } else if (res.kind == Kind::OpenArtist) {
            artist_detail_.brief = std::move(res.text4);
            artist_detail_.song_count = res.int_val;
            artist_detail_.album_count = res.int_val2;
        }
        break;
    case Kind::OpenRecent:
        detail_request_ = 0;
        cloud_recent_loaded_ = res.ok;
        if (res.ok && !suppress_cloud_recent_) { cloud_recent_ = std::move(res.songs); mergeRecent(); }
        toast({});
        showTracks(ApiTaskKind::OpenRecent, 0, recent_, "最近播放", {}, "播放记录");
        break;
    case Kind::SearchDefault:
        if (res.ok) {
            search_default_kw_ = std::move(res.text);
            ++ui_revision_;
        }
        break;
    case Kind::SearchHotChart:
        if (res.serial != search_hot_request_) break;
        search_hot_request_ = 0;
        if (res.ok) {
            search_hot_words_ = std::move(res.keywords);
            if (screen_ == Screen::Home && page_ == Page::Search && search_keyword_.empty()) ++ui_revision_;
        }
        break;
    case Kind::SearchSuggest:
        if (res.serial != search_suggest_request_) break;
        search_suggest_request_ = 0;
        if (res.ok && res.text == search_keyword_) {
            search_suggestions_ = std::move(res.keywords);
            if (screen_ == Screen::Home && page_ == Page::Search) ++ui_revision_;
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
        if (search_top_idx_ == layout::search_previous_focus && !searchPageEnabled(-1))
            search_top_idx_ = static_cast<int>(search_tab_) + 1;
        if (search_top_idx_ == layout::search_next_focus && !searchPageEnabled(1))
            search_top_idx_ = searchPageEnabled(-1) ? layout::search_previous_focus : static_cast<int>(search_tab_) + 1;
        ++ui_revision_;
        break;
    case Kind::ResolvePlayUrl: {
        serial_play_pending_ = false;
        pending_queue_index_ = -1;
        if (!res.ok) {
            failDiscChange(res.serial, clockSeconds());
            if (heartbeat_replace_) requestHeartbeat(true);
            toast(failure(res, "歌曲暂不可播放"));
            break;
        }
        const int index = res.int_val2;
        const bool replace_queue = !res.queue_payload.empty();
        const auto &queue = replace_queue ? res.queue_payload : play_queue_;
        if (index < 0 || index >= static_cast<int>(queue.size()) || queue[index].id != res.target_id) {
            failDiscChange(res.serial, clockSeconds());
            break;
        }
        submitScrobble(player_.finished());
        tickResumeSave(true);
        chorus_request_ = 0;
        chorus_start_ms_ = chorus_end_ms_ = -1;
        if (replace_queue) {
            cancelFm();
            fm_mode_ = res.fm_queue;
            offline_queue_ = res.offline_queue;
            play_queue_ = std::move(res.queue_payload);
            ++queue_revision_;
        }
        fm_advance_ = false;
        playing_index_ = index;
        if (!queue_drawer_open_ || replace_queue) queue_sel_ = index;
        const auto &song = play_queue_[index];
        committed_play_serial_ = res.serial;
        playing_id_ = song.id;
        playback_source_id_ = res.playlist_id;
        scrobble_ = {res.serial, song.id, playback_source_id_, false};
        active_quality_ = res.actual_quality;
        requested_quality_ = res.int_val;
        pending_quality_notice_ = std::move(res.quality_notice);
        starting_quality_refresh_ = res.bool_val;
        int start_ms = 0;
        std::from_chars(res.text4.data(), res.text4.data() + res.text4.size(), start_ms);
        player_.play(song.id, res.text, song.name, song.artist, start_ms / 1000.0, false, !res.bool_val, res.bool_val);
        commitDiscChange(res.serial, song.cover_url, clockSeconds());
        cover_url_ = song.cover_url;
        last_resume_save_ = clockSeconds();
        keep_resume_during_start_ = start_ms > 0;
        record_play_start_ = true;
        resume_suppressed_ = false;
        auto_next_at_ = clockSeconds() + 0.5;
        last_player_error_.clear();
        disc_angle_ = 0;
        if (screen_ == Screen::Player && lyrics_song_ != song.id) loadLyrics(song.id);
        if (!offline_queue_) requestHeartbeat(replace_queue);
        break;
    }
    case Kind::ResolveSongArtists: {
        if (!artist_request_ || res.serial != artist_request_) break;
        artist_request_ = 0;
        auto *song = currentSong();
        if (screen_ != Screen::Player || serial_play_pending_ || !song || song->id != res.target_id) break;
        if (!res.ok || res.song_artists.empty()) {
            toast("暂无歌手信息");
            break;
        }
        song->artists = std::move(res.song_artists);
        if (song->artist.empty()) {
            for (const auto &artist : song->artists) {
                if (!song->artist.empty()) song->artist += " / ";
                song->artist += artist.name;
            }
        }
        const auto recent = std::find_if(local_recent_.begin(), local_recent_.end(),
                                        [&](const Song &item) { return item.id == song->id; });
        if (recent != local_recent_.end()) {
            recent->artists = song->artists;
            if (recent->artist.empty()) recent->artist = song->artist;
            storage::saveRecent(local_recent_);
            mergeRecent();
        }
        if (resume_state_ && resume_state_->song.id == song->id) {
            auto &resume = *resume_state_;
            resume.song.artists = song->artists;
            if (resume.song.artist.empty()) resume.song.artist = song->artist;
            storage::saveResume(resume.song, resume.position_ms, resume.song.duration_ms);
        }
        showCurrentArtists(song->artists);
        break;
    }
    case Kind::ExtendHeartbeat: {
        if (res.serial != heartbeat_request_ || settings_.play_mode != static_cast<int>(PlayMode::Heartbeat)) break;
        heartbeat_request_ = 0;
        const bool advance = heartbeat_advance_;
        heartbeat_advance_ = heartbeat_replace_ = false;
        if (res.target_id != playing_id_ || serial_play_pending_) {
            if (advance) failDiscChange(0, clockSeconds());
            break;
        }
        const bool replace = res.bool_val;
        const int added = res.ok ? updateHeartbeatQueue(play_queue_, playing_index_, replace, res.songs) : 0;
        if (!added) {
            if (advance) failDiscChange(0, clockSeconds());
            if (res.ok) toast(uid_ ? "暂无新的心动歌曲" : "暂无相似歌曲，登录后可生成心动歌单");
            else if (uid_) toast(failure(res, "获取心动歌曲失败，请稍后重试"));
            else toast(failure(res, "获取相似歌曲失败") + " · 可登录后重试");
            break;
        }
        ++queue_revision_;
        if (replace) {
            queue_sel_ = playing_index_;
            toast("心动歌单已更新（+" + std::to_string(added) + " 首）");
        }
        if (advance) playSong(play_queue_, playing_index_ + 1, 0, 1);
        break;
    }
    case Kind::ExtendFm: {
        if (res.serial != fm_request_ || !fm_mode_) break;
        fm_request_ = 0;
        const bool advance = fm_advance_;
        fm_advance_ = false;
        const auto added = res.ok ? tv::appendUniqueById(play_queue_, res.songs) : 0;
        fm_retry_at_ = added ? 0 : clockSeconds() + 15;
        if (added) {
            ++queue_revision_;
            if (advance && !serial_play_pending_) playAdjacent(1);
        } else if (advance) {
            toast(failure(res, "暂无新的私人 FM 歌曲，请稍后重试"));
        }
        break;
    }
    case Kind::FmTrash:
        toast(res.ok ? "已移入私人 FM 垃圾桶" : failure(res, "私人 FM 垃圾桶操作失败"));
        break;
    case Kind::FmSkip:
        if (!res.ok) toast(failure(res, "私人 FM 跳过同步失败"));
        break;
    case Kind::DislikeSong:
        toast(res.ok ? "已标记不喜欢" : failure(res, "不喜欢操作失败"));
        break;
    case Kind::SubscribePlaylist: {
        pending_subscriptions_.erase(res.target_id);
        if (!res.ok) { toast(failure(res, "歌单收藏操作失败")); break; }
        const bool subscribe = res.bool_val;
        if (detail_kind_ == Kind::OpenPlaylist && detail_id_ == res.target_id) detail_playlist_.subscribed = subscribe;
        for (auto &snapshot : detail_history_) {
            if (snapshot.kind == Kind::OpenPlaylist && snapshot.id == res.target_id) snapshot.playlist.subscribed = subscribe;
        }
        for (auto *lists : {&collected_, &playlists_}) {
            lists->erase(std::remove_if(lists->begin(), lists->end(), [&](const Playlist &p) {
                return p.id == res.target_id;
            }), lists->end());
            if (subscribe) {
                res.playlist.id = res.target_id;
                res.playlist.subscribed = true;
                lists->insert(lists->begin(), res.playlist);
            }
        }
        ++ui_revision_;
        toast(subscribe ? "已收藏歌单" : "已取消收藏歌单");
        break;
    }
    case Kind::ListPlaylistTargets:
        if (res.serial != playlist_targets_request_) break;
        playlist_targets_request_ = 0;
        if (!res.ok) { playlist_target_error_ = failure(res, "自建歌单加载失败"); break; }
        res.playlists.erase(std::remove_if(res.playlists.begin(), res.playlists.end(), [](const Playlist &p) {
            return p.special_type != 0 || p.subscribed;
        }), res.playlists.end());
        playlist_targets_ = std::move(res.playlists);
        for (const auto &p : created_) {
            if (p.special_type || p.subscribed) continue;
            if (std::none_of(playlist_targets_.begin(), playlist_targets_.end(), [&](const Playlist &list) { return p.id == list.id; }))
                playlist_targets_.push_back(p);
        }
        break;
    case Kind::CreatePlaylist:
        if (res.serial != playlist_create_request_) break;
        playlist_create_request_ = 0;
        if (res.playlist.id) {
            if (res.ok) res.playlist.track_count = std::max(1, res.playlist.track_count);
            for (auto *lists : {&created_, &playlists_, &playlist_targets_}) {
                if (std::none_of(lists->begin(), lists->end(), [&](const Playlist &p) { return p.id == res.playlist.id; }))
                    lists->insert(lists->begin(), res.playlist);
            }
            ++ui_revision_;
            toast(res.ok ? "已新建歌单并加入歌曲" : failure(res, "歌单已创建，添加歌曲失败"));
        } else {
            toast(failure(res, "新建歌单失败"));
        }
        break;
    case Kind::ManipulatePlaylistTrack: {
        pending_playlist_edits_.erase({res.playlist_id, res.target_id});
        if (!res.ok) { toast(failure(res, "修改歌单曲目失败")); break; }
        const auto update = [&](std::vector<Song> &songs, int &selected, Playlist &playlist, TrackPageState &pagination) {
            auto &ids = pagination.ids;
            auto &page = pagination.page;
            if (!res.bool_val && !ids.empty()) {
                const auto consumed = ids.begin() + std::min(static_cast<std::size_t>(page.offset), ids.size());
                page.offset -= static_cast<int>(std::count(ids.begin(), consumed, res.target_id));
                ids.erase(std::remove(ids.begin(), ids.end(), res.target_id), ids.end());
                page.more = static_cast<std::size_t>(page.offset) < ids.size();
            }
            const auto found = std::find_if(songs.begin(), songs.end(), [&](const Song &song) { return song.id == res.target_id; });
            if (res.bool_val) {
                if (std::find(ids.begin(), ids.end(), res.target_id) == ids.end()) {
                    const auto loaded = std::min(static_cast<std::size_t>(page.offset), ids.size());
                    ids.insert(ids.begin() + loaded, res.target_id);
                    page.offset = tv::nextPageOffset(page.offset, 1);
                    if (!res.songs.empty()) songs.push_back(res.songs.front());
                }
            } else if (found != songs.end()) {
                const auto matches = [&](const Song &song) { return song.id == res.target_id; };
                const auto before = songs.begin() + std::clamp(selected, 0, static_cast<int>(songs.size()));
                selected -= static_cast<int>(std::count_if(songs.begin(), before, matches));
                songs.erase(std::remove_if(found, songs.end(), matches), songs.end());
                selected = std::clamp(selected, 0, std::max(0, static_cast<int>(songs.size()) - 1));
            }
            playlist.track_count = std::max(0, playlist.track_count + (res.bool_val ? 1 : -1));
        };
        if (detail_kind_ == Kind::OpenPlaylist && detail_id_ == res.playlist_id) {
            // A foreground page issued before the edit completed contains the old ordering.
            if (track_pagination_.page.request) cancelBrowseTasks();
            update(tracks_, track_sel_, detail_playlist_, track_pagination_);
            ++track_revision_;
        }
        for (auto &snapshot : detail_history_) {
            if (snapshot.kind == Kind::OpenPlaylist && snapshot.id == res.playlist_id) {
                update(snapshot.tracks, snapshot.selected, snapshot.playlist, snapshot.pagination);
            }
        }
        for (auto *lists : {&created_, &playlists_, &playlist_targets_}) {
            for (auto &p : *lists) {
                if (p.id == res.playlist_id) p.track_count = std::max(0, p.track_count + (res.bool_val ? 1 : -1));
            }
        }
        ++ui_revision_;
        toast(res.bool_val ? "已加入歌单" : "已移出歌单");
        break;
    }
    case Kind::ArtistAlbums:
        if (res.serial != artist_albums_request_) break;
        artist_albums_request_ = 0;
        if (screen_ != Screen::Playlist || detail_kind_ != Kind::OpenArtist || detail_id_ != res.target_id) break;
        if (res.ok) {
            const auto first = static_cast<int>(artist_detail_.albums.size());
            const auto added = tv::appendUniqueById(artist_detail_.albums, res.playlists);
            artist_detail_.albums_loaded = true;
            artist_detail_.album_page = std::move(res.artist_album_page);
            if (artist_detail_.albums_tab && detail_focus_ == DetailFocus::More && added) {
                artist_detail_.album_selected = first;
                detail_focus_ = DetailFocus::Item;
            }
        } else {
            artist_detail_.album_error = failure(res, "专辑加载失败，请重试");
        }
        ++track_revision_;
        break;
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
    case Kind::HandoffToBackground: {
        handoff_pending_ = false;
        const auto& handoff = res.handoff;
        if (handoff.service_notified && handoff_play_serial_ == committed_play_serial_ && handoff_song_id_ == playing_id_) {
            player_.pause();
            auto_next_at_ = std::numeric_limits<double>::infinity();
        }
        const auto total = handoff.exported_local + handoff.exported_online;
        if (!total) {
            toast(handoff.error.empty() ? "当前队列没有可交接的歌曲" : handoff.error);
            break;
        }
        const auto count = std::to_string(total);
        auto message = handoff.service_notified ? "已交接 " + count + " 首到后台播放" :
            "已导出 " + count + " 首到后台队列";
        message += "（缓存 " + std::to_string(handoff.exported_local) +
                   " + 在线 " + std::to_string(handoff.exported_online) + "）";
        if (!handoff.error.empty()) message += "，后台接收失败";
        else if (!handoff.service_notified) message += "，开启后台服务后可播";
        if (handoff.exported_online && !handoff.ca_ready) message += " · CA 同步失败，请重试";
        toast(message);
        break;
    }
    case Kind::SongChorus:
        if (res.serial == chorus_request_ && res.target_id == playing_id_) {
            chorus_request_ = 0;
            if (res.ok) {
                chorus_start_ms_ = res.int_val;
                chorus_end_ms_ = res.int_val2;
            }
        }
        break;
    case Kind::VipInfo:
        if (res.serial == vip_info_request_) {
            vip_info_request_ = 0;
            if (res.ok) {
                vip_summary_ = std::move(res.text);
                if (screen_ == Screen::Home && page_ == Page::Mine && home_view_ == HomeView::Main) ++ui_revision_;
            }
        }
        break;
    case Kind::Scrobble: break;
    case Kind::ListAudioCache:
    case Kind::RemoveAudioCacheEntry:
        if (res.serial != audio_cache_request_) break;
        audio_cache_request_ = audio_cache_removing_id_ = 0;
        if (res.kind == Kind::RemoveAudioCacheEntry) toast(res.ok ? "已删除歌曲缓存" : "删除歌曲缓存失败");
        if (!audio_cache_list_open_) break;
        audio_cache_entries_ = std::move(res.cache_entries);
        ++audio_cache_revision_;
        audio_cache_selected_ = std::clamp(audio_cache_selected_, 0, std::max(0, static_cast<int>(audio_cache_entries_.size()) - 1));
        audio_cache_error_ = res.ok ? std::string{} : "缓存操作失败，请重试";
        break;
    case Kind::ClearAudioCache:
        audio_cache_clearing_ = false;
        toast(res.ok ? "已清除 " + std::to_string(res.int_val) + " 首歌曲缓存" : "歌曲缓存清除失败");
        break;
    }
}

} // namespace ntv
