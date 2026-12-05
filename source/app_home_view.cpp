#include "app.hpp"

#include <algorithm>
#include <array>

#include "util.hpp"

namespace ntv {
namespace {

constexpr std::array<const char *, 4> nav_labels{"推荐", "发现", "我的", "搜索"};
constexpr std::array<const char *, 6> mine_labels{"最近播放", "我喜欢的", "我的歌单", "关注歌手", "收藏专辑", "收藏播单"};
constexpr std::array<const char *, 6> mine_icons{"recent", "like_filled", "playlist", "artist", "album", "podcast"};
constexpr std::array<const char *, 3> search_labels{"单曲", "歌手", "歌单"};

void scrollable(lv_obj_t *obj, lv_dir_t direction) {
    lv_obj_add_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM));
    lv_obj_set_scroll_dir(obj, direction);
    lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_all(obj, layout::scroll_padding, 0);
}

void gridLayout(LvView &view, const layout::Grid &grid, int count) {
    view.grid_cols.assign(grid.columns, grid.origin.w);
    view.grid_cols.push_back(LV_GRID_TEMPLATE_LAST);
    view.grid_rows.assign(grid.rowCount(count), grid.origin.h);
    view.grid_rows.push_back(LV_GRID_TEMPLATE_LAST);
    lv_obj_set_grid_dsc_array(view.scroll, view.grid_cols.data(), view.grid_rows.data());
    lv_obj_set_style_pad_column(view.scroll, grid.gap_x, 0);
    lv_obj_set_style_pad_row(view.scroll, grid.gap_y, 0);
}

void gridCell(lv_obj_t *obj, int index, int columns) {
    lv_obj_set_grid_cell(obj, LV_GRID_ALIGN_STRETCH, index % columns, 1,
                        LV_GRID_ALIGN_STRETCH, index / columns, 1);
}

lv_obj_t *selectedWidget(const std::vector<lv_obj_t *> &items, int selected) {
    return items.empty() ? nullptr : items[std::clamp(selected, 0, static_cast<int>(items.size()) - 1)];
}

} // namespace

lv_obj_t *App::makeSongCard(lv_obj_t *parent, SDL_Rect rect, const Song &song, ViewAction action) {
    auto *box = tv::panel(parent, rect, 17);
    tv::focusStyle(box);
    bindClick(box, action);
    const int side = std::min(rect.h - 16, 64);
    const int left = side + 22;
    const int time_width = song.duration_ms > 0 ? 68 : 0;
    makeArtwork(box, {9, (rect.h - side) / 2, side, side}, song.cover_url, 160, 12);
    makeLabel(box, {left, rect.h / 2 - 27, rect.w - left - time_width - 12, 31}, song.name, 20);
    makeLabel(box, {left, rect.h / 2 + 5, rect.w - left - time_width - 12, 24}, song.artist, 16, tv::secondary);
    if (time_width) makeLabel(box, {rect.w - time_width, rect.h / 2 - 10, time_width - 8, 24},
                              formatDuration(song.duration_ms), 15, tv::secondary, true);
    return box;
}

