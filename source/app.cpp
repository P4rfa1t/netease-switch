#include "app.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>

#include "dsp.hpp"
#include "qrcodegen.hpp"
#include "util.hpp"

namespace ntv {
namespace {

constexpr std::array<int, 5> bitrates{128000, 192000, 320000, 999000, 1999000};
constexpr size_t cover_queue_limit = 64;
constexpr size_t cover_ready_limit = 16;
constexpr size_t cover_byte_limit = 32 * 1024 * 1024;

bool playbackTask(ApiTaskKind kind) {
    return kind == ApiTaskKind::ResolvePlayUrl;
}

bool backgroundTask(ApiTaskKind kind) {
    switch (kind) {
    case ApiTaskKind::AccountBootstrap:
    case ApiTaskKind::HomeBlocks:
    case ApiTaskKind::HomeBlocksMore:
    case ApiTaskKind::MineData:
    case ApiTaskKind::MinePreview:
    case ApiTaskKind::SearchDefault: return true;
    default: return false;
    }
}

bool browseTask(ApiTaskKind kind) {
    switch (kind) {
    case ApiTaskKind::QrCreate:
    case ApiTaskKind::QrPoll:
    case ApiTaskKind::DiscoverCategory:
    case ApiTaskKind::MineCreated:
    case ApiTaskKind::MineCollected:
    case ApiTaskKind::MineArtists:
    case ApiTaskKind::MineAlbums:
    case ApiTaskKind::MineVoices:
    case ApiTaskKind::OpenPlaylist:
    case ApiTaskKind::OpenDaily:
    case ApiTaskKind::OpenAlbum:
    case ApiTaskKind::OpenArtist:
    case ApiTaskKind::OpenRadio:
    case ApiTaskKind::OpenFm:
    case ApiTaskKind::OpenRecent:
    case ApiTaskKind::SearchQuery: return true;
    default: return false;
    }
}

void executeApiTask(NetEaseApi &api, AudioCache &cache, ApiTask &task, ApiResponse &result,
                    const std::atomic<bool> *cancel) {
    using Kind = ApiTaskKind;
    switch (task.kind) {
    case Kind::AccountBootstrap:
        result.ok = api.account(result.target_id, result.text, &result.text2, &result.text3, cancel);
        if (result.ok) result.bool_val = api.likedSongIds(result.ids, cancel);
        break;
    case Kind::Logout:
        api.logoutRemote(cancel);
        result.ok = true;
        break;
    case Kind::QrCreate:
        result.ok = api.qrCreate(result.text, cancel);
        break;
    case Kind::QrPoll:
        result.int_val = api.qrCheck(task.text_arg, &result.text, cancel);
        result.ok = result.int_val >= 800 && result.int_val <= 803;
        break;
    case Kind::HomeBlocks:
    case Kind::HomeBlocksMore:
        result.ok = api.homeBlocks(result.blocks, task.int_arg, task.text_arg, &result.text, cancel);
        break;
    case Kind::DiscoverCategory:
        result.int_val2 = task.int_arg2;
        switch (task.int_arg) {
        case 1: result.ok = api.heartBeatSongs(task.id_list, 20, result.songs, cancel); break;
        case 2: result.ok = api.toplists(result.playlists, cancel); break;
        case 3: result.ok = api.newSongs(result.songs, cancel); break;
        default: result.ok = api.playlistSquare(task.text_arg, result.playlists, cancel); break;
        }
        break;
    case Kind::MineData:
        result.ok = api.userPlaylists(result.playlists, cancel);
        result.error = api.lastError();
        for (const auto &list : result.playlists) {
            if (list.special_type != 5) continue;
            result.liked_covers = api.playlistPreview(list.id, cancel);
            break;
        }
        api.mineBanners(result.banners, cancel);
        api.profileBackground(result.background, cancel);
        result.bool_val = api.recentSongs(result.recent, cancel);
        api.dailySongs(result.daily, cancel);
        break;
    case Kind::MinePreview:
        result.ok = api.followedArtists(result.artists, result.error, cancel);
        result.bool_val = api.collectedAlbums(result.playlists, result.error, cancel);
        result.int_val = api.subscribedVoices(result.playlists2, result.error, cancel) ? 1 : 0;
        break;
    case Kind::MineCreated: result.ok = api.createdPlaylists(result.playlists, cancel); break;
    case Kind::MineCollected: result.ok = api.collectedPlaylists(result.playlists, cancel); break;
    case Kind::MineArtists: result.ok = api.followedArtists(result.artists, result.error, cancel); break;
    case Kind::MineAlbums: result.ok = api.collectedAlbums(result.playlists, result.error, cancel); break;
    case Kind::MineVoices: result.ok = api.subscribedVoices(result.playlists, result.error, cancel); break;
    case Kind::OpenPlaylist:
        result.ok = api.playlistDetail(task.target_id, result.songs, result.text, &result.text2, cancel);
        result.text3 = "歌单详情";
        break;
    case Kind::OpenDaily:
        result.ok = api.dailySongs(result.songs, cancel);
        result.text3 = "每日推荐";
        break;
    case Kind::OpenAlbum:
        result.ok = api.albumSongs(task.target_id, result.songs, result.text, result.text2, cancel);
        result.text3 = "专辑详情";
        break;
    case Kind::OpenArtist:
        result.ok = api.artistHotSongs(task.target_id, result.songs, result.text, &result.text2, cancel);
        result.text3 = "歌手热门歌曲";
        break;
    case Kind::OpenRadio:
        result.ok = api.radioPrograms(task.target_id, result.songs, cancel);
        result.text3 = "播单节目";
        break;
    case Kind::OpenFm:
        result.ok = api.privateFm(result.songs, cancel);
        result.text3 = "私人 FM";
        break;
    case Kind::OpenRecent:
        result.ok = api.recentSongs(result.songs, cancel);
        break;
    case Kind::SearchDefault:
        result.ok = api.defaultSearchKeyword(result.text, result.text2, cancel);
        break;
    case Kind::SearchQuery: {
        const auto tab = static_cast<SearchTab>(task.int_arg2);
        if (tab == SearchTab::Songs) {
            result.ok = api.searchSongs(task.text_arg, search_page_size, task.int_arg, result.songs, result.int_val2, cancel);
        } else if (tab == SearchTab::Artists) {
            result.ok = api.searchArtists(task.text_arg, search_page_size, task.int_arg, result.artists, result.int_val2, cancel);
        } else {
            result.ok = api.searchPlaylists(task.text_arg, search_page_size, task.int_arg, result.playlists, result.int_val2, cancel);
        }
        break;
    }
    case Kind::ResolvePlayUrl: {
        result.ok = !task.bool_arg && task.text_arg2 == "0" && cache.contains(task.target_id);
        if (!result.ok)
            result.ok = api.songUrl(task.target_id, bitrates[task.int_arg], result.text, result.error, cancel);
        if (!result.ok && !*cancel)
            result.ok = cache.contains(task.target_id);
        result.int_val2 = task.int_arg2;
        result.text4 = std::move(task.text_arg2);
        result.queue_payload = std::move(task.song_payload);
        break;
    }
    case Kind::ExtendHeartbeat:
        result.ok = api.heartBeatSongs(task.id_list, 12, result.songs, cancel);
        break;
    case Kind::SyncLikedIds: result.ok = api.likedSongIds(result.ids, cancel); break;
    case Kind::ToggleLike: result.ok = api.likeSong(task.target_id, task.bool_arg, cancel); break;
    case Kind::ClearAudioCache:
        result.int_val = static_cast<int>(cache.clear().songs);
        result.ok = true;
        break;
    }
    if (!result.ok && result.error.empty()) result.error = api.lastError();
    if (task.kind < Kind::OpenPlaylist || task.kind > Kind::OpenFm) return;
    if (result.text.empty()) result.text = std::move(task.text_arg);
    if (result.text2.empty()) result.text2 = std::move(task.cover);
}

int timeMillis(double seconds) {
    if (!std::isfinite(seconds)) return 0;
    return static_cast<int>(std::clamp(seconds * 1000, 0.0, static_cast<double>(std::numeric_limits<int>::max())));
}

} // namespace

int App::run() {
    const bool initialized = init();
    if (initialized) {
        while (running_ && appletMainLoop()) {
            pollInput();
            if (!running_) break;
            update();
            syncLvglView();
            const auto delay = lv_port_.tickAndRender();
            SDL_Delay(std::clamp<uint32_t>(delay, 1, 8));
        }
    }
    shutdown();
    return initialized ? 0 : 1;
}

bool App::init() {
    logInit();
    const Result romfs_rc = romfsInit();
    romfs_initialized_ = R_SUCCEEDED(romfs_rc);
    if (!romfs_initialized_) net_error_ = "RomFS 挂载失败，无法读取 TLS 证书";
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        logf("[app] SDL_Init failed: %s", SDL_GetError());
        return false;
    }
    sdl_initialized_ = true;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_CreateWindowAndRenderer(layout::width, layout::height, SDL_WINDOW_SHOWN, &window_, &renderer_) != 0 ||
        SDL_RenderSetLogicalSize(renderer_, layout::width, layout::height) != 0) {
        logf("[app] renderer initialization failed: %s", SDL_GetError());
        return false;
    }
    if (!lv_port_.init(renderer_)) return false;
    if (!lv_font_.init()) logf("[lvfont] shared font unavailable, using LVGL fallback");
    if (romfs_initialized_ && !assets_.init()) logf("[app] some RomFS artwork is unavailable");
    if (!player_.init()) return false;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad_);

    storage::ensureDir();
    player_.cache().init();
    settings_ = storage::loadSettings();
    player_.setEffects(settings_.eq_preset, settings_.reverb_preset);
    local_recent_ = storage::loadRecent();
    mergeRecent();
    resume_state_ = storage::loadResume();
    search_history_ = storage::loadSearchHistory();
    api_.loadSession();
    // Keep legacy SD card imports compatible without logging credential contents.
    if (!api_.loggedIn()) {
        http_.loadCookieText("sdmc:/switch/netease-switch/cookie.txt");
        const auto imported = http_.cookie("MUSIC_U");
        if (!imported.empty()) api_.setMusicU(imported);
    }
    const Result socket_rc = socketInitializeDefault();
    socket_initialized_ = R_SUCCEEDED(socket_rc);
    if (!socket_initialized_ && net_error_.empty()) net_error_ = "网络服务初始化失败";
    if (romfs_initialized_ && socket_initialized_ && !http_.init()) net_error_ = http_.initError();
    startApiWorker();
    requestBootstrap();
    return true;
}

