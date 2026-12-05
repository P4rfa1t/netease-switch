#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include <SDL2/SDL.h>
#include <switch.h>

#include "api.hpp"
#include "app_layout.hpp"
#include "app_lvgl.hpp"
#include "audio.hpp"
#include "http.hpp"
#include "lv_font_ft.hpp"
#include "lv_port.hpp"
#include "lyrics.hpp"
#include "storage.hpp"
#include "ui.hpp"

namespace ntv {

enum class Screen { Home, Playlist, Player, Login, Settings };
enum class Page { Recommend, Discover, Mine, Search };
enum class HomeView { Main, Playlists, Artists, Albums, Voices };
enum class PlayMode { Sequential, RepeatOne, Shuffle, Heartbeat };
enum class PlayerStyle { Vinyl, Immersive, Lyrics };
enum class LyricsStatus { Unloaded, Loaded, Failed, Instrumental, Empty };
enum class SearchTab { Songs, Artists, Playlists };

inline constexpr int search_page_size = 50;
inline constexpr int search_offset_limit = 300;
inline constexpr std::array<const char *, 24> discover_categories{
    "精选", "心动模式", "排行榜", "新歌速递", "华语", "欧美", "日语", "韩语", "粤语", "流行",
    "摇滚", "民谣", "电音", "说唱", "轻音乐", "经典", "爵士", "乡村", "古风", "蓝调",
    "ACG", "影视原声", "怀旧", "夜晚",
};

// Background API Job & Result
enum class ApiTaskKind {
    AccountBootstrap,
    Logout,
    QrCreate,
    QrPoll,
    HomeBlocks,
    HomeBlocksMore,
    DiscoverCategory,
    MineData,
    MinePreview,
    MineCreated,
    MineCollected,
    MineArtists,
    MineAlbums,
    MineVoices,
    OpenPlaylist,
    OpenDaily,
    OpenAlbum,
    OpenArtist,
    OpenRadio,
    OpenFm,
    OpenRecent,
    SearchDefault,
    SearchQuery,
    ResolvePlayUrl,
    ExtendHeartbeat,
    SyncLikedIds,
    ToggleLike,
    ClearAudioCache,
};

struct ApiTask {
    ApiTaskKind kind{};
    uint64_t serial = 0;
    uint64_t generation = 0;
    std::string device;
    std::string session;
    uint64_t uid = 0;

    uint64_t target_id = 0;
    int int_arg = 0;
    int int_arg2 = 0;
    bool bool_arg = false;
    std::string text_arg;
    std::string text_arg2;
    std::string cover;
    std::vector<uint64_t> id_list;
    std::vector<Song> song_payload;
};

struct ApiResponse {
    ApiTaskKind kind{};
    uint64_t serial = 0;
    uint64_t generation = 0;
    bool ok = false;
    std::string error;

    uint64_t target_id = 0;
    int int_val = 0;
    int int_val2 = 0;
    bool bool_val = false;
    std::string text;
    std::string text2;
    std::string text3;
    std::string text4;
    std::string background;

    std::vector<HomeBlock> blocks;
    std::vector<Song> songs;
    std::vector<Playlist> playlists;
    std::vector<Playlist> playlists2;
    std::vector<Artist> artists;
    std::vector<BannerItem> banners;
    std::vector<uint64_t> ids;
    std::vector<Song> queue_payload;
    std::vector<Song> recent;
    std::vector<Song> daily;
    std::vector<std::string> liked_covers;
};

class App {
public:
    int run();

private:
    bool init();
    void shutdown();
    void update();
    void syncLvglView();
    void shutdownLvglView();

    // Input & Navigation
    void pollInput();
    void cancelTouch();
    void handleHomeInput(uint64_t movement);
    void handleRecommendInput(uint64_t movement);
    void handleDiscoverInput(uint64_t movement);
    void handleMineInput(uint64_t movement);
    void handleSearchInput(uint64_t movement);
    void handlePlaylistInput(uint64_t movement);
    void handlePlayerInput(uint64_t movement);
    void handleSettingsInput(uint64_t movement);
    bool pressed(uint64_t button) const { return (down_ & button) != 0; }
    uint64_t repeatButtons(uint64_t mask);

