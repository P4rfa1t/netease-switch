#include "app.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "util.hpp"

namespace ntv {
namespace {

constexpr std::array<const char *, 4> nav_labels{"推荐", "发现", "我的", "搜索"};
constexpr std::array<const char *, layout::mine_tile_count> mine_labels{
    "最近播放", "我喜欢的", "我的歌单", "关注歌手", "收藏专辑", "收藏播单", "音乐云盘"
};
constexpr std::array<const char *, 6> mine_icons{"recent", "like_filled", "playlist", "artist", "album", "podcast"};
constexpr std::array<const char *, 4> search_labels{"综合", "单曲", "歌手", "歌单"};

std::string dailyRecommendationEyebrow() {
    const auto now = std::time(nullptr);
    if (const auto *date = std::localtime(&now)) {
        char text[32];
        if (std::strftime(text, sizeof(text), "今日专属 · %m/%d", date)) return text;
    }
    return "今日专属";
}

void scrollable(lv_obj_t *obj, lv_dir_t direction) {
    lv_obj_add_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM));
    lv_obj_set_scroll_dir(obj, direction);
    lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_all(obj, layout::scroll_padding, 0);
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
    auto *cover = makeArtwork(box, {9, (rect.h - side) / 2, side, side}, song.cover_url, 160, 12);
    if (!song.playable) lv_obj_set_style_opa(cover, LV_OPA_50, 0);
    const bool vip = tv::vipSong(song.fee);
    const int text_width = rect.w - left - time_width - 12;
    makeLabel(box, {left, rect.h / 2 - 27, text_width, 31}, song.name, 20, song.playable ? tv::white : tv::muted);
    makeLabel(box, {left, rect.h / 2 + 5, text_width - (vip ? 48 : 0), 24}, song.artist, 16,
              song.playable ? tv::secondary : tv::muted);
    if (vip) {
        auto *badge = makeLabel(box, {left + text_width - 42, rect.h / 2 + 5, 42, 22}, "VIP", 14, tv::red_soft, true);
        tv::fill(badge, 0x4e2836);
        lv_obj_set_style_radius(badge, 7, 0);
    }
    if (time_width) makeLabel(box, {rect.w - time_width, rect.h / 2 - 10, time_width - 8, 24},
                              formatDuration(song.duration_ms), 15, song.playable ? tv::secondary : tv::muted, true);
    return box;
}