void App::shutdown() {
    {
        std::lock_guard<std::mutex> lock(api_mutex_);
        api_stopping_ = true;
        api_all_cancel_ = true;
        api_heartbeat_cancel_ = true;
        api_browse_cancel_ = true;
        api_play_cancel_ = true;
        api_aux_yield_ = true;
    }
    {
        std::lock_guard<std::mutex> lock(lyric_mutex_);
        lyric_stopping_ = true;
        lyric_cancel_ = true;
    }
    {
        std::lock_guard<std::mutex> lock(cover_mutex_);
        cover_stop_ = true;
        cover_cancel_ = true;
    }
    api_cv_.notify_one();
    lyric_cv_.notify_one();
    cover_cv_.notify_one();
    if (api_thread_running_) {
        threadWaitForExit(&api_thread_);
        threadClose(&api_thread_);
    }
    if (lyric_thread_running_) {
        threadWaitForExit(&lyric_thread_);
        threadClose(&lyric_thread_);
    }
    if (cover_thread_running_) {
        threadWaitForExit(&cover_thread_);
        threadClose(&cover_thread_);
    }
    tickResumeSave(true);
    player_.shutdown();
    http_.shutdown();
    if (socket_initialized_) socketExit();
    shutdownLvglView();
    assets_.shutdown();
    lv_port_.shutdown();
    lv_font_.shutdown();
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    if (sdl_initialized_) SDL_Quit();
    if (romfs_initialized_) romfsExit();
    logShutdown();
}