    void enter(Screen screen);
    void goBack();
    void switchPage(Page page);
    void setHomeView(HomeView view);
    void activateNav(int index);
    void focusContent();

    // Async API Worker
    void startApiWorker();
    uint64_t postBrowseTask(ApiTask task);
    uint64_t postAuxTask(ApiTask task, bool interactive = false);
    void cancelBrowseTasks();
    void apiWorkerMain();
    static void apiThreadEntry(void *arg);
    void pollApiResponses();
    void handleApiResponse(ApiResponse &&res);

    // TV Actions & Scheme Router
    void invalidateSession();
    void clearResumeAndRecent();
    void clearCoverCache();
    void queuePlaybackRequest(ApiTask task);
    void refreshBrowsePage();
    void requestBootstrap();
    void requestHomeBlocks(bool load_more = false);
    void requestDiscoverCategory(int chip_index, bool refresh = false);
    void requestMineData();
    void requestMineSubView(HomeView view);
    void selectMineSection(int section, bool force = false);
    void startLogin();
    void pollLogin();
    bool updateQrMatrix(const std::string &url);
    void requestLogout();
    void logout();

    void routeHomeCard(const HomeBlock &block, int card_idx);
    void routeBanner(const BannerItem &banner);
    void openDetailAsync(ApiTaskKind kind, uint64_t id, const std::string &title, const std::string &cover);
    void openPlaylistAsync(uint64_t id, const std::string &title, const std::string &cover = {});
    void openDailyAsync();
    void openAlbumAsync(uint64_t id, const std::string &title, const std::string &cover = {});
    void openArtistAsync(uint64_t id, const std::string &title, const std::string &cover = {});
    void openRadioAsync(uint64_t id, const std::string &title, const std::string &cover = {});
    void openRecentTracks();
    void showTracks(std::vector<Song> songs, std::string title, std::string cover, std::string kind_label);

    void startSearchKeyboard();
    void runSearch(const std::string &keyword, SearchTab tab, int offset);
    void setSearchTab(SearchTab tab);

    void playSong(const std::vector<Song> &queue, int index, int start_ms = 0);
    void resumePlayback();
    void playAdjacent(int direction, bool automatic = false);
    void requestHeartbeat(bool advance = false);
    void cancelHeartbeat();
    void togglePlayback();
    void openQualityPicker();
    void selectQuality(int index);
    void enterPureLyrics();
    void cycleMode();
    void cyclePlayerStyle();
    void toggleLikeCurrent();
    void syncLikedIdsAsync();
    void loadLyrics(uint64_t song_id);
    void saveUserSettings();
    std::string effectsLabel() const;
    void tickResumeSave(bool force = false);
    void toast(const std::string &message);

    // LVGL Builders & Sync
    void buildTopBar(lv_obj_t *root);
    void syncTopBar();
    void buildHomeView();
    void buildRecommendBody(lv_obj_t *root);
    void syncRecommendResume();
    void buildDiscoverBody(lv_obj_t *root);
    void buildMineBody(lv_obj_t *root);
    void buildMineSubView(lv_obj_t *root);
    void buildSearchBody(lv_obj_t *root);
    void syncHomeView();
    lv_obj_t *makeSongCard(lv_obj_t *parent, SDL_Rect box, const Song &song, ViewAction action);
    void buildLoginView();
    void syncLoginView();
    void buildPlaylistView();
    void syncPlaylistView();
    void buildPlayerView();
    void syncPlayerView();
    void syncQualityPicker();
    void syncPureLyricsViewport();
    void buildQueueDrawer(lv_obj_t *root);
    void syncQueueDrawer();
    void buildSettingsView();
    void syncSettingsView();
    void buildPlaybackControls(lv_obj_t *parent, const layout::Playback &geometry, SDL_Rect origin = {});
    void syncPlaybackControls(bool large);
    void buildLyricPane(lv_obj_t *parent, SDL_Rect box, bool centered, bool compact);
    void syncLyricsView(bool centered, bool compact);
    void syncLyricHighlight(lv_obj_t *label, int line, double position);
    void syncArtwork();
    void syncOverlays();
    void showVolumeHud();
    void executeViewAction(ViewAction action);
    void performPlaybackControl(layout::Control control);
    void updatePlayerVisuals(double now);

