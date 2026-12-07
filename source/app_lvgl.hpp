#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <SDL2/SDL_rect.h>
#include <lvgl.h>

#include "app_layout.hpp"
#include "ui.hpp"

namespace ntv {
namespace tv {

constexpr uint32_t bg = 0x0e1014;
constexpr uint32_t surface = 0x191c23;
constexpr uint32_t card = 0x222630;
constexpr uint32_t glass = 0x2b303b;
constexpr uint32_t secondary = 0xbcc1cb;
constexpr uint32_t muted = 0x868d9b;
constexpr uint32_t red = 0xe82438;
constexpr uint32_t red_soft = 0xff6d7d;
constexpr uint32_t white = 0xfaf8fb;

inline void place(lv_obj_t *obj, SDL_Rect r) {
    lv_obj_set_pos(obj, r.x, r.y);
    lv_obj_set_size(obj, r.w, r.h);
}

inline SDL_Rect relative(SDL_Rect r, SDL_Rect origin) {
    r.x -= origin.x;
    r.y -= origin.y;
    return r;
}

inline void fill(lv_obj_t *obj, uint32_t color, lv_opa_t opa = LV_OPA_COVER) {
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, opa, 0);
}

inline void gradient(lv_obj_t *obj, uint32_t first, uint32_t last, lv_opa_t first_opa = LV_OPA_COVER,
                     lv_opa_t last_opa = LV_OPA_COVER) {
    fill(obj, first);
    lv_obj_set_style_bg_grad_color(obj, lv_color_hex(last), 0);
    lv_obj_set_style_bg_main_opa(obj, first_opa, 0);
    lv_obj_set_style_bg_grad_opa(obj, last_opa, 0);
    lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_VER, 0);
}

inline void focusStyle(lv_obj_t *obj) {
    lv_obj_add_event_cb(obj, [](lv_event_t *event) {
        auto *target = lv_event_get_current_target_obj(event);
        if (!lv_obj_has_state(target, LV_STATE_FOCUSED)) return;
        lv_draw_rect_dsc_t stroke;
        lv_draw_rect_dsc_init(&stroke);
        stroke.bg_opa = LV_OPA_TRANSP;
        stroke.border_width = 3;
        stroke.border_opa = LV_OPA_COVER;
        stroke.border_side = LV_BORDER_SIDE_FULL;
        stroke.border_color = lv_color_hex(0xfff0f5);
        stroke.radius = lv_obj_get_style_radius(target, LV_PART_MAIN);
        lv_area_t area;
        lv_obj_get_coords(target, &area);
        lv_draw_rect(lv_event_get_layer(event), &stroke, &area);
    }, LV_EVENT_DRAW_POST, nullptr);
}

inline lv_obj_t *panel(lv_obj_t *parent, SDL_Rect box, int radius = 0, uint32_t color = card,
                       lv_opa_t opacity = LV_OPA_COVER) {
    auto *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    place(obj, box);
    lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_style_radius(obj, radius, 0);
    fill(obj, color, opacity);
    return obj;
}