void App::startApiWorker() {
    if (api_thread_running_ || !romfs_initialized_ || !socket_initialized_) return;
    Result rc = threadCreate(&api_thread_, &App::apiThreadEntry, this, nullptr, 1024 * 1024, 0x3B, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&api_thread_);
        if (R_SUCCEEDED(rc)) {
            api_thread_running_ = true;
            return;
        }
        threadClose(&api_thread_);
    }
    net_error_ = "网络工作线程启动失败";
    logf("[api] thread startup failed: 0x%x", rc);
}

uint64_t App::postBrowseTask(ApiTask task) {
    cancelBrowseTasks();
    if (!api_thread_running_) startApiWorker();
    if (!api_thread_running_) return 0;
    task.serial = browse_serial_;
    task.generation = session_generation_;
    task.device = api_.deviceId();
    if (uid_) task.session = api_.musicU();
    task.uid = uid_;
    {
        std::lock_guard<std::mutex> lock(api_mutex_);
        api_aux_yield_ = true;
        api_queue_.push_front(std::move(task));
    }
    api_cv_.notify_one();
    return browse_serial_;
}

uint64_t App::postAuxTask(ApiTask task, bool interactive) {
    if (!api_thread_running_) startApiWorker();
    if (!api_thread_running_) return 0;
    task.serial = ++aux_serial_;
    task.generation = session_generation_;
    task.device = api_.deviceId();
    if (task.kind != ApiTaskKind::Logout && (uid_ || task.kind == ApiTaskKind::AccountBootstrap)) {
        task.session = api_.musicU();
    }
    task.uid = uid_;
    {
        std::lock_guard<std::mutex> lock(api_mutex_);
        if (interactive) {
            api_aux_yield_ = true;
            api_queue_.push_front(std::move(task));
        } else {
            api_queue_.push_back(std::move(task));
        }
    }
    api_cv_.notify_one();
    return aux_serial_;
}

void App::cancelBrowseTasks() {
    ++browse_serial_;
    {
        std::lock_guard<std::mutex> lock(api_mutex_);
        api_browse_cancel_ = true;
        api_queue_.erase(std::remove_if(api_queue_.begin(), api_queue_.end(),
            [](const ApiTask &task) { return browseTask(task.kind); }), api_queue_.end());
    }
    if (discover_loading_ || mine_loading_ || search_loading_) ++ui_revision_;
    detail_request_ = 0;
    discover_loading_ = mine_loading_ = search_loading_ = false;
    qr_creating_ = qr_poll_in_flight_ = false;
}