void App::buildTopBar(lv_obj_t *root) {
    auto *top = tv::panel(root, {0, 0, layout::width, layout::top_height}, 0, tv::bg, LV_OPA_80);
    const auto pill = layout::now_pill;
    view_.now_pill = tv::panel(top, pill, LV_RADIUS_CIRCLE, tv::glass);
    tv::focusStyle(view_.now_pill);
    bindClick(view_.now_pill, {ViewCommand::OpenPlayer});
    view_.now_art = makeArtwork(view_.now_pill, {8, 6, 42, 42}, {}, 160, LV_RADIUS_CIRCLE);
    view_.now_playing.image = lv_image_create(view_.now_pill);
    lv_obj_remove_flag(view_.now_playing.image, LV_OBJ_FLAG_CLICKABLE);
    tv::place(view_.now_playing.image, {62, 17, 20, 20});
    lv_image_set_inner_align(view_.now_playing.image, LV_IMAGE_ALIGN_STRETCH);
    lv_obj_set_style_image_recolor(view_.now_playing.image, lv_color_hex(tv::red_soft), 0);
    lv_obj_set_style_image_recolor_opa(view_.now_playing.image, LV_OPA_COVER, 0);
    setIcon(view_.now_playing, "playing");
    view_.now_title = makeLabel(view_.now_pill, {94, 14, pill.w - 108, 31}, {}, 19);
    for (int i = 0; i < 4; ++i) {
        const auto rect = layout::navigation[i];
        const auto button = makeButton(top, rect, {ViewCommand::Nav, i}, nav_labels[i]);
        view_.nav[i] = button.box;
        lv_obj_set_style_bg_opa(button.box, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(button.box, LV_OPA_50, LV_STATE_FOCUSED);
        lv_obj_set_style_text_color(button.label, lv_color_hex(i == static_cast<int>(page_) ? tv::white : tv::secondary), 0);
        view_.tabs[i] = tv::panel(button.box, {rect.w / 2 - 17, rect.h - 5, 34, 3}, 2, tv::white);
        tv::shown(view_.tabs[i], i == static_cast<int>(page_));
    }
    view_.nav[4] = makeButton(top, layout::navigation[4], {ViewCommand::OpenSettings}, {}, "settings").box;
    const auto status = layout::top_status_pill;
    view_.status_capsule = tv::panel(top, status, LV_RADIUS_CIRCLE, tv::surface);
    view_.top_status = makeLabel(view_.status_capsule, {8, 9, status.w - 16, 26}, {}, 17, tv::secondary, true);
    view_.top_login = makeButton(top, layout::top_login, {ViewCommand::OpenLogin}, "立即登录").box;
    tv::shown(view_.top_login, false);
}

void App::syncTopBar() {
    const auto state = player_.state();
    std::string label;
    if (playing_id_) {
        setArtwork(view_.now_art, cover_url_);
        label = std::string(playbackLabel(state)) + " · " + player_.title();
    } else if (resume_state_) {
        setArtwork(view_.now_art, resume_state_->song.cover_url);
        label = "继续播放 · " + resume_state_->song.name;
    } else {
        setArtwork(view_.now_art, avatar_url_);
        label = uid_ ? nickname_ : bootstrap_pending_ ? "正在同步账号…" : "立即登录";
    }
    setLabel(view_.now_title, label);
    tv::shown(view_.now_playing.image, state == Player::State::Playing);
    const int x = state == Player::State::Playing ? 94 : 62;
    if (lv_obj_get_x(view_.now_title) != x) {
        lv_obj_set_x(view_.now_title, x);
        lv_obj_set_width(view_.now_title, layout::now_pill.w - x - 12);
    }
    const int quality = active_quality_ >= 0 ? active_quality_ : settings_.quality_index;
    const bool show_login = !uid_ && (playing_id_ || resume_state_);
    if (show_login != view_.top_login_visible) {
        const auto rect = show_login ? layout::top_status_signed_out : layout::top_status_pill;
        view_.top_login_visible = show_login;
        tv::shown(view_.top_login, show_login);
        tv::place(view_.status_capsule, rect);
        lv_obj_set_width(view_.top_status, rect.w - 16);
        if (!show_login && nav_index_ == 4) nav_index_ = 5;
    }
    const char *effect = settings_.eq_preset || settings_.reverb_preset ? "音效开" : "音效关";
    const char *format = player_.cached() ? "缓存" : qualityShortLabel(quality);
    const std::string status = std::string(format) + " · " + effect;
    setLabel(view_.top_status, show_login ? status + " · " + std::string(modeLabel()).substr(0, 6)
                                         : status + " · " + modeLabel());
}

void App::buildHomeView() {
    auto *root = view_.root;
    view_.background = root;
    tv::gradient(root, 0x28303c, tv::bg);
    lv_obj_set_style_bg_grad_stop(root, 158, 0);
    buildTopBar(root);
    if (home_view_ != HomeView::Main) buildMineSubView(root);
    else {
        switch (page_) {
        case Page::Recommend: buildRecommendBody(root); break;
        case Page::Discover: buildDiscoverBody(root); break;
        case Page::Mine: buildMineBody(root); break;
        case Page::Search: buildSearchBody(root); break;
        }
    }
    if (view_.scroll) {
        lv_obj_update_layout(view_.scroll);
        const auto saved = home_scroll_.find({page_, home_view_});
        if (saved != home_scroll_.end()) lv_obj_scroll_to_y(view_.scroll, saved->second, LV_ANIM_OFF);
        lv_obj_add_event_cb(view_.scroll, &App::homeScrolled, LV_EVENT_SCROLL, this);
    }
}

void App::buildRecommendBody(lv_obj_t *root) {
    const auto greeting_box = layout::greeting_bar;
    auto *greeting = tv::panel(root, greeting_box, 0, tv::bg, LV_OPA_TRANSP);
    std::string hello = "今日推荐";
    for (const auto &block : home_blocks_) {
        if (block.showType != "GREETING") continue;
        for (const auto &card : block.cards) {
            if (card.title.empty() || card.title == "问候区" || card.title.find("VIP") != std::string::npos ||
                card.title.find("会员") != std::string::npos) continue;
            hello = card.title;
            if (uid_ && !nickname_.empty() && hello.find(nickname_) == std::string::npos) hello += "，" + nickname_;
            break;
        }
        break;
    }
    makeLabel(greeting, {7, 5, greeting_box.w - 14, 41}, hello, 30);
    view_.scroll = tv::panel(root, layout::recommend_viewport, 0, tv::bg, LV_OPA_TRANSP);
    scrollable(view_.scroll, LV_DIR_VER);
    lv_obj_set_flex_flow(view_.scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(view_.scroll, 12, 0);
    const int inner_width = layout::recommend_viewport.w - 2 * layout::scroll_padding;
    view_.recommendations.resize(home_blocks_.size());
    view_.block_rows.resize(home_blocks_.size());
    for (int i = 0; i < static_cast<int>(home_blocks_.size()); ++i) {
        const auto &block = home_blocks_[i];
        if (block.showType == "GREETING" || block.cards.empty()) continue;
        if (!block.title.empty()) makeLabel(view_.scroll, {0, 0, inner_width, 34}, block.title, 25);
        const bool hero = block.showType == "BANNER" || block.showType == "BIG_CARD";
        const bool entry = block.showType == "ENTRY";
        const bool music = block.showType == "MUSIC";
        const int w = block.showType == "BIG_CARD" ? 480 : hero ? 382 : entry ? 202 : music ? 360 : 220;
        const int h = hero ? 190 : entry ? 100 : music ? 86 : 204;
        auto *row = tv::panel(view_.scroll, {0, 0, inner_width, h + 2 * layout::scroll_padding}, 0, tv::bg, LV_OPA_TRANSP);
        view_.block_rows[i] = row;
        scrollable(row, LV_DIR_HOR);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(row, 15, 0);
        for (int j = 0; j < static_cast<int>(block.cards.size()); ++j) {
            const auto &card = block.cards[j];
            const ViewAction action{ViewCommand::RecommendCard, i, j};
            lv_obj_t *item = nullptr;
            if (card.kind == CardKind::Resume) {
                item = tv::panel(row, {0, 0, w, h}, 16, tv::surface);
                tv::focusStyle(item);
                bindClick(item, action);
                makeArtwork(item, {18, 18, 154, 154}, card.cover, 360, 12);
                makeLabel(item, {196, 34, w - 214, 28}, "继续播放", 19, tv::red_soft);
                makeLabel(item, {196, 72, w - 214, 44}, card.title, 27);
                makeLabel(item, {196, 122, w - 214, 32}, card.subtitle, 19, tv::secondary);
            } else if (music) {
                item = makeSongCard(row, {0, 0, w, h}, {card.id, card.title, card.subtitle, {}, card.cover, card.duration_ms}, action);
            } else if (entry) {
                item = makeButton(row, {0, 0, w, h}, action, {}).box;
                lv_obj_set_style_radius(item, 18, 0);
                tv::fill(item, tv::card);
                if (!card.cover.empty()) makeArtwork(item, {14, 18, 56, 56}, card.cover, 160, 14);
                else {
                    LvButton icon;
                    icon.image = lv_image_create(item);
                    tv::place(icon.image, {24, 29, 34, 34});
                    lv_image_set_inner_align(icon.image, LV_IMAGE_ALIGN_STRETCH);
                    lv_obj_remove_flag(icon.image, LV_OBJ_FLAG_CLICKABLE);
                    setIcon(icon, card.title == "排行榜" ? "toplist" : card.title == "每日推荐" ? "playlist" : "heart_mode");
                }
                makeLabel(item, {80, 36, w - 90, 36}, card.title, 20);
            } else {
                const auto badge = card.kind == CardKind::Video ? "视频" : formatPlayCount(card.play_count);
                item = makeCoverCard(row, w, h, card.cover, card.title, badge, action);
            }
            view_.recommendations[i].push_back(item);
        }
        lv_obj_update_layout(row);
        const auto saved = recommend_scroll_.find(i);
        if (saved != recommend_scroll_.end()) lv_obj_scroll_to_x(row, saved->second, LV_ANIM_OFF);
        lv_obj_add_event_cb(row, &App::recommendScrolled, LV_EVENT_SCROLL, this);
    }
    const bool has_cards = std::any_of(view_.recommendations.begin(), view_.recommendations.end(),
                                       [](const auto &row) { return !row.empty(); });
    if (home_loading_ || home_failed_ || !has_cards) {
        const auto status = home_loading_ ? "正在加载推荐…" : home_failed_
            ? (home_error_.empty() ? "推荐加载失败" : home_error_) : "暂无推荐内容";
        const int width = inner_width;
        const int y = has_cards ? 21 : 140;
        auto *panel = tv::panel(view_.scroll, {0, 0, width, y + 115}, 0, tv::bg, LV_OPA_TRANSP);
        if (home_loading_) {
            auto *indicator = lv_spinner_create(panel);
            tv::place(indicator, {width / 2 - 15, y, 30, 30});
            lv_obj_set_style_arc_color(indicator, lv_color_hex(tv::red), LV_PART_INDICATOR);
            makeLabel(panel, {24, y + 44, width - 48, 42}, status, 21, tv::secondary, true);
        } else {
            makeLabel(panel, {24, y, width - 48, 42}, status, 22, tv::secondary, true);
            if (home_next_tokens_.empty())
                view_.retry_btn = makeButton(panel, {width / 2 - 84, y + 52, 168, 48},
                    {ViewCommand::RecommendRetry}, "重新加载", "refresh").box;
        }
    }
    if (!home_next_tokens_.empty()) {
        view_.load_more_btn = makeButton(view_.scroll, {0, 0, 168, 48}, {ViewCommand::RecommendLoadMore},
            home_loading_ ? "加载中…" : "加载更多").box;
        tv::enabled(view_.load_more_btn, !home_loading_);
    }
}

void App::syncRecommendResume() {
    auto &block = home_blocks_.front();
    const uint64_t id = playing_id_ ? playing_id_ : resume_state_ ? resume_state_->song.id : 0;
    if (id == (block.cards.empty() ? 0 : block.cards.front().id)) return;
    block = {};
    if (id) {
        const auto &song = playing_id_ ? play_queue_[playing_index_] : resume_state_->song;
        block.showType = "BIG_CARD";
        HomeCard card;
        card.kind = CardKind::Resume;
        card.id = id;
        card.title = song.name;
        card.subtitle = song.artist;
        card.cover = song.cover_url;
        block.cards.push_back(std::move(card));
    }
    ++ui_revision_;
}

void App::buildDiscoverBody(lv_obj_t *root) {
    view_.chip_bar = tv::panel(root, layout::discover_chips, 0, tv::bg, LV_OPA_TRANSP);
    scrollable(view_.chip_bar, LV_DIR_HOR);
    lv_obj_set_flex_flow(view_.chip_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(view_.chip_bar, 12, 0);
    for (int i = 0; i < static_cast<int>(discover_categories.size()); ++i) {
        const int width = std::clamp(measureTextWidth(lv_font_.font(17), discover_categories[i]) + 32, 78, 148);
        view_.discover_chips.push_back(makeButton(view_.chip_bar, {0, 0, width, 42}, {ViewCommand::DiscoverChip, i},
            discover_categories[i], nullptr, i == discover_chip_).box);
    }
    lv_obj_update_layout(view_.chip_bar);
    lv_obj_scroll_to_view(view_.discover_chips[discover_chip_focus_], LV_ANIM_OFF);
    auto box = layout::discover_viewport;
    if (discover_chip_ == 1 || discover_chip_ == 3) {
        view_.discover_actions.push_back(makeButton(root, {box.x, box.y, 182, 47},
            {ViewCommand::DiscoverPlayAll}, "播放全部", "play", true).box);
        view_.discover_actions.push_back(makeButton(root, {box.x + 192, box.y, 198, 47},
            {ViewCommand::DiscoverRefresh}, "换一批 [" + std::to_string(discover_batch_) + "]", "refresh").box);
        tv::enabled(view_.discover_actions[0], !discover_songs_.empty() && !discover_loading_);
        tv::enabled(view_.discover_actions[1], !discover_loading_);
        if (discover_chip_ == 1 && !uid_ && discover_songs_.empty() && !discover_loading_) {
            view_.discover_actions.push_back(makeButton(root, {box.x + 402, box.y, 152, 47},
                {ViewCommand::OpenLogin}, "立即登录").box);
        }
        box.y += 59;
        box.h -= 59;
    }
    const bool songs = discover_chip_ == 1 || discover_chip_ == 3;
    const int count = static_cast<int>(songs ? discover_songs_.size() : discover_playlists_.size());
    if (discover_loading_ || !discover_error_.empty() || !count) {
        makeLabel(root, {box.x, box.y + (count && !discover_loading_ ? 0 : 75), box.w, 40},
                  discover_loading_ ? "正在加载…" : discover_error_.empty() ? "暂无内容" : discover_error_, 22, tv::secondary, true);
        if (!discover_loading_ && !count && !songs) {
            view_.retry_btn = makeButton(root, {548, box.y + 130, 184, 48}, {ViewCommand::RefreshPage}, "重试", "refresh").box;
        }
        if (discover_loading_ || !count) return;
        box.y += 44;
        box.h -= 44;
    }
    const auto grid = songs ? layout::song_grid : layout::cover_grid;
    view_.scroll = tv::panel(root, box, 0, tv::bg, LV_OPA_TRANSP);
    scrollable(view_.scroll, LV_DIR_VER);
    gridLayout(view_, grid, count);
    for (int i = 0; i < count; ++i) {
        const ViewAction action{ViewCommand::DiscoverItem, i};
        auto *item = songs ? makeSongCard(view_.scroll, {0, 0, grid.origin.w, grid.origin.h}, discover_songs_[i], action)
            : makeCoverCard(view_.scroll, grid.origin.w, grid.origin.h, discover_playlists_[i].cover_url,
                            discover_playlists_[i].name, formatPlayCount(discover_playlists_[i].play_count), action);
        gridCell(item, i, grid.columns);
        view_.cards.push_back(item);
    }
}

void App::buildMineBody(lv_obj_t *root) {
    const auto rect = layout::mine_profile;
    auto *profile = tv::panel(root, rect, 20, tv::glass);
    tv::fill(profile, tv::surface);
    makeArtwork(profile, {22, 27, 118, 118}, avatar_url_, 360, LV_RADIUS_CIRCLE);
    makeLabel(profile, {159, 21, 337, 42}, uid_ ? nickname_ : bootstrap_pending_ ? "正在同步账号…" : "未登录", 27);
    if (uid_) {
        makeLabel(profile, {160, 67, 208, 26}, "UID " + std::to_string(uid_), 16, tv::secondary);
        auto *badge = tv::panel(profile, {372, 65, 121, 28}, 14, 0x633a51);
        makeLabel(badge, {3, 3, 115, 22}, vip_text_.empty() ? "普通会员" : vip_text_, 15, tv::white, true);
    }
    view_.mine_login_btn = makeButton(profile, {159, 108, 158, 46}, {ViewCommand::MineProfileAction},
        uid_ ? "退出登录" : "立即登录", uid_ ? "logout" : nullptr, !uid_).box;
    view_.mine_settings_btn = makeButton(profile, {507, 17, 48, 48}, {ViewCommand::OpenSettings}, {}, "settings").box;

    const auto area = layout::mine_banner;
    auto *hero = view_.mine_carousel = tv::panel(root, area, 0, tv::bg, LV_OPA_TRANSP);
    scrollable(hero, LV_DIR_HOR);
    lv_obj_set_scroll_snap_x(hero, LV_SCROLL_SNAP_START);
    lv_obj_add_flag(hero, LV_OBJ_FLAG_SCROLL_ONE);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(hero, 2 * layout::scroll_padding, 0);
    const int slide_w = area.w - 2 * layout::scroll_padding;
    const int slide_h = area.h - 2 * layout::scroll_padding;
    if (resume_state_ || playing_id_) {
        auto *item = tv::panel(hero, {0, 0, slide_w, slide_h}, 16, tv::surface);
        tv::focusStyle(item);
        bindClick(item, {ViewCommand::OpenPlayer});
        view_.mine_hero_cards.push_back(item);
        view_.mine_banner_art = makeArtwork(item, {16, 12, 134, 134}, {}, 360, 12);
        makeLabel(item, {170, 34, slide_w - 191, 30}, "继续播放", 19, tv::red_soft);
        view_.mine_banner_note = makeLabel(item, {170, 70, slide_w - 191, 56}, {}, 28);
    }
    for (int i = 0; i < static_cast<int>(mine_banners_.size()); ++i) {
        const auto &banner = mine_banners_[i];
        view_.mine_hero_cards.push_back(makeCoverCard(hero, slide_w, slide_h, banner.pic_url,
            banner.title, {}, {ViewCommand::MineBanner, i}));
    }
    view_.mine_hero_cards.push_back(makeCoverCard(hero, slide_w, slide_h,
        daily_.empty() ? std::string{} : daily_.front().cover_url, "每日推荐", {}, {ViewCommand::MineBanner, -1}));
    const int slides = static_cast<int>(view_.mine_hero_cards.size());
    mine_banner_index_ = std::clamp(mine_banner_index_, 0, slides - 1);
    lv_obj_update_layout(hero);
    lv_obj_scroll_to_x(hero, mine_banner_index_ * area.w, LV_ANIM_OFF);
    mine_banner_at_ = clockSeconds() + 7.0;
    if (slides > 1) {
        const auto dots = layout::mine_banner_dots;
        const int first = dots.x + (dots.w - slides * 16 + 8) / 2;
        for (int index = 0; index < slides; ++index) {
            view_.mine_dots.push_back(tv::panel(root, {first + index * 16, dots.y + 1, 8, 8},
                                                LV_RADIUS_CIRCLE, tv::muted));
        }
    }

    for (int i = 0; i < 6; ++i) {
        const auto cell = layout::mine_tiles.cell(i, 0);
        auto *tile = tv::panel(root, cell, 20);
        tv::fill(tile, tv::surface);
        tv::focusStyle(tile);
        bindClick(tile, {ViewCommand::MineTile, i});
        view_.cards.push_back(tile);
        makeLabel(tile, {22, 49, 197, 44}, mine_labels[i], 26);
        view_.tile_subtitles[i] = makeLabel(tile, {22, 103, 197, 32}, {}, 18, tv::secondary);
        auto *icon_base = tv::panel(tile, {245, 39, 109, 109}, 20, tv::glass);
        auto &icon = view_.tile_icons[i];
        icon.box = icon_base;
        icon.image = lv_image_create(icon_base);
        lv_obj_remove_flag(icon.image, LV_OBJ_FLAG_CLICKABLE);
        tv::place(icon.image, {30, 30, 49, 49});
        lv_image_set_inner_align(icon.image, LV_IMAGE_ALIGN_STRETCH);
        setIcon(icon, mine_icons[i]);
        view_.tile_art_back[i] = makeArtwork(tile, {236, 52, 93, 93}, {}, 160, 15);
        view_.tile_art_front[i] = makeArtwork(tile, {256, 36, 100, 100}, {}, 160, 15);
        lv_obj_set_style_border_width(lv_obj_get_parent(view_.tile_art_front[i]), 2, 0);
        lv_obj_set_style_border_color(lv_obj_get_parent(view_.tile_art_front[i]), lv_color_hex(tv::glass), 0);
        lv_obj_set_style_border_side(lv_obj_get_parent(view_.tile_art_front[i]), LV_BORDER_SIDE_FULL, 0);
    }
}

void App::buildMineSubView(lv_obj_t *root) {
    if (home_view_ == HomeView::Playlists) {
        for (int i = 0; i < 2; ++i) {
            view_.sections[i] = makeButton(root, layout::mine_sections[i], {ViewCommand::MineSection, i},
                i == 0 ? "创建的歌单" : "收藏的歌单", nullptr, i == mine_section_).box;
        }
    } else {
        const auto *title = home_view_ == HomeView::Artists ? mine_labels[3] :
                            home_view_ == HomeView::Albums ? mine_labels[4] : mine_labels[5];
        makeLabel(root, {48, 106, 650, 44}, title, 28);
    }
    view_.back = makeButton(root, {1099, 104, 131, 48}, {ViewCommand::Back}, "返回", "back").box;
    const auto &grid = activeSubGrid();
    const int count = subGridCount();
    const bool loading = mine_loading_;
    if (loading || !count) {
        makeLabel(root, {135, 279, 1010, 60}, loading ? "正在加载…" : mine_error_.empty() ? "这里暂时没有内容" : mine_error_,
                  23, tv::secondary, true);
        if (!loading && !mine_error_.empty()) {
            view_.retry_btn = makeButton(root, {548, 349, 184, 48}, {ViewCommand::RefreshPage}, "重试", "refresh").box;
        }
        return;
    }
    view_.scroll = tv::panel(root, {grid.origin.x, grid.origin.y, 1184, 540}, 0, tv::bg, LV_OPA_TRANSP);
    scrollable(view_.scroll, LV_DIR_VER);
    gridLayout(view_, grid, count);
    for (int i = 0; i < count; ++i) {
        const ViewAction action{ViewCommand::SubGridItem, i};
        lv_obj_t *item;
        if (home_view_ == HomeView::Artists) {
            item = tv::panel(view_.scroll, {0, 0, grid.origin.w, grid.origin.h}, 18);
            tv::focusStyle(item);
            bindClick(item, action);
            makeArtwork(item, {17, 13, 146, 146}, artists_[i].avatar, 360, LV_RADIUS_CIRCLE);
            makeLabel(item, {9, 172, grid.origin.w - 18, 37}, artists_[i].name, 21, tv::white, true);
        } else {
            const auto &list = home_view_ == HomeView::Albums ? albums_[i] :
                               home_view_ == HomeView::Voices ? voices_[i] : mineSectionPlaylists()[i];
            item = makeCoverCard(view_.scroll, grid.origin.w, grid.origin.h, list.cover_url, list.name,
                                 formatPlayCount(list.play_count), action);
        }
        gridCell(item, i, grid.columns);
        view_.cards.push_back(item);
    }
}

void App::buildSearchBody(lv_obj_t *root) {
    const auto input = search_keyword_.empty() ? search_default_kw_.empty() ? "搜索音乐" : search_default_kw_ : search_keyword_;
    view_.search_input_btn = makeButton(root, layout::search_bar, {ViewCommand::SearchInput}, input, "search").box;
    for (int i = 0; i < 3; ++i) {
        view_.search_type_btns[i] = makeButton(root, layout::search_types[i], {ViewCommand::SearchType, i},
            search_labels[i], nullptr, i == static_cast<int>(search_tab_)).box;
    }
    if (search_keyword_.empty()) {
        int y = 178;
        auto addChips = [&](const std::vector<std::string> &words, const char *label, int group) {
            if (words.empty()) return;
            makeLabel(root, {48, y, 580, 34}, label, 24);
            y += 44;
            int x = 48;
            for (int i = 0; i < static_cast<int>(words.size()); ++i) {
                const int width = std::clamp(measureTextWidth(lv_font_.font(17), words[i]) + 35, 96, 245);
                if (x + width > 1232) { x = 48; y += 59; }
                view_.search_chips.push_back(makeButton(root, {x, y, width, 47}, {ViewCommand::SearchKeyword, i, group}, words[i]).box);
                x += width + 13;
            }
            y += 75;
        };
        if (!search_history_.empty()) {
            view_.search_clear_btn = makeButton(root, {1032, y - 6, 200, 40}, {ViewCommand::SearchClearHistory}, "清空搜索历史").box;
            addChips(search_history_, "搜索历史", 0);
        }
        if (!search_default_kw_.empty()) addChips({search_default_kw_}, "推荐热词", 1);
        return;
    }
    const bool songs = search_tab_ == SearchTab::Songs;
    const bool artists = search_tab_ == SearchTab::Artists;
    const int count = static_cast<int>(songs ? search_songs_.size() : artists ? search_artists_.size() : search_playlists_.size());
    view_.search_prev_btn = makeButton(root, layout::search_prev, {ViewCommand::SearchPage, -1}, "上页").box;
    view_.search_next_btn = makeButton(root, layout::search_next, {ViewCommand::SearchPage, 1}, "下页").box;
    auto label = layout::search_page_label;
    label.y += 13;
    const std::string unit = songs ? "首" : artists ? "位" : "个";
    const auto page_text = search_loading_ ? "正在搜索…" : count > 0 ?
        "第 " + std::to_string(search_offset_ + 1) + "–" + std::to_string(search_offset_ + count) + ' ' + unit +
        " / 共 " + std::to_string(std::max(search_total_, search_offset_ + count)) + ' ' + unit : "无结果";
    view_.search_page_lbl = makeLabel(root, label, page_text, 15, tv::secondary, true);
    tv::enabled(view_.search_prev_btn, !search_loading_ && search_offset_ > 0);
    tv::enabled(view_.search_next_btn, !search_loading_ && search_offset_ + search_page_size < std::min(search_total_, search_offset_limit));
    if (search_loading_ || !count) {
        makeLabel(root, {140, 276, 1000, 45}, search_loading_ ? "正在搜索…" : search_error_.empty() ? "没有找到相关结果" : search_error_,
                  22, tv::secondary, true);
        if (!search_loading_ && !search_error_.empty()) {
            view_.retry_btn = makeButton(root, {548, 341, 184, 48}, {ViewCommand::RefreshPage}, "重试", "refresh").box;
        }
        return;
    }
    const auto grid = songs ? layout::song_grid : layout::cover_grid;
    view_.scroll = tv::panel(root, layout::search_viewport, 0, tv::bg, LV_OPA_TRANSP);
    scrollable(view_.scroll, LV_DIR_VER);
    gridLayout(view_, grid, count);
    for (int i = 0; i < count; ++i) {
        const ViewAction action{ViewCommand::SearchResult, i};
        auto *item = songs ? makeSongCard(view_.scroll, {0, 0, grid.origin.w, grid.origin.h}, search_songs_[i], action) :
            artists ? makeCoverCard(view_.scroll, grid.origin.w, grid.origin.h, search_artists_[i].avatar,
                                    search_artists_[i].name, {}, action) :
            makeCoverCard(view_.scroll, grid.origin.w, grid.origin.h, search_playlists_[i].cover_url,
                          search_playlists_[i].name, formatPlayCount(search_playlists_[i].play_count), action);
        gridCell(item, i, grid.columns);
        view_.cards.push_back(item);
    }
}

void App::syncHomeView() {
    syncTopBar();
    if (page_ == Page::Recommend) setAtmosphere(view_.background, recommendHeroCover(), 360);
    if (home_view_ == HomeView::Main && page_ == Page::Mine) {
        setAtmosphere(view_.background, profile_bg_url_, 360);
        auto *hero = view_.mine_banner_art;
        const bool can_resume = playing_id_ || resume_state_;
        if (can_resume != (hero != nullptr)) { ++ui_revision_; return; }
        if (hero) {
            setArtwork(hero, playing_id_ ? cover_url_ : resume_state_->song.cover_url);
            setLabel(view_.mine_banner_note, playing_id_ ? player_.title() : resume_state_->song.name);
        }
        const int slides = static_cast<int>(view_.mine_hero_cards.size());
        const int slide_width = layout::mine_banner.w;
        const bool focused = !nav_focused_ && mine_zone_ == 0 && mine_top_idx_ >= 2;
        const double now = clockSeconds();
        if (focused || lv_port_.touchActive()) mine_banner_at_ = now + 7.0;
        if (!focused && slides > 1 && now >= mine_banner_at_) {
            mine_banner_index_ = (mine_banner_index_ + 1) % slides;
            lv_obj_scroll_to_x(view_.mine_carousel, mine_banner_index_ * slide_width, LV_ANIM_ON);
            mine_banner_at_ = now + 7.0;
        }
        const int visible_slide = std::clamp((lv_obj_get_scroll_x(view_.mine_carousel) + slide_width / 2) /
                                            slide_width, 0, slides - 1);
        if (!lv_obj_is_scrolling(view_.mine_carousel)) mine_banner_index_ = visible_slide;
        for (int i = 0; i < static_cast<int>(view_.mine_dots.size()); ++i) {
            const auto color = lv_color_hex(i == visible_slide ? tv::white : tv::muted);
            auto *dot = view_.mine_dots[i];
            if (!lv_color_eq(lv_obj_get_style_bg_color(dot, LV_PART_MAIN), color))
                lv_obj_set_style_bg_color(dot, color, 0);
        }
        std::array<std::vector<std::string>, 6> covers;
        auto collect = [](auto &out, const auto &items, auto get) {
            for (const auto &item : items) {
                const auto &url = get(item);
                if (!url.empty() && std::find(out.begin(), out.end(), url) == out.end()) out.push_back(url);
                if (out.size() == 2) break;
            }
        };
        collect(covers[0], recent_, [](const Song &song) -> const auto & { return song.cover_url; });
        covers[1] = liked_covers_;
        const auto coverOf = [](const Playlist &list) -> const auto & { return list.cover_url; };
        collect(covers[2], created_, coverOf);
        if (covers[2].size() < 2) collect(covers[2], collected_, coverOf);
        collect(covers[3], artists_, [](const Artist &artist) -> const auto & { return artist.avatar; });
        collect(covers[4], albums_, coverOf);
        collect(covers[5], voices_, coverOf);
        const std::array<std::string, 6> subtitles{
            recent_.empty() ? "暂无记录" : std::to_string(recent_.size()) + " 首歌曲",
            uid_ ? std::to_string(liked_track_count_) + " 首歌曲" : "登录后同步",
            uid_ ? std::to_string(created_.size()) + " 个创建的歌单" : "登录后查看",
            artists_.empty() ? "查看关注" : std::to_string(artists_.size()) + " 位歌手",
            albums_.empty() ? "查看收藏" : std::to_string(albums_.size()) + " 张专辑",
            voices_.empty() ? "查看收藏" : std::to_string(voices_.size()) + " 个播单",
        };
        for (size_t i = 0; i < covers.size(); ++i) {
            const auto apply = [&](lv_obj_t *img, size_t layer) {
                const auto url = layer < covers[i].size() ? covers[i][layer] : std::string{};
                const auto key = sizedImageUrl(url, 160);
                const bool ready = !key.empty() && assets_.hasImage(key);
                if (!ready) requestCover(key);
                setArtwork(img, url);
                tv::shown(lv_obj_get_parent(img), ready);
                return ready;
            };
            const bool front = apply(view_.tile_art_front[i], 0);
            const bool back = apply(view_.tile_art_back[i], 1);
            tv::shown(view_.tile_icons[i].box, !front && !back);
            setLabel(view_.tile_subtitles[i], subtitles[i]);
        }
    }

    lv_obj_t *focus = nullptr;
    if (nav_focused_) {
        focus = nav_index_ < 0 ? view_.now_pill : nav_index_ == 4 ? view_.top_login : view_.nav[std::min(nav_index_, 4)];
    } else if (home_view_ != HomeView::Main) {
        focus = mine_sections_focused_ && home_view_ == HomeView::Playlists ? view_.sections[mine_section_] :
                view_.cards.empty() ? view_.retry_btn ? view_.retry_btn : view_.back : selectedWidget(view_.cards, subGridSel());
    } else {
        switch (page_) {
        case Page::Recommend:
            if (rec_load_more_focused_) focus = view_.load_more_btn ? view_.load_more_btn : view_.retry_btn;
            if (!focus && rec_block_ >= 0 && rec_block_ < static_cast<int>(view_.recommendations.size())) {
                focus = selectedWidget(view_.recommendations[rec_block_], rec_card_[rec_block_]);
            }
            if (!focus && !rec_load_more_focused_) {
                const auto first = std::find_if(view_.recommendations.begin(), view_.recommendations.end(),
                                                [](const auto &row) { return !row.empty(); });
                if (first != view_.recommendations.end()) {
                    rec_block_ = static_cast<int>(first - view_.recommendations.begin());
                    focus = selectedWidget(*first, rec_card_[rec_block_]);
                }
            }
            if (!focus) focus = view_.retry_btn;
            break;
        case Page::Discover:
            focus = discover_zone_ == 0 ? selectedWidget(view_.discover_chips, discover_chip_focus_) :
                    discover_zone_ == 1 ? selectedWidget(view_.discover_actions, discover_action_idx_) : selectedWidget(view_.cards, discover_sel_);
            if (!focus && discover_zone_ == 2) focus = view_.retry_btn;
            if (!focus) focus = selectedWidget(view_.discover_chips, discover_chip_focus_);
            break;
        case Page::Mine:
            focus = mine_zone_ ? selectedWidget(view_.cards, mine_tile_sel_) :
                    mine_top_idx_ == 0 ? view_.mine_login_btn : mine_top_idx_ == 1 ? view_.mine_settings_btn :
                    selectedWidget(view_.mine_hero_cards, mine_top_idx_ - 2);
            break;
        case Page::Search: {
            const std::array<lv_obj_t *, 7> top{view_.search_input_btn, view_.search_type_btns[0], view_.search_type_btns[1],
                view_.search_type_btns[2], view_.search_prev_btn, view_.search_next_btn, view_.search_clear_btn};
            if (search_zone_) focus = selectedWidget(search_keyword_.empty() ? view_.search_chips : view_.cards, search_sel_);
            if (!focus && search_zone_) focus = view_.retry_btn;
            if (!focus) focus = top[search_top_idx_] ? top[search_top_idx_] : view_.search_input_btn;
            break;
        }
        }
    }
    focusView(focus, !nav_focused_);
}

void App::homeScrolled(lv_event_t *event) {
    auto &app = *static_cast<App *>(lv_event_get_user_data(event));
    if (!app.refreshing_view_) {
        app.home_scroll_[{app.page_, app.home_view_}] = std::max(0, lv_obj_get_scroll_y(lv_event_get_current_target_obj(event)));
    }
}

void App::recommendScrolled(lv_event_t *event) {
    auto &app = *static_cast<App *>(lv_event_get_user_data(event));
    if (app.refreshing_view_) return;
    auto *row = lv_event_get_current_target_obj(event);
    const auto found = std::find(app.view_.block_rows.begin(), app.view_.block_rows.end(), row);
    if (found != app.view_.block_rows.end()) {
        app.recommend_scroll_[static_cast<int>(found - app.view_.block_rows.begin())] = std::max(0, lv_obj_get_scroll_x(row));
    }
}

} // namespace ntv