inline void shown(lv_obj_t *obj, bool visible) {
    if (!obj || visible != lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return;
    if (visible) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

inline void enabled(lv_obj_t *obj, bool usable) {
    if (!obj || usable != lv_obj_has_state(obj, LV_STATE_DISABLED)) return;
    if (usable) lv_obj_remove_state(obj, LV_STATE_DISABLED);
    else lv_obj_add_state(obj, LV_STATE_DISABLED);
}

inline void sliderStyle(lv_obj_t *slider) {
    lv_obj_remove_style_all(slider);
    fill(slider, 0x524958);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, lv_color_hex(red), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_bg_color(slider, lv_color_hex(white), LV_PART_KNOB);
    lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(slider, 5, LV_PART_KNOB);
}

} // namespace tv

enum class ViewCommand {
    RefreshQr,
    Back,
    OpenPlayer,
    OpenLogin,
    OpenSettings,
    Nav,
    RecommendCard,
    RecommendLoadMore,
    RecommendRetry,
    DiscoverChip,
    DiscoverItem,
    DiscoverPlayAll,
    DiscoverRefresh,
    MineProfileAction,
    MineBanner,
    MineTile,
    MineSection,
    SubGridItem,
    MineLoadMore,
    TrackLoadMore,
    SearchInput,
    SearchType,
    SearchKeyword,
    SearchPage,
    SearchClearHistory,
    SearchResult,
    RefreshPage,
    PlayAll,
    Track,
    TurnPage,
    Control,
    Seek,
    LyricSeek,
    OpenCurrentArtist,
    ArtistChoose,
    ArtistDismiss,
    EffectsOpen,
    EffectsTab,
    EffectsChoose,
    EffectsReset,
    EffectsDismiss,
    QueueItem,
    QueueClose,
    QueueHandoff,
    QualityChoose,
    QualityDismiss,
    PureModeEnter,
    ScreenOff,
    VinylStyle,
    AutoScreenOff,
    SettingsTab,
    SettingsAction,
    CacheClose,
    CachePlay,
    CacheRemove,
    OpenMoreActions,
    MoreDismiss,
    MoreChoose,
    PlaylistTargetChoose,
    SleepTimerCycle,
    PlaylistSubscribe,
    ArtistDetailTab,
    ArtistAlbumOpen,
    ArtistAlbumsMore,
    SearchHotKeyword,
    SearchSuggestedKeyword,
};

struct ViewAction {
    ViewCommand command;
    int value = 0;
    int secondary = 0;
    uint64_t serial = 0;
};

struct LvArtwork {
    CoverRequest request;
    std::string original_url;
    int download_size = 360;
    bool bind_pending = false;
    bool always_request = false;
};

struct LvButton {
    lv_obj_t *box = nullptr;
    lv_obj_t *image = nullptr;
    lv_obj_t *label = nullptr;
    std::string icon;
};

struct LvTrack {
    lv_obj_t *box = nullptr;
    lv_obj_t *cover = nullptr;
    lv_obj_t *number = nullptr;
    LvButton playing;
    lv_obj_t *title = nullptr;
    lv_obj_t *artist = nullptr;
    lv_obj_t *duration = nullptr;
    lv_obj_t *vip = nullptr;
};

struct LvLyricRow {
    lv_obj_t *box = nullptr;
    lv_obj_t *main = nullptr;
    lv_obj_t *roman = nullptr;
    lv_obj_t *translation = nullptr;
};

struct LvDiscGroup {
    lv_obj_t *box = nullptr;
    LvButton disc;
    lv_obj_t *cover = nullptr;
};

struct LvView {
    lv_obj_t *root = nullptr;
    lv_obj_t *focus = nullptr;
    lv_obj_t *back = nullptr;
    lv_obj_t *scroll = nullptr;
    lv_obj_t *background = nullptr;
    std::map<lv_obj_t *, ViewAction> actions;
    std::map<lv_obj_t *, LvArtwork> art;
    CoverRequest atmosphere;
    std::string atmosphere_url;
    std::map<lv_obj_t *, std::string> labels;
    const layout::Grid *media_grid = nullptr;
    layout::GridWindow grid_window{0, 0};
    int grid_focus = -1;

    // Top bar
    std::array<lv_obj_t *, 5> nav{};
    std::array<lv_obj_t *, 4> tabs{};
    lv_obj_t *status_capsule = nullptr;
    lv_obj_t *top_status = nullptr;
    lv_obj_t *top_login = nullptr;
    bool top_login_visible = false;
    lv_obj_t *now_pill = nullptr;
    lv_obj_t *now_title = nullptr;
    lv_obj_t *now_art = nullptr;
    std::array<lv_obj_t *, 4> now_bars{};
    std::array<double, 4> now_levels{};

    // Recommend blocks: each row has horizontal container + cards
    std::vector<lv_obj_t *> block_rows;
    std::vector<std::vector<lv_obj_t *>> recommendations;
    lv_obj_t *load_more_btn = nullptr;
    lv_obj_t *retry_btn = nullptr;

    // Discover
    lv_obj_t *chip_bar = nullptr;
    std::vector<lv_obj_t *> discover_chips;
    std::vector<lv_obj_t *> discover_actions; // play_all, refresh
    std::vector<lv_obj_t *> cards;            // grid items / discover items / search items

    // Mine
    lv_obj_t *mine_login_btn = nullptr;
    lv_obj_t *mine_settings_btn = nullptr;
    std::vector<lv_obj_t *> mine_hero_cards;
    std::vector<lv_obj_t *> mine_dots;
    lv_obj_t *mine_carousel = nullptr;
    lv_obj_t *mine_banner_art = nullptr;
    lv_obj_t *mine_banner_note = nullptr;
    lv_obj_t *daily_art = nullptr;
    lv_obj_t *daily_title = nullptr;
    lv_obj_t *daily_subtitle = nullptr;
    std::array<lv_obj_t *, 2> sections{};
    std::array<lv_obj_t *, 6> tile_art_front{};
    std::array<lv_obj_t *, 6> tile_art_back{};
    std::array<LvButton, 6> tile_icons{};
    std::array<lv_obj_t *, 6> tile_subtitles{};

    // Search
    lv_obj_t *search_input_btn = nullptr;
    std::array<lv_obj_t *, 4> search_type_btns{};
    std::array<std::vector<lv_obj_t *>, 2> search_default_chips;
    std::vector<lv_obj_t *> search_suggest_chips;
    lv_obj_t *search_prev_btn = nullptr;
    lv_obj_t *search_next_btn = nullptr;
    lv_obj_t *search_clear_btn = nullptr;
    lv_obj_t *search_page_lbl = nullptr;

    // Settings
    std::array<lv_obj_t *, layout::settings_tabs.size()> settings_tabs{};
    std::vector<lv_obj_t *> settings_rows;
    std::vector<lv_obj_t *> settings_values;
    lv_obj_t *settings_sleep_timer = nullptr;
    lv_obj_t *settings_cache_size = nullptr;
    lv_obj_t *settings_handoff = nullptr;
    lv_obj_t *cache_scrim = nullptr;
    lv_obj_t *cache_status = nullptr;
    std::vector<lv_obj_t *> cache_choices;
    uint64_t cache_revision = UINT64_MAX;

    // Status overlay
    lv_obj_t *home_status = nullptr;
    lv_obj_t *home_status_label = nullptr;

    // Login
    lv_obj_t *qr = nullptr;
    lv_obj_t *qr_status = nullptr;
    lv_obj_t *qr_error = nullptr;
    LvButton qr_button;
    uint64_t qr_revision = UINT64_MAX;

    // Playlist detail
    lv_obj_t *cover = nullptr;
    lv_obj_t *title = nullptr;
    lv_obj_t *subtitle = nullptr;
    lv_obj_t *play_all = nullptr;
    LvButton playlist_subscribe;
    std::array<lv_obj_t *, 2> artist_detail_tabs{};
    lv_obj_t *artist_album_list = nullptr;
    std::vector<lv_obj_t *> artist_album_rows;
    LvButton artist_albums_more;
    lv_obj_t *page_label = nullptr;
    lv_obj_t *previous = nullptr;
    lv_obj_t *next = nullptr;
    std::array<LvTrack, 8> tracks{};
    int track_page = -1;
    uint64_t track_playing_id = UINT64_MAX;

    // Player
    lv_obj_t *dock = nullptr;
    lv_obj_t *top_bar = nullptr;
    lv_obj_t *player_more = nullptr;
    lv_obj_t *slider = nullptr;
    lv_obj_t *chorus_marker = nullptr;
    int chorus_x = -1;
    int chorus_width = 0;
    bool slider_drag = false;
    uint64_t slider_serial = 0;
    lv_obj_t *elapsed = nullptr;
    lv_obj_t *duration = nullptr;
    lv_obj_t *control_hint = nullptr;
    std::array<LvButton, static_cast<int>(layout::Control::Count)> controls{};
    LvButton mini_disc;
    LvButton arm;
    LvDiscGroup disc;
    LvDiscGroup outgoing_disc;
    lv_obj_t *disc_stage = nullptr;
    lv_obj_t *vinyl_status = nullptr;
    lv_obj_t *artist_btn = nullptr;
    lv_obj_t *immersive_title = nullptr;
    lv_obj_t *immersive_lyric = nullptr;
    lv_obj_t *fall_lyric_second = nullptr;
    lv_obj_t *mini_badge = nullptr;
    lv_obj_t *lyric_pane = nullptr;
    lv_obj_t *lyric_status = nullptr;
    std::vector<LvLyricRow> lyrics;
    uint64_t lyric_revision = UINT64_MAX;
    int lyric_active = -2;
    int pure_layout_step = 0;
    bool lyric_recenter = false;
    double lyric_manual_until = 0;

    lv_obj_t *more_scrim = nullptr;
    int more_kind = 0;
    std::vector<std::string> more_labels;
    std::string more_status;
    std::vector<lv_obj_t *> more_choices;
    lv_obj_t *more_timer_label = nullptr;

    lv_obj_t *artist_scrim = nullptr;
    std::vector<lv_obj_t *> artist_choices;

    lv_obj_t *quality_scrim = nullptr;
    std::array<lv_obj_t *, layout::quality_rows> quality_choices{};
    std::array<lv_obj_t *, layout::quality_rows> quality_choice_details{};
    lv_obj_t *effects_scrim = nullptr;
    std::array<lv_obj_t *, 2> effects_tabs{};
    std::array<lv_obj_t *, 2> effects_lists{};
    std::array<std::vector<lv_obj_t *>, 2> effects_choices;
    std::array<std::vector<lv_obj_t *>, 2> effects_markers;
    std::array<int, 2> effects_marked{{-1, -1}};

    // Queue Drawer
    lv_obj_t *queue_panel = nullptr;
    lv_obj_t *queue_list = nullptr;
    lv_obj_t *queue_scrim = nullptr;
    lv_obj_t *queue_close = nullptr;
    LvButton queue_handoff{};
    bool queue_visible = false;
    std::vector<lv_obj_t *> queue_rows;
    std::vector<lv_obj_t *> queue_titles;
    int queue_highlight = -1;
    uint64_t queue_revision = UINT64_MAX;
};

} // namespace ntv