void App::queuePlaybackRequest(ApiTask task) {
    if (!api_thread_running_) startApiWorker();
    if (!api_thread_running_) {
        if (task.kind == ApiTaskKind::ResolvePlayUrl && player_.cache().contains(task.target_id)) {
            ApiResponse cached;
            cached.kind = task.kind;
            cached.ok = true;
            cached.target_id = task.target_id;
            cached.int_val = task.int_arg;
            cached.int_val2 = task.int_arg2;
            cached.bool_val = task.bool_arg;
            cached.text4 = std::move(task.text_arg2);
            cached.queue_payload = std::move(task.song_payload);
            handleApiResponse(std::move(cached));
            return;
        }
        toast(net_error_);
        return;
    }
    task.serial = ++play_serial_;
    task.generation = session_generation_;
    task.device = api_.deviceId();
    if (uid_) task.session = api_.musicU();
    task.uid = uid_;
    serial_play_pending_ = true;
    {
        std::lock_guard<std::mutex> lock(api_mutex_);
        api_play_cancel_ = true;
        api_queue_.erase(std::remove_if(api_queue_.begin(), api_queue_.end(),
            [](const ApiTask &queued) { return playbackTask(queued.kind); }), api_queue_.end());
        api_aux_yield_ = true;
        api_queue_.push_front(std::move(task));
    }
    api_cv_.notify_one();
}

void App::apiThreadEntry(void *arg) {
    static_cast<App *>(arg)->apiWorkerMain();
}

void App::apiWorkerMain() {
    HttpClient http;
    uint64_t generation = UINT64_MAX;
    for (;;) {
        ApiTask task;
        std::atomic<bool> *cancel = &api_all_cancel_;
        {
            std::unique_lock<std::mutex> lock(api_mutex_);
            api_cv_.wait(lock, [&] { return api_stopping_ || !api_queue_.empty(); });
            if (api_stopping_) break;
            task = std::move(api_queue_.front());
            api_queue_.pop_front();
            if (playbackTask(task.kind)) cancel = &api_play_cancel_;
            else if (task.kind == ApiTaskKind::ExtendHeartbeat) cancel = &api_heartbeat_cancel_;
            else if (browseTask(task.kind)) cancel = &api_browse_cancel_;
            else if (backgroundTask(task.kind)) cancel = &api_aux_yield_;
            api_all_cancel_ = false;
            *cancel = false;
        }
        ApiResponse result;
        result.kind = task.kind;
        result.serial = task.serial;
        result.generation = task.generation;
        result.target_id = task.target_id;
        result.int_val = task.int_arg;
        result.bool_val = task.bool_arg;
        try {
            if (generation != task.generation || task.kind == ApiTaskKind::QrPoll || task.kind == ApiTaskKind::Logout) {
                http.clearCookies();
                generation = task.generation;
            }
            NetEaseApi api(http, task.device, task.session, task.uid);
            executeApiTask(api, player_.cache(), task, result, cancel);
        } catch (const std::exception &) {
            result.ok = false;
            result.error = "网络响应处理失败";
        }
        {
            std::lock_guard<std::mutex> lock(api_mutex_);
            if (api_all_cancel_) continue;
            if (!*cancel) api_results_.push_back(std::move(result));
            else if (cancel == &api_aux_yield_) api_queue_.push_back(std::move(task));
        }
    }
    http.shutdown();
}

void App::pollApiResponses() {
    std::deque<ApiResponse> done;
    {
        std::lock_guard<std::mutex> lock(api_mutex_);
        done.swap(api_results_);
    }
    for (auto &res : done) {
        if (res.generation != session_generation_) continue;
        if (browseTask(res.kind) && res.serial != browse_serial_) continue;
        if (playbackTask(res.kind) && res.serial != play_serial_) continue;
        handleApiResponse(std::move(res));
    }
}

void App::requestBootstrap() {
    if (bootstrap_pending_) return;
    requestHomeBlocks();
    if (api_.loggedIn() && !uid_) {
        ApiTask task;
        task.kind = ApiTaskKind::AccountBootstrap;
        bootstrap_pending_ = postAuxTask(std::move(task)) != 0;
    }
    ApiTask task;
    task.kind = ApiTaskKind::SearchDefault;
    postAuxTask(std::move(task));
    if (uid_) requestMineData();
}

bool App::updateQrMatrix(const std::string &url) {
    if (url == qr_url_) return qr_modules_ > 0;
    qr_url_ = url;
    ++qr_revision_;
    qr_matrix_.clear();
    qr_modules_ = 0;
    if (url.empty()) return false;
    try {
        const auto qr = qrcodegen::QrCode::encodeText(url.c_str(), qrcodegen::QrCode::Ecc::LOW);
        const int size = qr.getSize();
        qr_matrix_.resize(size * size);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) qr_matrix_[y * size + x] = qr.getModule(x, y);
        }
        qr_modules_ = size;
        return true;
    } catch (const std::exception &) {
        return false;
    }
}