void App::buildTopBar(lv_obj_t *root) {
    auto *top = tv::panel(root, {0, 0, layout::width, layout::top_height}, 0, tv::bg, LV_OPA_80);
    const auto pill = layout::now_pill;
    view_.now_pill = tv::panel(top, pill, LV_RADIUS_CIRCLE, tv::glass);
    tv::focusStyle(view_.now_pill);
    bindClick(view_.now_pill, {ViewCommand::OpenPlayer});
    auto *clip = tv::panel(view_.now_pill, layout::now_art_clip, 0, tv::glass, LV_OPA_TRANSP);
    lv_obj_remove_flag(clip, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    view_.now_art = makeArtwork(clip, layout::now_art, {}, 160, LV_RADIUS_CIRCLE);
    constexpr auto meter = layout::now_meter;
    for (int i = 0; i < static_cast<int>(view_.now_bars.size()); ++i) {
        view_.now_bars[i] = tv::panel(view_.now_pill, {meter.x + 1 + 5 * i, meter.y + 16, 3, 4},
                                     LV_RADIUS_CIRCLE, tv::red_soft);
        view_.now_levels[i] = 4;
    }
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
    const int status_line = lv_font_.font(17)->line_height;
    view_.top_status = makeLabel(view_.status_capsule, {8, (status.h - status_line) / 2, status.w - 16, status_line},
                                 {}, 17, tv::secondary, true);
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
    const double now = clockSeconds();
    const bool playing = state == Player::State::Playing && playing_id_;
    if (home_art_serial_ != committed_play_serial_) {
        home_art_serial_ = committed_play_serial_;
        home_art_angle_ = 0;
        home_motion_at_ = now;
    }
    const bool artwork = playing_id_ && assets_.hasBoundImage(view_.now_art);
    const double elapsed = now - home_motion_at_;
    if (elapsed >= 0.05) {
        home_motion_at_ = now;
        if (playing && artwork) home_art_angle_ = std::fmod(home_art_angle_ + 22 * std::min(elapsed, 0.08), 360);
        const uint32_t meter = playing ? player_.meter() : 0;
        for (std::size_t i = 0; i < view_.now_bars.size(); ++i) {
            auto *bar = view_.now_bars[i];
            auto &level = view_.now_levels[i];
            const double target = 4 + 16.0 * ((meter >> (8 * i)) & 255) / 255;
            level += (target - level) * (target > level ? 0.75 : 0.32);
            const int height = static_cast<int>(std::lround(level));
            const int y = layout::now_meter.y + 20 - height;
            if (lv_obj_get_style_height(bar, LV_PART_MAIN) != height) lv_obj_set_height(bar, height);
            if (lv_obj_get_style_y(bar, LV_PART_MAIN) != y) lv_obj_set_y(bar, y);
        }
    }
    const int rotation = artwork ? static_cast<int>(std::lround(10 * home_art_angle_)) % 3600 : 0;
    if (lv_image_get_rotation(view_.now_art) != rotation) lv_image_set_rotation(view_.now_art, rotation);
    const int quality = active_quality_ >= 0 ? active_quality_ : settings_.quality_index;
    const bool show_login = !uid_ && (playing_id_ || resume_state_);
    if (show_login != view_.top_login_visible) {
        const auto rect = show_login ? layout::top_status_signed_out : layout::top_status_pill;
        view_.top_login_visible = show_login;
        tv::shown(view_.top_login, show_login);
        tv::place(view_.status_capsule, rect);
        const auto *font = lv_font_.font(show_login ? 15 : 17);
        lv_obj_set_style_text_font(view_.top_status, font, 0);
        tv::place(view_.top_status, {8, (rect.h - font->line_height) / 2, rect.w - 16, font->line_height});
        if (!show_login && nav_index_ == 4) nav_index_ = 5;
    }
    const char *effect = settings_.eq_preset || settings_.reverb_preset ? "音效开" : "音效关";
    const char *format = player_.cached() ? "缓存" : qualityShortLabel(quality);
    setLabel(view_.top_status, std::string(format) + " · " + effect + " · " + modeLabel());
}

void App::buildHomeView() {
    auto *root = view_.root;
    view_.background = root;
    tv::gradient(root, 0x28303c, tv::bg);
    const bool mine_main = page_ == Page::Mine && home_view_ == HomeView::Main;
    const int gradient_stop = mine_main ? 158 : layout::recommend_viewport.y * 255 / layout::height;
    lv_obj_set_style_bg_grad_stop(root, gradient_stop, 0);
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
    view_.scroll = tv::panel(root, layout::recommend_viewport, 0, tv::bg);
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
        const bool big = block.showType == "BIG_CARD";
        const auto is_daily = [](const HomeCard &card) { return card.title == "每日推荐"; };
        const bool banner = block.showType == "BANNER" || (big && (block.title == "每日推荐" ||
            std::any_of(block.cards.begin(), block.cards.end(), is_daily)));
        const bool resume = block.cards.size() == 1 && block.cards.front().kind == CardKind::Resume;
        const bool entry = block.showType == "ENTRY";
        const bool music = block.showType == "MUSIC";
        const int w = big ? 480 : entry ? 202 : music ? 360 : 220;
        const int h = resume ? layout::recommend_resume.box.h : banner ? layout::recommend_banner.box.h :
            big ? 190 : entry ? 100 : music ? 86 : 204;
        auto *row = tv::panel(view_.scroll, {0, 0, inner_width, h + 2 * layout::scroll_padding}, 0, tv::bg, LV_OPA_TRANSP);
        view_.block_rows[i] = row;
        scrollable(row, LV_DIR_HOR);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(row, 15, 0);
        for (int j = 0; j < static_cast<int>(block.cards.size()); ++j) {
            const auto &card = block.cards[j];
            const ViewAction action{ViewCommand::RecommendCard, i, j};
            lv_obj_t *item = nullptr;
            const bool continuation = card.kind == CardKind::Resume;
            if (continuation || banner) {
                const auto &geometry = continuation ? layout::recommend_resume : layout::recommend_banner;
                const std::string badge = card.kind == CardKind::Video ? "视频" : formatPlayCount(card.play_count);
                const bool daily = !continuation && is_daily(card);
                const std::string eyebrow = continuation ? "继续播放" : daily ? dailyRecommendationEyebrow() :
                    badge.empty() ? "精选推荐" : badge;
                const auto subtitle = daily && card.subtitle.empty() ? "符合你口味的新鲜好歌" : card.subtitle;
                item = tv::panel(row, geometry.box, 16, tv::surface);
                tv::focusStyle(item);
                bindClick(item, action);
                makeArtwork(item, geometry.cover, card.cover, 160, 12);
                makeLabel(item, geometry.eyebrow, eyebrow, 16, tv::red_soft);
                makeLabel(item, geometry.title, card.title, 22);
                makeLabel(item, geometry.subtitle, subtitle, 16, tv::secondary);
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
    view_.scroll = tv::panel(root, box, 0, tv::bg);
    scrollable(view_.scroll, LV_DIR_VER);
    buildMediaGrid(songs ? layout::song_grid : layout::cover_grid, count);
}

void App::buildMineBody(lv_obj_t *root) {
    const auto rect = layout::mine_profile;
    auto *profile = tv::panel(root, rect, 20, tv::glass);
    tv::fill(profile, tv::surface);
    makeArtwork(profile, {22, 27, 118, 118}, avatar_url_, 360, LV_RADIUS_CIRCLE);
    makeLabel(profile, {159, 21, 337, 42}, uid_ ? nickname_ : bootstrap_pending_ ? "正在同步账号…" : "未登录", 27);
    if (uid_) {
        const auto &summary = vip_summary_.empty() ? vip_text_ : vip_summary_;
        makeLabel(profile, {160, 65, 398, 28}, summary, 16, tv::red_soft);
        makeLabel(profile, {160, 118, 220, 27}, "UID " + std::to_string(uid_), 16, tv::secondary);
    }
    view_.mine_login_btn = makeButton(profile, {uid_ ? 397 : 159, 108, 158, 46}, {ViewCommand::MineProfileAction},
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
    auto *daily = tv::panel(hero, {0, 0, slide_w, slide_h}, 16, tv::surface);
    tv::focusStyle(daily);
    bindClick(daily, {ViewCommand::MineBanner, -1});
    view_.mine_hero_cards.push_back(daily);
    view_.daily_art = makeArtwork(daily, {16, 12, 134, 134}, {}, 360, 12);
    makeLabel(daily, {170, 24, slide_w - 191, 28}, "每日推荐", 19, tv::red_soft);
    view_.daily_title = makeLabel(daily, {170, 57, slide_w - 191, 38}, {}, 26);
    view_.daily_subtitle = makeLabel(daily, {170, 107, slide_w - 191, 28}, {}, 17, tv::secondary);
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

    for (int i = 0; i < layout::mine_tile_count; ++i) {
        const auto cell = layout::mine_tiles.cell(i, 0);
        auto *tile = tv::panel(root, cell, 20);
        tv::fill(tile, tv::surface);
        tv::focusStyle(tile);
        bindClick(tile, {ViewCommand::MineTile, i});
        view_.cards.push_back(tile);
        makeLabel(tile, {18, 47, 155, 42}, mine_labels[i], 25);
        if (i == static_cast<int>(mine_icons.size())) {
            makeLabel(tile, {18, 101, 238, 28}, uid_ ? "查看上传的歌曲" : "登录后查看", 17, tv::secondary);
            continue;
        }
        view_.tile_subtitles[i] = makeLabel(tile, {18, 102, 151, 32}, {}, 17, tv::secondary);
        auto *icon_base = tv::panel(tile, {177, 54, 84, 84}, 17, tv::glass);
        auto &icon = view_.tile_icons[i];
        icon.box = icon_base;
        icon.image = lv_image_create(icon_base);
        lv_obj_remove_flag(icon.image, LV_OBJ_FLAG_CLICKABLE);
        tv::place(icon.image, {21, 21, 42, 42});
        lv_image_set_inner_align(icon.image, LV_IMAGE_ALIGN_STRETCH);
        setIcon(icon, mine_icons[i]);
        view_.tile_art_back[i] = makeArtwork(tile, {170, 60, 73, 73}, {}, 160, 15, 0, true);
        view_.tile_art_front[i] = makeArtwork(tile, {185, 47, 76, 76}, {}, 160, 15, 0, true);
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
    if (!count && !mineHasMore()) {
        makeLabel(root, {135, 279, 1010, 60}, loading ? "正在加载…" : mine_error_.empty() ? "这里暂时没有内容" : mine_error_,
                  23, tv::secondary, true);
        if (!loading && !mine_error_.empty()) {
            view_.retry_btn = makeButton(root, {548, 349, 184, 48}, {ViewCommand::RefreshPage}, "重试", "refresh").box;
        }
        return;
    }
    view_.scroll = tv::panel(root, {grid.origin.x, grid.origin.y, 1184, 540}, 0, tv::bg);
    scrollable(view_.scroll, LV_DIR_VER);
    if (count) buildMediaGrid(grid, count);
    if (mineHasMore()) {
        const int y = grid.rowCount(count) * (grid.origin.h + grid.gap_y);
        view_.load_more_btn = makeButton(view_.scroll, {480, y, 208, 44}, {ViewCommand::MineLoadMore},
                                         loading ? "正在加载…" : "加载更多").box;
        tv::enabled(view_.load_more_btn, !loading);
    }
}

void App::buildSearchBody(lv_obj_t *root) {
    const auto input = search_keyword_.empty() ? search_default_kw_.empty() ? "搜索音乐" : search_default_kw_ : search_keyword_;
    view_.search_input_btn = makeButton(root, layout::search_bar, {ViewCommand::SearchInput}, input, "search").box;
    for (int i = 0; i < static_cast<int>(search_labels.size()); ++i) {
        view_.search_type_btns[i] = makeButton(root, layout::search_types[i], {ViewCommand::SearchType, i},
            search_labels[i], nullptr, i == static_cast<int>(search_tab_)).box;
    }
    if (search_keyword_.empty()) {
        const auto addChips = [&](const std::vector<std::string> &words, const char *title, int group,
                                  ViewCommand command) {
            if (words.empty()) return;
            auto area = layout::search_default_columns[group];
            area.x += layout::search_viewport.x;
            area.y += layout::search_viewport.y;
            auto *column = tv::panel(root, area, 16, tv::surface);
            makeLabel(column, {16, 16, area.w - 32, 34}, title, 24);
            for (int i = 0; i < static_cast<int>(words.size()); ++i) {
                view_.search_default_chips[group].push_back(makeButton(column, layout::searchDefaultChip(i),
                    {command, i}, words[i]).box);
            }
        };
        if (!search_history_.empty()) {
            view_.search_clear_btn = makeButton(root, layout::search_clear_history, {ViewCommand::SearchClearHistory}, "清空搜索历史").box;
            addChips(search_history_, "搜索历史", 0, ViewCommand::SearchKeyword);
        }
        addChips(search_hot_words_, "热搜榜", 1, ViewCommand::SearchHotKeyword);
        return;
    }
    if (!search_suggestions_.empty()) {
        auto *strip = tv::panel(root, layout::search_suggest_strip, 0, tv::bg, LV_OPA_TRANSP);
        for (int i = 0; i < static_cast<int>(search_suggestions_.size()); ++i) {
            view_.search_suggest_chips.push_back(makeButton(strip, layout::searchSuggestion(i),
                {ViewCommand::SearchSuggestedKeyword, i}, search_suggestions_[i]).box);
        }
    }
    const bool comprehensive = search_tab_ == SearchTab::Comprehensive;
    const bool songs = search_tab_ == SearchTab::Songs;
    const bool artists = search_tab_ == SearchTab::Artists;
    const int count = static_cast<int>(comprehensive ? search_artists_.size() + search_songs_.size() :
        songs ? search_songs_.size() : artists ? search_artists_.size() : search_playlists_.size());
    if (comprehensive) {
        auto label = layout::search_summary;
        label.y += 13;
        const auto summary = "歌手 " + std::to_string(search_artists_.size()) +
                             " 位 · 单曲 " + std::to_string(search_songs_.size()) + " 首";
        view_.search_page_lbl = makeLabel(root, label, search_loading_ ? "正在搜索…" : summary, 17, tv::secondary, true);
    } else {
        view_.search_prev_btn = makeButton(root, layout::search_prev, {ViewCommand::SearchPage, -1}, "上页").box;
        view_.search_next_btn = makeButton(root, layout::search_next, {ViewCommand::SearchPage, 1}, "下页").box;
        auto label = layout::search_page_label;
        label.y += 13;
        const std::string unit = songs ? "首" : artists ? "位" : "个";
        const auto page_text = search_loading_ ? "正在搜索…" : count > 0 ?
            "第 " + std::to_string(search_offset_ + 1) + "–" + std::to_string(search_offset_ + count) + ' ' + unit +
            " / 共 " + std::to_string(std::max(search_total_, search_offset_ + count)) + ' ' + unit : "无结果";
        view_.search_page_lbl = makeLabel(root, label, page_text, 15, tv::secondary, true);
        tv::enabled(view_.search_prev_btn, searchPageEnabled(-1));
        tv::enabled(view_.search_next_btn, searchPageEnabled(1));
    }
    if (search_loading_ || !count) {
        makeLabel(root, {140, 276, 1000, 45}, search_loading_ ? "正在搜索…" : search_error_.empty() ? "没有找到相关结果" : search_error_,
                  22, tv::secondary, true);
        if (!search_loading_ && !search_error_.empty()) {
            view_.retry_btn = makeButton(root, {548, 341, 184, 48}, {ViewCommand::RefreshPage}, "重试", "refresh").box;
        }
        return;
    }
    const auto &grid = songs || comprehensive ? layout::song_grid : layout::cover_grid;
    const auto area = search_suggestions_.empty() ? layout::search_viewport : layout::search_results_with_suggestions;
    view_.scroll = tv::panel(root, area, 0, tv::bg);
    scrollable(view_.scroll, LV_DIR_VER);
    if (comprehensive) {
        const int artist_count = static_cast<int>(search_artists_.size());
        const int song_count = static_cast<int>(search_songs_.size());
        int y = 0;
        if (artist_count) {
            makeLabel(view_.scroll, {0, y, grid.origin.w, 36}, "歌手", 25);
            y += 42;
            for (int i = 0; i < artist_count; ++i) {
                const auto &artist = search_artists_[i];
                auto rect = grid.cell(i, 0);
                rect.x -= grid.origin.x;
                rect.y += y - grid.origin.y;
                auto *card = tv::panel(view_.scroll, rect, 17);
                tv::focusStyle(card);
                bindClick(card, {ViewCommand::SearchResult, i});
                makeArtwork(card, {9, 11, 64, 64}, artist.avatar, 160, LV_RADIUS_CIRCLE);
                makeLabel(card, {86, 12, rect.w - 100, 31}, "歌手：" + artist.name, 22);
                makeLabel(card, {86, 49, rect.w - 100, 27}, std::to_string(artist.track_count) +
                    " 首单曲 · " + std::to_string(artist.album_count) + " 张专辑", 17, tv::secondary);
                view_.cards.push_back(card);
            }
            y += grid.rowCount(artist_count) * (grid.origin.h + grid.gap_y) + 10;
        }
        if (song_count) {
            makeLabel(view_.scroll, {0, y, grid.origin.w, 36}, "单曲", 25);
            y += 42;
            for (int i = 0; i < song_count; ++i) {
                auto rect = grid.cell(i, 0);
                rect.x -= grid.origin.x;
                rect.y += y - grid.origin.y;
                view_.cards.push_back(makeSongCard(view_.scroll, rect, search_songs_[i],
                                                   {ViewCommand::SearchResult, artist_count + i}));
            }
        }
        return;
    }
    buildMediaGrid(grid, count);
}

void App::buildMediaGrid(const layout::Grid &grid, int count) {
    view_.media_grid = &grid;
    view_.cards.resize(count);
    const int height = grid.rowCount(count) * (grid.origin.h + grid.gap_y) - grid.gap_y;
    tv::panel(view_.scroll, {0, height - 1, 1, 1}, 0, tv::bg, LV_OPA_TRANSP);
}

lv_obj_t *App::makeMediaGridItem(SDL_Rect rect, int index) {
    auto *parent = view_.scroll;
    lv_obj_t *card = nullptr;
    if (home_view_ != HomeView::Main) {
        const ViewAction action{ViewCommand::SubGridItem, index};
        if (home_view_ == HomeView::Artists) {
            card = tv::panel(parent, rect, 18);
            tv::focusStyle(card);
            bindClick(card, action);
            makeArtwork(card, {17, 13, 146, 146}, artists_[index].avatar, 360, LV_RADIUS_CIRCLE);
            makeLabel(card, {9, 172, rect.w - 18, 37}, artists_[index].name, 21, tv::white, true);
        } else {
            const auto &list = home_view_ == HomeView::Albums ? albums_[index] :
                               home_view_ == HomeView::Voices ? voices_[index] : mineSectionPlaylists()[index];
            card = makeCoverCard(parent, rect.w, rect.h, list.cover_url, list.name, formatPlayCount(list.play_count), action);
        }
    } else if (page_ == Page::Discover) {
        const ViewAction action{ViewCommand::DiscoverItem, index};
        if (discover_chip_ == 1 || discover_chip_ == 3) {
            card = makeSongCard(parent, rect, discover_songs_[index], action);
        } else {
            const auto &list = discover_playlists_[index];
            card = makeCoverCard(parent, rect.w, rect.h, list.cover_url, list.name, formatPlayCount(list.play_count), action);
        }
    } else {
        const ViewAction action{ViewCommand::SearchResult, index};
        if (search_tab_ == SearchTab::Songs) {
            card = makeSongCard(parent, rect, search_songs_[index], action);
        } else if (search_tab_ == SearchTab::Artists) {
            const auto &artist = search_artists_[index];
            card = makeCoverCard(parent, rect.w, rect.h, artist.avatar, artist.name, {}, action);
        } else {
            const auto &list = search_playlists_[index];
            card = makeCoverCard(parent, rect.w, rect.h, list.cover_url, list.name, formatPlayCount(list.play_count), action);
        }
    }
    lv_obj_set_pos(card, rect.x, rect.y);
    return card;
}

void App::syncMediaGrid() {
    if (!view_.media_grid) return;
    const auto &grid = *view_.media_grid;
    auto *scroll = view_.scroll;
    const int count = static_cast<int>(view_.cards.size());
    const int height = lv_obj_get_content_height(scroll);
    int selected = -1;
    if (!nav_focused_) {
        if (home_view_ != HomeView::Main && !mine_sections_focused_ && !mine_more_focused_) selected = subGridSel();
        else if (page_ == Page::Discover && discover_zone_ == 2) selected = discover_sel_;
        else if (page_ == Page::Search && search_zone_ == 1) selected = search_sel_;
    }
    if (selected >= count) selected = count - 1;
    int top = lv_obj_get_scroll_y(scroll);
    if (selected >= 0 && selected != view_.grid_focus && !lv_port_.touchActive()) {
        const int row = grid.cell(selected, 0).y - grid.origin.y;
        const int target = std::clamp(top, std::max(0, row + grid.origin.h - height), row);
        if (top != target) lv_obj_scroll_to_y(scroll, target, LV_ANIM_OFF);
        top = lv_obj_get_scroll_y(scroll);
    }
    view_.grid_focus = selected;
    auto window = layout::gridWindow(grid, count, std::max(0, top), height);
    auto &previous = view_.grid_window;
    // Keep a pressed card alive while LVGL uses it to route a drag to the scroll container.
    if (lv_port_.touchActive() && previous.first != previous.end) {
        window.first = std::min(window.first, previous.first);
        window.end = std::max(window.end, previous.end);
    }
    if (window.first == previous.first && window.end == previous.end) return;
    for (int i = previous.first; i < previous.end; ++i) {
        if (i >= window.first && i < window.end) continue;
        lv_obj_delete(view_.cards[i]);
        view_.cards[i] = nullptr;
    }
    for (int i = window.first; i < window.end; ++i) {
        if (view_.cards[i]) continue;
        auto rect = grid.cell(i, 0);
        rect.x -= grid.origin.x;
        rect.y -= grid.origin.y;
        view_.cards[i] = makeMediaGridItem(rect, i);
    }
    previous = window;
    lv_obj_update_layout(scroll);
    artwork_scan_at_ = 0;
}

void App::syncHomeView() {
    syncTopBar();
    syncMediaGrid();
    if (page_ == Page::Recommend) setAtmosphere(view_.background, recommendHeroCover());
    if (home_view_ == HomeView::Main && page_ == Page::Mine) {
        setAtmosphere(view_.background, profile_bg_url_);
        auto *hero = view_.mine_banner_art;
        const bool can_resume = playing_id_ || resume_state_;
        if (can_resume != (hero != nullptr)) { ++ui_revision_; return; }
        if (hero) {
            setArtwork(hero, playing_id_ ? cover_url_ : resume_state_->song.cover_url);
            setLabel(view_.mine_banner_note, playing_id_ ? player_.title() : resume_state_->song.name);
        }
        const Song *daily = daily_.empty() ? nullptr : &daily_.front();
        setArtwork(view_.daily_art, daily ? daily->cover_url : std::string{});
        setLabel(view_.daily_title, daily && !daily->name.empty() ? daily->name : daily ? "今日专属推荐" : "每日推荐");
        setLabel(view_.daily_subtitle, daily ? std::to_string(daily_.size()) + " 首推荐歌曲" +
            (daily->artist.empty() ? std::string{} : " · " + daily->artist) :
            uid_ ? "查看今日专属推荐" : "登录后查看今日专属推荐");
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
                setArtwork(img, url);
                const auto &key = view_.art.at(img).request.key;
                const bool ready = !key.empty() && assets_.hasImage(key);
                tv::shown(img, ready);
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
                (mine_more_focused_ || view_.cards.empty()) && view_.load_more_btn ? view_.load_more_btn :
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
            const std::array<lv_obj_t *, 8> top{view_.search_input_btn, view_.search_type_btns[0], view_.search_type_btns[1],
                view_.search_type_btns[2], view_.search_type_btns[3], view_.search_prev_btn, view_.search_next_btn, view_.search_clear_btn};
            if (search_zone_ == 2) focus = selectedWidget(view_.search_suggest_chips, search_suggest_sel_);
            else if (search_zone_ == 1) {
                focus = search_keyword_.empty() ? selectedWidget(view_.search_default_chips[search_default_group_], search_sel_) :
                    selectedWidget(view_.cards, search_sel_);
                if (!focus) focus = view_.retry_btn;
            }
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