    // LVGL Helpers
    void buildBack(lv_obj_t *parent, const char *title);
    void bindClick(lv_obj_t *obj, ViewAction action);
    lv_obj_t *makeLabel(lv_obj_t *parent, SDL_Rect box, const std::string &text, unsigned size,
                        uint32_t color = tv::white, bool centered = false);
    LvButton makeButton(lv_obj_t *parent, SDL_Rect box, ViewAction action, const std::string &text,
                        const char *icon = nullptr, bool primary = false);
    lv_obj_t *makeArtwork(lv_obj_t *parent, SDL_Rect box, const std::string &url, int size, int radius);
    lv_obj_t *makeCoverCard(lv_obj_t *parent, int w, int h, const std::string &cover,
                            const std::string &title, const std::string &badge, ViewAction action);
    void setArtwork(lv_obj_t *img, const std::string &url);
    void setLabel(lv_obj_t *obj, const std::string &text);
    void setIcon(LvButton &button, const char *name);
    void focusView(lv_obj_t *obj, bool scroll = false);
    void setAtmosphere(lv_obj_t *obj, const std::string &url, int size);
    static void viewClicked(lv_event_t *event);
    static void viewDeleted(lv_event_t *event);
    static void homeScrolled(lv_event_t *event);
    static void recommendScrolled(lv_event_t *event);
    static void sliderEvent(lv_event_t *event);
    static void playlistGesture(lv_event_t *event);

    const std::vector<Playlist> &mineSectionPlaylists() const;
    const layout::Grid &activeSubGrid() const;
    int subGridCount() const;
    int &subGridSel();
    int currentLyric(double position) const;
    const char *lyricMessage() const;
    const char *modeLabel() const;
    const char *styleLabel() const;
    const char *qualityShortLabel(int idx) const;
    const char *qualityFullLabel(int idx) const;
    const char *playbackLabel(Player::State state) const;
    std::string recommendHeroCover() const;

    // Cover & Lyric Workers
    void requestCover(const std::string &key, bool priority = false);
    void coverFailed(const std::string &url);
    void pollCovers();
    void coverWorkerMain();
    static void coverThreadEntry(void *arg);
    void pollLyricsResult();
    void lyricWorkerMain();
    static void lyricThreadEntry(void *arg);

    // Core subsystems
    HttpClient http_;
    NetEaseApi api_{http_};
    Player player_;
    LvPort lv_port_;
    LvFontFt lv_font_;
    LvAssets assets_;
    LvView view_;
    std::optional<std::tuple<Screen, Page, HomeView, int, int, uint64_t>> view_key_;
    uint64_t ui_revision_ = 0;
    uint64_t track_revision_ = 0;
    uint64_t qr_revision_ = 0;
    uint64_t lyric_revision_ = 0;
    uint64_t queue_revision_ = 0;
    std::optional<ViewAction> view_action_;

    // Overlays
    lv_obj_t *toast_box_ = nullptr;
    lv_obj_t *toast_label_ = nullptr;
    lv_obj_t *volume_box_ = nullptr;
    lv_obj_t *volume_label_ = nullptr;
    lv_obj_t *volume_bar_ = nullptr;
    double volume_until_ = 0;
    double artwork_scan_at_ = 0;
    bool serial_play_pending_ = false;
    bool refreshing_view_ = false;

    // Platform
    SDL_Window *window_ = nullptr;
    SDL_Renderer *renderer_ = nullptr;
    PadState pad_{};
    bool running_ = true;
    bool romfs_initialized_ = false;
    bool sdl_initialized_ = false;
    bool socket_initialized_ = false;
    uint64_t down_ = 0;
    uint64_t held_ = 0;
    double repeat_next_[64] = {};

    // Navigation & Focus State
    Screen screen_ = Screen::Home;
    std::vector<Screen> history_;
    Page page_ = Page::Recommend;
    HomeView home_view_ = HomeView::Main;
    int nav_index_ = 0;      // -1=identity, 0..3 tabs, 4=login, 5=settings
    bool nav_focused_ = true;