void App::startLogin() {
    if (screen_ != Screen::Login) enter(Screen::Login);
    else if (qr_creating_ || clockSeconds() < refresh_allowed_at_) return;
    qr_key_.clear();
    updateQrMatrix({});
    qr_code_ = 0;
    qr_error_.clear();
    qr_retry_count_ = 0;
    refresh_allowed_at_ = clockSeconds() + 3;
    ApiTask task;
    task.kind = ApiTaskKind::QrCreate;
    qr_creating_ = postBrowseTask(std::move(task)) != 0;
    if (!qr_creating_) qr_error_ = net_error_;
}

void App::pollLogin() {
    if (screen_ != Screen::Login || qr_key_.empty() || qr_poll_in_flight_ || clockSeconds() < next_qr_poll_) return;
    ApiTask task;
    task.kind = ApiTaskKind::QrPoll;
    task.text_arg = qr_key_;
    qr_poll_in_flight_ = postBrowseTask(std::move(task)) != 0;
    if (!qr_poll_in_flight_) next_qr_poll_ = clockSeconds() + 4;
}

void App::invalidateSession() {
    ++session_generation_;
    ++browse_serial_;
    ++play_serial_;
    {
        std::lock_guard<std::mutex> lock(api_mutex_);
        api_all_cancel_ = api_browse_cancel_ = api_play_cancel_ = api_aux_yield_ = api_heartbeat_cancel_ = true;
        api_queue_.clear();
        api_results_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(lyric_mutex_);
        lyric_cancel_ = true;
        lyric_request_.reset();
        lyric_result_.reset();
        ++lyric_serial_;
    }
    lyrics_song_ = 0;
    lyrics_.clear();
    ++lyric_revision_;
    pending_likes_.clear();
    heartbeat_request_ = 0;
    heartbeat_advance_ = false;
    bootstrap_pending_ = serial_play_pending_ = audio_cache_clearing_ = false;
    home_request_ = mine_request_ = mine_preview_request_ = detail_request_ = 0;
    qr_poll_in_flight_ = qr_creating_ = false;
    home_loading_ = mine_loading_ = search_loading_ = discover_loading_ = false;
    clearCoverCache();
}

void App::requestLogout() {
    if (confirm_logout_ && clockSeconds() <= logout_confirm_until_) {
        logout();
        return;
    }
    confirm_logout_ = true;
    logout_confirm_until_ = clockSeconds() + 3;
    toast("再确认一次退出账号");
}

void App::logout() {
    tickResumeSave(true);
    ApiTask task;
    task.kind = ApiTaskKind::Logout;
    task.session = api_.musicU();
    invalidateSession();
    api_.clearSession();
    postAuxTask(std::move(task));
    uid_ = 0;
    nickname_.clear();
    avatar_url_.clear();
    vip_text_.clear();
    profile_bg_url_.clear();
    home_blocks_.assign(1, HomeBlock{});
    rec_card_.assign(1, 0);
    home_next_tokens_.clear();
    home_scroll_.clear();
    recommend_scroll_.clear();
    mine_banners_.clear();
    playlists_.clear();
    created_.clear();
    collected_.clear();
    artists_.clear();
    albums_.clear();
    voices_.clear();
    daily_.clear();
    cloud_recent_.clear();
    mergeRecent();
    liked_ids_.clear();
    liked_covers_.clear();
    liked_playlist_id_ = 0;
    liked_track_count_ = 0;
    liked_ids_loaded_ = mine_loaded_ = collected_loaded_ = created_loaded_ = false;
    suppress_cloud_recent_ = cloud_recent_loaded_ = false;
    discover_chip_ = discover_chip_focus_ = discover_sel_ = 0;
    discover_playlists_.clear();
    discover_songs_.clear();
    heart_seen_ids_.clear();
    search_keyword_.clear();
    search_songs_.clear();
    search_artists_.clear();
    search_playlists_.clear();
    search_zone_ = search_top_idx_ = search_sel_ = search_offset_ = search_total_ = 0;
    search_error_.clear();
    player_.stop();
    play_queue_.clear();
    playing_index_ = -1;
    playing_id_ = 0;
    active_quality_ = -1;
    starting_quality_refresh_ = false;
    heartbeat_first_ = -1;
    record_play_start_ = keep_resume_during_start_ = false;
    cover_url_.clear();
    queue_drawer_open_ = false;
    ++queue_revision_;
    confirm_logout_ = false;
    ++ui_revision_;
    switchPage(Page::Recommend);
    requestBootstrap();
    toast("已退出账号");
}

void App::playSong(const std::vector<Song> &queue, int index, int start_ms) {
    if (index < 0 || index >= static_cast<int>(queue.size()) || !queue[index].id) return;
    if (detail_request_) cancelBrowseTasks();
    ApiTask task;
    task.kind = ApiTaskKind::ResolvePlayUrl;
    task.target_id = queue[index].id;
    task.int_arg = settings_.quality_index;
    task.int_arg2 = index;
    task.bool_arg = settings_.quality_refresh;
    task.text_arg2 = std::to_string(start_ms);
    heartbeat_advance_ = false;
    if (&queue != &play_queue_) {
        cancelHeartbeat();
        task.song_payload = queue;
    }
    queuePlaybackRequest(std::move(task));
}

void App::resumePlayback() {
    if (playing_id_) {
        enter(Screen::Player);
    } else if (resume_state_) {
        playSong({resume_state_->song}, 0, resume_state_->position_ms);
        enter(Screen::Player);
    } else if (!uid_) {
        startLogin();
    } else {
        switchPage(Page::Mine);
    }
}

void App::playAdjacent(int direction, bool automatic) {
    const int count = static_cast<int>(play_queue_.size());
    if (settings_.play_mode == static_cast<int>(PlayMode::Heartbeat) && direction > 0) {
        if (serial_play_pending_) return;
        if (playing_index_ + 1 < count) playSong(play_queue_, playing_index_ + 1);
        else requestHeartbeat(true);
        return;
    }
    if (playing_index_ < 0 || playing_index_ >= count) return;
    int next = playing_index_;
    if (settings_.play_mode == static_cast<int>(PlayMode::Shuffle) && count > 1 && direction > 0) {
        next = (playing_index_ + 1 + static_cast<int>(randomGet64() % (count - 1))) % count;
    } else if (settings_.play_mode != static_cast<int>(PlayMode::RepeatOne) || !automatic) {
        next = (playing_index_ + direction + count) % count;
    }
    playSong(play_queue_, next);
}

void App::cancelHeartbeat() {
    heartbeat_request_ = 0;
    heartbeat_advance_ = false;
    std::lock_guard<std::mutex> lock(api_mutex_);
    api_heartbeat_cancel_ = true;
    api_queue_.erase(std::remove_if(api_queue_.begin(), api_queue_.end(), [](const ApiTask &queued) {
        return queued.kind == ApiTaskKind::ExtendHeartbeat;
    }), api_queue_.end());
}

void App::requestHeartbeat(bool advance) {
    if (settings_.play_mode != static_cast<int>(PlayMode::Heartbeat) || serial_play_pending_) return;
    heartbeat_advance_ |= advance;
    if (heartbeat_request_) return;
    if (!advance && heartbeat_first_ >= 0 && playing_index_ + 2 < static_cast<int>(play_queue_.size())) return;

    ApiTask task;
    task.kind = ApiTaskKind::ExtendHeartbeat;
    task.id_list.reserve(play_queue_.size());
    for (int i = playing_index_ + 1; i < static_cast<int>(play_queue_.size()); ++i)
        task.id_list.push_back(play_queue_[i].id);
    for (int i = 0; i <= playing_index_; ++i)
        task.id_list.push_back(play_queue_[i].id);
    heartbeat_request_ = postAuxTask(std::move(task), advance);
    if (!heartbeat_request_ && heartbeat_advance_) {
        heartbeat_advance_ = false;
        toast("暂时无法获取心动歌曲");
    }
}

void App::togglePlayback() {
    if (serial_play_pending_) return;
    if (!playing_id_) {
        if (settings_.play_mode == static_cast<int>(PlayMode::Heartbeat) && heartbeat_first_ >= 0)
            playSong(play_queue_, heartbeat_first_);
        else if (resume_state_) resumePlayback();
        return;
    }
    const auto state = player_.state();
    if (state == Player::State::Error || state == Player::State::Finished) playSong(play_queue_, playing_index_);
    else player_.togglePause();
}

void App::openQualityPicker() {
    cancelTouch();
    view_.slider_drag = false;
    quality_picker_index_ = settings_.quality_index;
    player_last_input_ = clockSeconds();
    player_dock_hidden_ = false;
}

void App::selectQuality(int index) {
    if (index < 0 || index >= static_cast<int>(bitrates.size())) return;
    settings_.quality_index = index;
    settings_.quality_refresh = true;
    saveUserSettings();
    quality_picker_index_ = -1;
    const auto state = player_.state();
    const bool active = state == Player::State::Playing || state == Player::State::Paused ||
                        state == Player::State::Loading || serial_play_pending_;
    toast(active ? std::string("已选择 ") + qualityFullLabel(index) + "，下次切歌生效"
                 : std::string("默认音质已设为 ") + qualityFullLabel(index));
}

void App::cycleMode() {
    settings_.play_mode = (settings_.play_mode + 1) % 4;
    saveUserSettings();
    toast(modeLabel());
    if (settings_.play_mode == static_cast<int>(PlayMode::Heartbeat)) {
        requestHeartbeat(player_.finished() && playing_index_ + 1 == static_cast<int>(play_queue_.size()));
    } else {
        const bool was_waiting = heartbeat_advance_;
        cancelHeartbeat();
        if (was_waiting && player_.finished()) auto_next_at_ = clockSeconds();
    }
}