    // Recommend focus & data
    std::vector<HomeBlock> home_blocks_{HomeBlock{}};
    std::string home_next_tokens_;
    int home_cursor_ = 0;
    uint64_t home_request_ = 0;
    std::vector<Song> daily_;
    std::map<std::pair<Page, HomeView>, int> home_scroll_;
    std::map<int, int> recommend_scroll_;
    int rec_block_ = 0;
    std::vector<int> rec_card_{0};
    bool rec_load_more_focused_ = false;
    bool home_loading_ = false;
    bool home_failed_ = false;
    std::string home_error_;

    // Discover focus & data
    int discover_chip_focus_ = 0;
    int discover_batch_ = 1;
    int discover_chip_ = 0; // 0=精选, 1=心动, 2=排行榜, 3=新歌, 4..=categories
    int discover_zone_ = 0; // 0=chips, 1=actions(playAll/refresh), 2=items
    int discover_action_idx_ = 0;
    int discover_sel_ = 0;
    bool discover_loading_ = false;
    std::string discover_error_;
    std::vector<Playlist> discover_playlists_;
    std::vector<Song> discover_songs_;
    std::vector<uint64_t> heart_seen_ids_;

    // Mine focus & data
    int mine_zone_ = 0; // 0=top row(login/settings/banner), 1=6 tiles
    int mine_top_idx_ = 0; // 0=login/logout, 1=settings, 2=banner
    double mine_banner_at_ = 0;
    int mine_banner_index_ = 0;
    int mine_tile_sel_ = 0;
    int mine_section_ = 0; // 0=created, 1=collected
    bool mine_sections_focused_ = true;
    int sub_playlist_sel_ = 0;
    int sub_artist_sel_ = 0;
    int sub_album_sel_ = 0;
    int sub_voice_sel_ = 0;
    bool mine_loading_ = false;
    bool mine_loaded_ = false;
    uint64_t mine_request_ = 0;
    uint64_t mine_preview_request_ = 0;
    bool suppress_cloud_recent_ = false;
    bool cloud_recent_loaded_ = false;
    std::string mine_error_;
    std::string profile_bg_url_;
    std::vector<BannerItem> mine_banners_;
    std::vector<Playlist> playlists_;
    std::vector<Playlist> created_;
    std::vector<Playlist> collected_;
    bool collected_loaded_ = false;
    bool created_loaded_ = false;
    std::vector<Artist> artists_;
    std::vector<Playlist> albums_;
    std::vector<Playlist> voices_;
    std::vector<Song> recent_;
    std::vector<Song> local_recent_;
    std::vector<Song> cloud_recent_;
    void mergeRecent();
    void applyMineData(ApiResponse &res);
    uint64_t liked_playlist_id_ = 0;
    int liked_track_count_ = 0;
    std::vector<std::string> liked_covers_;
    std::set<uint64_t> liked_ids_;
    bool liked_ids_loaded_ = false;

    // Search focus & data
    SearchTab search_tab_ = SearchTab::Songs;
    int search_zone_ = 0; // 0=top bar(input/types/pages), 1=history/hot chips or results
    int search_top_idx_ = 0; // input, result types, previous, next, clear history
    int search_sel_ = 0;
    std::string search_default_kw_;
    std::string search_default_query_;
    std::string search_keyword_;
    std::vector<std::string> search_history_;
    int search_offset_ = 0;
    int search_total_ = 0;
    bool search_loading_ = false;
    bool search_completed_ = false;
    std::string search_error_;
    std::vector<Song> search_songs_;
    std::vector<Artist> search_artists_;
    std::vector<Playlist> search_playlists_;

    // Settings state
    UserSettings settings_;
    int settings_tab_ = 0; // 0=Playback, 1=Controls, 2=About
    bool settings_tabs_focused_ = false;
    int settings_row_ = 0;
    bool audio_cache_clearing_ = false;

    // Account & Login QR
    uint64_t uid_ = 0;
    std::string nickname_;
    std::string avatar_url_;
    std::string vip_text_;
    bool confirm_logout_ = false;
    double logout_confirm_until_ = 0;
    std::string net_error_;
    std::string qr_key_;
    std::string qr_url_;
    std::vector<unsigned char> qr_matrix_;
    int qr_modules_ = 0;
    unsigned qr_retry_count_ = 0;
    int qr_code_ = 0;
    bool qr_poll_in_flight_ = false;
    bool bootstrap_pending_ = false;
    bool qr_creating_ = false;
    std::string qr_error_;
    double next_qr_poll_ = 0;
    double refresh_allowed_at_ = 0;