void App::cyclePlayerStyle() {
    settings_.player_style = (settings_.player_style + 1) % 3;
    pure_lyrics_mode_ = false;
    pure_lyrics_progress_ = 0;
    player_dock_hidden_ = false;
    player_last_input_ = clockSeconds();
    saveUserSettings();
    toast(styleLabel());
}

void App::syncLikedIdsAsync() {
    if (!uid_) return;
    ApiTask task;
    task.kind = ApiTaskKind::SyncLikedIds;
    postAuxTask(std::move(task));
}

void App::toggleLikeCurrent() {
    if (!playing_id_) return;
    if (!uid_) { startLogin(); return; }
    if (!liked_ids_loaded_) {
        syncLikedIdsAsync();
        toast("正在同步喜欢状态，请稍后重试");
        return;
    }
    if (pending_likes_.count(playing_id_)) return;
    ApiTask task;
    task.kind = ApiTaskKind::ToggleLike;
    task.target_id = playing_id_;
    task.bool_arg = !liked_ids_.count(playing_id_);
    if (postAuxTask(std::move(task))) pending_likes_.insert(playing_id_);
}

void App::mergeRecent() {
    recent_.clear();
    std::set<uint64_t> seen;
    for (const auto *list : {&local_recent_, &cloud_recent_}) {
        for (const auto &song : *list) {
            if (song.id && seen.insert(song.id).second) recent_.push_back(song);
        }
    }
}

void App::clearResumeAndRecent() {
    suppress_cloud_recent_ = true;
    resume_suppressed_ = true;
    record_play_start_ = false;
    local_recent_.clear();
    cloud_recent_.clear();
    mergeRecent();
    resume_state_.reset();
    storage::clearRecent();
    storage::clearResume();
    toast("已清除本地最近播放与断点");
}

void App::saveUserSettings() {
    storage::saveSettings(settings_);
}

std::string App::effectsLabel() const {
    if (settings_.eq_preset && settings_.reverb_preset)
        return std::string(AudioDsp::eqName(settings_.eq_preset)) + " · " + AudioDsp::reverbName(settings_.reverb_preset);
    if (settings_.eq_preset) return AudioDsp::eqName(settings_.eq_preset);
    if (settings_.reverb_preset) return AudioDsp::reverbName(settings_.reverb_preset);
    return "音效关";
}

void App::tickResumeSave(bool force) {
    if (resume_suppressed_ || playing_index_ < 0 || playing_index_ >= static_cast<int>(play_queue_.size())) return;
    const auto state = player_.state();
    if (state != Player::State::Playing && state != Player::State::Paused && state != Player::State::Finished) return;
    const double now = clockSeconds();
    if (!force && now < last_resume_save_ + 5) return;
    last_resume_save_ = now;
    auto song = play_queue_[playing_index_];
    const int position = timeMillis(player_.position());
    const int duration = timeMillis(player_.duration());
    if (duration > 0) song.duration_ms = duration;
    if (state == Player::State::Finished || position < 3000 || (song.duration_ms > 0 && song.duration_ms - position < 5000)) {
        if (resume_state_) storage::clearResume();
        resume_state_.reset();
        return;
    }
    storage::saveResume(song, position, song.duration_ms);
    resume_state_ = ResumeState{std::move(song), position};
}

void App::toast(const std::string &message) {
    toast_text_ = message;
    toast_until_ = clockSeconds() + 3;
}

void App::update() {
    pollApiResponses();
    pollLogin();
    pollCovers();
    pollLyricsResult();
    const double now = clockSeconds();
    const auto state = player_.state();
    const bool started = state == Player::State::Playing || state == Player::State::Paused || state == Player::State::Finished;
    if (started && record_play_start_ && playing_index_ >= 0) {
        record_play_start_ = false;
        if (!keep_resume_during_start_) {
            resume_state_.reset();
            storage::clearResume();
        }
        keep_resume_during_start_ = false;
        auto &song = play_queue_[playing_index_];
        if (!song.duration_ms) song.duration_ms = timeMillis(player_.duration());
        storage::pushRecent(local_recent_, song);
        mergeRecent();
        if (starting_quality_refresh_ && !player_.cached() && settings_.quality_index == active_quality_) {
            settings_.quality_refresh = false;
            saveUserSettings();
        }
        starting_quality_refresh_ = false;
    }
    if (state == Player::State::Error) {
        const auto error = player_.error();
        if (!error.empty() && error != last_player_error_) {
            last_player_error_ = error;
            toast(error);
        }
    }
    if (confirm_logout_ && now > logout_confirm_until_) confirm_logout_ = false;
    tickResumeSave(state == Player::State::Finished && resume_state_.has_value());
    if (state == Player::State::Finished && !serial_play_pending_ && now >= auto_next_at_) {
        auto_next_at_ = std::numeric_limits<double>::infinity();
        playAdjacent(1, true);
    }
    updatePlayerVisuals(now);
    syncRecommendResume();
}

void App::clearCoverCache() {
    {
        std::lock_guard<std::mutex> lock(cover_mutex_);
        ++cover_generation_;
        cover_cancel_ = true;
        cover_queue_.clear();
        cover_queued_.clear();
        cover_ready_.clear();
        cover_ready_bytes_ = 0;
    }
    cover_retries_.clear();
    assets_.clearImages();
    artwork_scan_at_ = 0;
    cover_cv_.notify_one();
}

void App::requestCover(const std::string &url, bool priority) {
    if (url.empty() || assets_.hasImage(url) || !romfs_initialized_ || !socket_initialized_) return;
    const auto retry = cover_retries_.find(url);
    if (retry != cover_retries_.end() && clockSeconds() < retry->second.next_at) return;
    std::lock_guard<std::mutex> lock(cover_mutex_);
    if (cover_queued_.count(url)) {
        if (priority) {
            auto queued = std::find(cover_queue_.begin(), cover_queue_.end(), url);
            if (queued != cover_queue_.end()) std::rotate(cover_queue_.begin(), queued, queued + 1);
        }
        return;
    }
    if (cover_queue_.size() >= cover_queue_limit) {
        if (!priority) return;
        cover_queued_.erase(cover_queue_.back());
        cover_queue_.pop_back();
    }
    cover_queued_.insert(url);
    if (priority) cover_queue_.push_front(url);
    else cover_queue_.push_back(url);
    cover_cv_.notify_one();
}

void App::coverFailed(const std::string &url) {
    if (cover_retries_.size() >= cover_queue_limit * 2 && !cover_retries_.count(url)) {
        const auto oldest = std::min_element(cover_retries_.begin(), cover_retries_.end(),
            [](const auto &a, const auto &b) { return a.second.next_at < b.second.next_at; });
        cover_retries_.erase(oldest);
    }
    auto &retry = cover_retries_[url];
    retry.failures = std::min(retry.failures + 1, 6U);
    retry.next_at = clockSeconds() + (1U << retry.failures);
}

void App::coverWorkerMain() {
    HttpClient http;
    for (;;) {
        std::string url;
        uint64_t generation;
        {
            std::unique_lock<std::mutex> lock(cover_mutex_);
            cover_cv_.wait(lock, [&] {
                return cover_stop_ || (!cover_queue_.empty() && cover_ready_.size() < cover_ready_limit &&
                                        cover_ready_bytes_ <= cover_byte_limit - HttpClient::ImageLimit);
            });
            if (cover_stop_) return;
            url = std::move(cover_queue_.front());
            cover_queue_.pop_front();
            generation = cover_generation_;
            cover_cancel_ = false;
        }
        std::vector<unsigned char> bytes;
        try {
            if (!http.download(url, HttpClient::Media::Image, bytes, &cover_cancel_)) bytes = {};
            std::lock_guard<std::mutex> lock(cover_mutex_);
            if (cover_stop_ || generation != cover_generation_) continue;
            if (bytes.capacity() > cover_byte_limit - cover_ready_bytes_) std::vector<unsigned char>().swap(bytes);
            cover_ready_.push_back({url, std::move(bytes)});
            cover_ready_bytes_ += cover_ready_.back().bytes.capacity();
        } catch (const std::bad_alloc &) {
            std::lock_guard<std::mutex> lock(cover_mutex_);
            if (generation == cover_generation_) cover_queued_.erase(url);
            logf("[cover] insufficient memory for download result");
        }
    }
}

void App::pollCovers() {
    std::array<CoverResult, 4> done;
    size_t count = 0;
    bool should_start = false;
    {
        std::lock_guard<std::mutex> lock(cover_mutex_);
        while (count < done.size() && !cover_ready_.empty()) {
            auto &item = cover_ready_.front();
            cover_ready_bytes_ -= item.bytes.capacity();
            cover_queued_.erase(item.url);
            done[count++] = std::move(item);
            cover_ready_.pop_front();
        }
        should_start = !cover_thread_running_ && !cover_queue_.empty() && clockSeconds() >= cover_thread_retry_at_;
    }
    if (count) cover_cv_.notify_one();
    for (size_t i = 0; i < count; ++i) {
        const auto &item = done[i];
        bool uploaded = false;
        try {
            uploaded = !item.bytes.empty() && assets_.onImageReady(item.url, item.bytes);
        } catch (const std::bad_alloc &) {
            logf("[cover] image cache allocation failed");
        }
        if (uploaded) cover_retries_.erase(item.url);
        else coverFailed(item.url);
    }
    if (!should_start) return;
    Result rc = threadCreate(&cover_thread_, &App::coverThreadEntry, this, nullptr, 256 * 1024, 0x3B, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&cover_thread_);
        if (R_SUCCEEDED(rc)) {
            cover_thread_running_ = true;
            return;
        }
        threadClose(&cover_thread_);
    }
    logf("[cover] thread startup failed: 0x%x", rc);
    cover_thread_retry_at_ = clockSeconds() + 2;
}

void App::coverThreadEntry(void *arg) {
    static_cast<App *>(arg)->coverWorkerMain();
}

} // namespace ntv