    // Track Detail & Playback
    std::vector<Song> tracks_;
    std::string tracks_title_;
    std::string tracks_cover_;
    uint64_t detail_request_ = 0;
    std::string tracks_kind_label_ = "歌单详情";
    int track_sel_ = 0;
    bool play_all_focused_ = false;
    bool compact_controls_focused_ = false;
    int compact_control_index_ = 1;

    std::vector<Song> play_queue_;
    int playing_index_ = -1;
    uint64_t playing_id_ = 0;
    std::string cover_url_;
    std::optional<ResumeState> resume_state_;
    double last_resume_save_ = 0;
    int quality_picker_index_ = -1;
    bool starting_quality_refresh_ = false;
    int active_quality_ = -1;
    bool record_play_start_ = false;
    bool resume_suppressed_ = false;
    bool keep_resume_during_start_ = false;
    bool player_controls_focused_ = false;
    int player_control_index_ = 4; // Center Play button
    bool queue_drawer_open_ = false;
    int queue_sel_ = 0;
    double player_last_input_ = 0;
    bool player_dock_hidden_ = false;
    double player_frame_at_ = 0;
    double disc_angle_ = 0;
    double tonearm_angle_ = -22;
    bool pure_lyrics_mode_ = false;
    double pure_lyrics_progress_ = 0;
    uint64_t heartbeat_request_ = 0;
    bool heartbeat_advance_ = false;
    int heartbeat_first_ = -1;
    double auto_next_at_ = 0;
    std::string last_player_error_;

    // Lyrics
    uint64_t lyrics_song_ = 0;
    LyricsStatus lyrics_status_ = LyricsStatus::Unloaded;
    std::vector<LyricLine> lyrics_;
    struct LyricsRequest {
        uint64_t song_id;
        uint64_t serial;
        std::string device;
        std::string session;
    };
    struct LyricsResult {
        uint64_t serial;
        LyricsStatus status;
        std::vector<LyricLine> lines;
    };
    std::mutex lyric_mutex_;
    std::condition_variable lyric_cv_;
    std::optional<LyricsRequest> lyric_request_;
    std::optional<LyricsResult> lyric_result_;
    uint64_t lyric_serial_ = 0;
    bool lyric_stopping_ = false;
    std::atomic<bool> lyric_cancel_{false};
    Thread lyric_thread_{};
    bool lyric_thread_running_ = false;

    // Async API Worker
    std::mutex api_mutex_;
    std::condition_variable api_cv_;
    std::deque<ApiTask> api_queue_;
    std::deque<ApiResponse> api_results_;
    uint64_t browse_serial_ = 0;
    uint64_t play_serial_ = 0;
    uint64_t aux_serial_ = 0;
    bool api_stopping_ = false;
    std::atomic<bool> api_browse_cancel_{false};
    std::atomic<bool> api_all_cancel_{false};
    std::atomic<bool> api_play_cancel_{false};
    std::atomic<bool> api_heartbeat_cancel_{false};
    std::atomic<bool> api_aux_yield_{false};
    std::set<uint64_t> pending_likes_;
    Thread api_thread_{};
    bool api_thread_running_ = false;

    // Toast
    std::string toast_text_;
    double toast_until_ = 0;

    // Cover Worker
    struct CoverResult {
        std::string url;
        std::vector<unsigned char> bytes;
    };
    struct CoverRetry {
        unsigned failures = 0;
        double next_at = 0;
    };
    std::set<std::string> cover_queued_;
    std::deque<std::string> cover_queue_;
    std::deque<CoverResult> cover_ready_;
    size_t cover_ready_bytes_ = 0;
    uint64_t session_generation_ = 0;
    std::map<std::string, CoverRetry> cover_retries_;
    std::mutex cover_mutex_;
    std::condition_variable cover_cv_;
    double cover_thread_retry_at_ = 0;
    uint64_t cover_generation_ = 0;
    std::atomic<bool> cover_stop_{false};
    std::atomic<bool> cover_cancel_{false};
    Thread cover_thread_{};
    bool cover_thread_running_ = false;
};

} // namespace ntv
