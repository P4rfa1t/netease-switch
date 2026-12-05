#include "app.hpp"
#include "dsp.hpp"

#include <algorithm>
#include <array>

#include "util.hpp"

namespace ntv {
namespace {

constexpr uint64_t up = HidNpadButton_Up;
constexpr uint64_t down = HidNpadButton_Down;
constexpr uint64_t left = HidNpadButton_Left;
constexpr uint64_t right = HidNpadButton_Right;
constexpr uint64_t directions = up | down | left | right;

int step(uint64_t movement, uint64_t backwards, uint64_t forwards) {
    return (movement & backwards) ? -1 : (movement & forwards) ? 1 : 0;
}

void moveGrid(int columns, int count, int &selected, uint64_t movement) {
    if (!count) return;
    selected = std::clamp(selected, 0, count - 1);
    const int column = selected % columns;
    if ((movement & left) && column > 0) --selected;
    else if ((movement & right) && column + 1 < columns && selected + 1 < count) ++selected;
    else if ((movement & up) && selected >= columns) selected -= columns;
    else if ((movement & down) && selected / columns < (count - 1) / columns) selected = std::min(count - 1, selected + columns);
}

int resultCount(SearchTab tab, size_t songs, size_t artists, size_t lists) {
    return static_cast<int>(tab == SearchTab::Songs ? songs : tab == SearchTab::Artists ? artists : lists);
}

} // namespace

void App::enter(Screen screen) {
    if (screen_ == screen) return;
    quality_picker_index_ = -1;
    pure_lyrics_mode_ = false;
    pure_lyrics_progress_ = 0;
    cancelBrowseTasks();
    cancelTouch();
    history_.push_back(screen_);
    screen_ = screen;
    if (screen == Screen::Player) {
        player_controls_focused_ = false;
        player_control_index_ = static_cast<int>(layout::Control::Play);
        player_last_input_ = clockSeconds();
        player_dock_hidden_ = false;
        if (playing_id_ && (lyrics_song_ != playing_id_ || lyrics_status_ == LyricsStatus::Failed)) loadLyrics(playing_id_);
    } else if (screen == Screen::Playlist) {
        compact_controls_focused_ = false;
    } else if (screen == Screen::Settings) {
        settings_tabs_focused_ = true;
        settings_row_ = 0;
    }
}

void App::goBack() {
    if (quality_picker_index_ >= 0) {
        quality_picker_index_ = -1;
        cancelTouch();
        return;
    }
    if (screen_ == Screen::Player && queue_drawer_open_) {
        queue_drawer_open_ = false;
        player_last_input_ = clockSeconds();
        cancelTouch();
        return;
    }
    const auto previous = screen_;
    pure_lyrics_mode_ = false;
    pure_lyrics_progress_ = 0;
    cancelBrowseTasks();
    cancelTouch();
    if (previous == Screen::Login) {
        qr_key_.clear();
        updateQrMatrix({});
    }
    if (!history_.empty()) {
        screen_ = history_.back();
        history_.pop_back();
    } else if (home_view_ != HomeView::Main) {
        setHomeView(HomeView::Main);
    } else {
        nav_index_ = static_cast<int>(page_);
        nav_focused_ = true;
    }
    if (screen_ == Screen::Player) {
        player_last_input_ = clockSeconds();
        player_dock_hidden_ = false;
    } else if (screen_ == Screen::Home && previous != Screen::Home) {
        if (page_ == Page::Discover && discover_songs_.empty() && discover_playlists_.empty() && discover_error_.empty()) {
            requestDiscoverCategory(discover_chip_);
        } else if (page_ == Page::Search && !search_keyword_.empty() && !search_completed_ && search_error_.empty() &&
                   search_songs_.empty() && search_artists_.empty() && search_playlists_.empty()) {
            runSearch(search_keyword_, search_tab_, search_offset_);
        } else if (page_ == Page::Mine && home_view_ != HomeView::Main && uid_ && !subGridCount() && mine_error_.empty()) {
            requestMineSubView(home_view_);
        }
    }
}

void App::switchPage(Page page) {
    quality_picker_index_ = -1;
    pure_lyrics_mode_ = false;
    pure_lyrics_progress_ = 0;
    const bool changed = page_ != page || screen_ != Screen::Home || home_view_ != HomeView::Main;
    if (changed) {
        cancelBrowseTasks();
        cancelTouch();
    }
    screen_ = Screen::Home;
    history_.clear();
    home_view_ = HomeView::Main;
    page_ = page;
    nav_index_ = static_cast<int>(page);
    nav_focused_ = false;
    if (page == Page::Discover && !discover_loading_ && discover_playlists_.empty() && discover_songs_.empty()) {
        discover_zone_ = 0;
        requestDiscoverCategory(discover_chip_);
    } else if (page == Page::Mine && uid_ && !mine_loaded_ && !mine_request_) {
        requestMineData();
    } else if (page == Page::Search && !search_keyword_.empty() && !search_completed_ && !search_loading_ && search_error_.empty()) {
        runSearch(search_keyword_, search_tab_, search_offset_);
    }
}

void App::setHomeView(HomeView view) {
    cancelBrowseTasks();
    cancelTouch();
    home_view_ = view;
    nav_focused_ = false;
    if (view == HomeView::Main) return;
    mine_error_.clear();
    mine_sections_focused_ = view == HomeView::Playlists;
    if (view == HomeView::Playlists) mine_section_ = 0;
    if (!subGridCount()) requestMineSubView(view);
}

void App::activateNav(int index) {
    if (index < 0) resumePlayback();
    else if (index == 5) enter(Screen::Settings);
    else if (index == 4) startLogin();
    else switchPage(static_cast<Page>(index));
}

void App::focusContent() {
    nav_focused_ = false;
    if (page_ == Page::Search) search_zone_ = 0;
    if (page_ == Page::Discover) discover_zone_ = 0;
}

uint64_t App::repeatButtons(uint64_t mask) {
    uint64_t fired = 0;
    const double now = clockSeconds();
    for (unsigned bit = 0; bit < 64; ++bit) {
        const uint64_t button = uint64_t{1} << bit;
        if (!(mask & button)) continue;
        auto &next = repeat_next_[bit];
        if (!(held_ & button)) next = 0;
        else if (down_ & button) { next = now + 0.42; fired |= button; }
        else if (next > 0 && now >= next) { next = now + 0.11; fired |= button; }
    }
    return fired;
}

void App::pollInput() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) if (event.type == SDL_QUIT) running_ = false;
    if (!running_) return;
    padUpdate(&pad_);
    const auto before = held_;
    held_ = padGetButtons(&pad_);
    if (held_ & HidNpadButton_StickLUp) held_ |= up;
    if (held_ & HidNpadButton_StickLDown) held_ |= down;
    if (held_ & HidNpadButton_StickLLeft) held_ |= left;
    if (held_ & HidNpadButton_StickLRight) held_ |= right;
    if ((held_ & (up | down)) == (up | down)) held_ &= ~(up | down);
    if ((held_ & (left | right)) == (left | right)) held_ &= ~(left | right);
    down_ = (padGetButtonsDown(&pad_) & ~directions) | ((held_ & ~before) & directions);
    const auto movement = repeatButtons(directions | HidNpadButton_ZL | HidNpadButton_ZR);
    if (pure_lyrics_mode_) {
        if (down_ || view_action_ || lv_port_.touchActive()) {
            pure_lyrics_mode_ = false;
            player_last_input_ = clockSeconds();
            cancelTouch();
        }
        return;
    }
    if (quality_picker_index_ >= 0) {
        if (pressed(HidNpadButton_B)) goBack();
        else if (view_action_) {
            const auto action = *view_action_;
            view_action_.reset();
            if (action.command == ViewCommand::QualityChoose || action.command == ViewCommand::QualityDismiss)
                executeViewAction(action);
        } else {
            quality_picker_index_ = std::clamp(quality_picker_index_ + step(movement, up, down), 0, 4);
            if (pressed(HidNpadButton_A)) selectQuality(quality_picker_index_);
        }
        return;
    }
    if (screen_ == Screen::Player && (down_ || movement || view_action_ || lv_port_.touchActive())) {
        player_last_input_ = clockSeconds();
        if (player_dock_hidden_) {
            player_dock_hidden_ = false;
            view_action_.reset();
            return;
        }
    }
    if (pressed(HidNpadButton_B)) { goBack(); return; }
    if (view_action_) {
        const auto action = *view_action_;
        view_action_.reset();
        executeViewAction(action);
        return;
    }
    if (screen_ == Screen::Login) {
        if (pressed(HidNpadButton_A)) startLogin();
        return;
    }
    if (pressed(HidNpadButton_Y)) {
        if (screen_ == Screen::Player) cyclePlayerStyle();
        else if (playing_id_ || resume_state_) resumePlayback();
        return;
    }
    if (pressed(HidNpadButton_Plus)) {
        if (screen_ == Screen::Home) refreshBrowsePage();
        else if (screen_ == Screen::Player) performPlaybackControl(layout::Control::Queue);
        return;
    }
    if (pressed(HidNpadButton_X)) {
        if (screen_ == Screen::Home && page_ == Page::Discover && !nav_focused_ &&
            (discover_chip_ == 1 || discover_chip_ == 3)) {
            if (!discover_loading_) requestDiscoverCategory(discover_chip_, true);
            return;
        }
        togglePlayback();
    }
    if (pressed(HidNpadButton_L)) playAdjacent(-1);
    if (pressed(HidNpadButton_R)) playAdjacent(1);
    if (movement & HidNpadButton_ZL) { player_.adjustVolume(-0.05f); showVolumeHud(); }
    if (movement & HidNpadButton_ZR) { player_.adjustVolume(0.05f); showVolumeHud(); }
    if (pressed(HidNpadButton_StickL) && (screen_ == Screen::Player || screen_ == Screen::Playlist)) {
        openQualityPicker();
        return;
    }
    if (pressed(HidNpadButton_StickR)) toggleLikeCurrent();
    if (pressed(HidNpadButton_Minus)) cycleMode();
    switch (screen_) {
    case Screen::Home: handleHomeInput(movement); break;
    case Screen::Playlist: handlePlaylistInput(movement); break;
    case Screen::Player: handlePlayerInput(movement); break;
    case Screen::Settings: handleSettingsInput(movement); break;
    case Screen::Login: break;
    }
}

void App::handleHomeInput(uint64_t movement) {
    if (nav_focused_) {
        const int delta = step(movement, left, right);
        if (delta) {
            nav_index_ = std::clamp(nav_index_ + delta, -1, 5);
            if (nav_index_ == 4 && !view_.top_login_visible) nav_index_ += delta;
        }
        if (pressed(HidNpadButton_A)) activateNav(nav_index_);
        else if (movement & down) focusContent();
        return;
    }
    if (home_view_ != HomeView::Main) { handleMineInput(movement); return; }
    switch (page_) {
    case Page::Recommend: handleRecommendInput(movement); break;
    case Page::Discover: handleDiscoverInput(movement); break;
    case Page::Mine: handleMineInput(movement); break;
    case Page::Search: handleSearchInput(movement); break;
    }
}

void App::handleRecommendInput(uint64_t movement) {
    auto nextRow = [&](int index, int direction) {
        for (index += direction; index >= 0 && index < static_cast<int>(home_blocks_.size()); index += direction) {
            const auto &block = home_blocks_[index];
            if (block.showType != "GREETING" && !block.cards.empty()) return index;
        }
        return -1;
    };
    int row = rec_block_;
    if (row < 0 || row >= static_cast<int>(home_blocks_.size()) || home_blocks_[row].showType == "GREETING" || home_blocks_[row].cards.empty()) {
        row = nextRow(-1, 1);
    }
    if (rec_load_more_focused_ || row < 0) {
        if (movement & up) {
            rec_load_more_focused_ = false;
            if (row < 0) nav_focused_ = true;
            else rec_block_ = row;
        } else if (pressed(HidNpadButton_A) && !home_loading_) {
            if (!home_next_tokens_.empty()) requestHomeBlocks(true);
            else if (row < 0 || home_failed_) refreshBrowsePage();
        }
        return;
    }
    rec_block_ = row;
    const int vertical = step(movement, up, down);
    if (vertical) {
        const int next = nextRow(row, vertical);
        if (next >= 0) rec_block_ = next;
        else if (vertical < 0) nav_focused_ = true;
        else if (!home_next_tokens_.empty() || home_failed_) rec_load_more_focused_ = true;
    } else {
        auto &card = rec_card_[row];
        card = std::clamp(card + step(movement, left, right), 0, static_cast<int>(home_blocks_[row].cards.size()) - 1);
    }
    if (!nav_focused_ && !rec_load_more_focused_ && pressed(HidNpadButton_A)) {
        routeHomeCard(home_blocks_[rec_block_], rec_card_[rec_block_]);
    }
}

void App::handleDiscoverInput(uint64_t movement) {
    const bool songs = discover_chip_ == 1 || discover_chip_ == 3;
    const int count = static_cast<int>(songs ? discover_songs_.size() : discover_playlists_.size());
    if (discover_zone_ == 0) {
        if (movement & up) { nav_focused_ = true; return; }
        discover_chip_focus_ = std::clamp(discover_chip_focus_ + step(movement, left, right), 0,
                                         static_cast<int>(discover_categories.size()) - 1);
        if (pressed(HidNpadButton_A)) {
            requestDiscoverCategory(discover_chip_focus_);
        } else if (movement & down) {
            if (songs) {
                discover_zone_ = 1;
                if (!count) discover_action_idx_ = discover_chip_ == 1 && !uid_ && !discover_loading_ ? 2 : 1;
            } else if ((count || view_.retry_btn) && !discover_loading_) discover_zone_ = 2;
        }
        return;
    }
    if (discover_zone_ == 1) {
        const int last = discover_chip_ == 1 && !uid_ && !count && !discover_loading_ ? 2 : 1;
        discover_action_idx_ = std::clamp(discover_action_idx_ + step(movement, left, right), 0, last);
        if (movement & up) discover_zone_ = 0;
        else if ((movement & down) && count && !discover_loading_) discover_zone_ = 2;
        else if (pressed(HidNpadButton_A)) {
            if (discover_action_idx_ == 0) executeViewAction({ViewCommand::DiscoverPlayAll});
            if (discover_action_idx_ == 1) executeViewAction({ViewCommand::DiscoverRefresh});
            if (discover_action_idx_ == 2) startLogin();
        }
        return;
    }
    const int columns = songs ? layout::song_grid.columns : layout::cover_grid.columns;
    if ((movement & up) && discover_sel_ < columns) { discover_zone_ = songs ? 1 : 0; return; }
    moveGrid(columns, count, discover_sel_, movement);
    if (!discover_loading_ && pressed(HidNpadButton_A)) {
        if (count) executeViewAction({ViewCommand::DiscoverItem, discover_sel_});
        else if (view_.retry_btn) refreshBrowsePage();
    }
}

void App::handleMineInput(uint64_t movement) {
    if (home_view_ != HomeView::Main) {
        const bool sections = home_view_ == HomeView::Playlists;
        if (sections && mine_sections_focused_) {
            if (movement & up) nav_focused_ = true;
            else if (movement & (left | right)) selectMineSection(movement & right ? 1 : 0);
            else if (movement & down) mine_sections_focused_ = false;
            else if (pressed(HidNpadButton_A) && !subGridCount()) selectMineSection(mine_section_, true);
            return;
        }
        const auto grid = activeSubGrid();
        auto &selected = subGridSel();
        const int count = subGridCount();
        if ((movement & up) && selected < grid.columns) {
            if (sections) mine_sections_focused_ = true;
            else nav_focused_ = true;
            return;
        }
        moveGrid(grid.columns, count, selected, movement);
        if (pressed(HidNpadButton_A) && !mine_loading_) {
            if (count) executeViewAction({ViewCommand::SubGridItem, selected});
            else if (!mine_error_.empty()) requestMineSubView(home_view_);
            else goBack();
        }
        return;
    }
    if (!mine_zone_) {
        const int last = 1 + static_cast<int>(view_.mine_hero_cards.size());
        const int delta = step(movement, left, right);
        if (mine_top_idx_ == 1 && delta > 0) mine_top_idx_ = mine_banner_index_ + 2;
        else mine_top_idx_ = std::clamp(mine_top_idx_ + delta, 0, last);
        if (movement & up) nav_focused_ = true;
        else if (movement & down) mine_zone_ = 1;
        else if (pressed(HidNpadButton_A)) {
            if (mine_top_idx_ == 0) executeViewAction({ViewCommand::MineProfileAction});
            else if (mine_top_idx_ == 1) enter(Screen::Settings);
            else {
                const auto action = view_.actions.find(view_.mine_hero_cards[mine_top_idx_ - 2]);
                if (action != view_.actions.end()) executeViewAction(action->second);
            }
        }
        return;
    }
    if ((movement & up) && mine_tile_sel_ < layout::mine_tiles.columns) { mine_zone_ = 0; return; }
    moveGrid(layout::mine_tiles.columns, 6, mine_tile_sel_, movement);
    if (pressed(HidNpadButton_A)) executeViewAction({ViewCommand::MineTile, mine_tile_sel_});
}

void App::handleSearchInput(uint64_t movement) {
    const bool no_query = search_keyword_.empty();
    const int count = no_query ? static_cast<int>(view_.search_chips.size()) :
        resultCount(search_tab_, search_songs_.size(), search_artists_.size(), search_playlists_.size());
    if (search_zone_ == 0) {
        if (movement & up) { nav_focused_ = true; return; }
        if ((movement & down) && (count || view_.retry_btn)) { search_zone_ = 1; return; }
        const auto can_prev = !no_query && !search_loading_ && search_offset_ > 0;
        const auto can_next = !no_query && !search_loading_ && search_offset_ + search_page_size < std::min(search_total_, search_offset_limit);
        const std::array<bool, 7> options{true, true, true, true, can_prev, can_next, no_query && !search_history_.empty()};
        const int delta = step(movement, left, right);
        if (delta) {
            for (int i = search_top_idx_ + delta; i >= 0 && i < static_cast<int>(options.size()); i += delta) {
                if (options[i]) { search_top_idx_ = i; break; }
            }
        }
        if (pressed(HidNpadButton_A)) {
            if (search_top_idx_ == 0) startSearchKeyboard();
            else if (search_top_idx_ <= 3) setSearchTab(static_cast<SearchTab>(search_top_idx_ - 1));
            else if (search_top_idx_ == 6) executeViewAction({ViewCommand::SearchClearHistory});
            else executeViewAction({ViewCommand::SearchPage, search_top_idx_ == 4 ? -1 : 1});
        }
        return;
    }
    const int columns = no_query ? 1 : search_tab_ == SearchTab::Songs ? layout::song_grid.columns : layout::cover_grid.columns;
    if (no_query) {
        if ((movement & up) && search_sel_ == 0) { search_zone_ = 0; return; }
        const int delta = step(movement, left | up, right | down);
        if (count) search_sel_ = std::clamp(search_sel_ + delta, 0, count - 1);
        if (count && pressed(HidNpadButton_A)) {
            const auto action = view_.actions.find(view_.search_chips[search_sel_]);
            if (action != view_.actions.end()) executeViewAction(action->second);
        }
    } else {
        if ((movement & up) && search_sel_ < columns) { search_zone_ = 0; return; }
        moveGrid(columns, count, search_sel_, movement);
        if (pressed(HidNpadButton_A)) {
            if (count) executeViewAction({ViewCommand::SearchResult, search_sel_});
            else if (view_.retry_btn) refreshBrowsePage();
        }
    }
}

void App::handlePlaylistInput(uint64_t movement) {
    using Geometry = layout::PlaylistDetail;
    const int count = static_cast<int>(tracks_.size());
    const int last_control = static_cast<int>(layout::Control::Count) - 1;
    if (compact_controls_focused_) {
        if (movement & up) compact_controls_focused_ = false;
        else compact_control_index_ = std::clamp(compact_control_index_ + step(movement, left, right), 0, last_control);
        if (pressed(HidNpadButton_A) && compact_controls_focused_) performPlaybackControl(layout::compact_control_order[compact_control_index_]);
        return;
    }
    if (!count) {
        if (movement & down) compact_controls_focused_ = true;
        else if (pressed(HidNpadButton_A)) goBack();
        return;
    }
    const int page = track_sel_ / Geometry::per_page;
    const int local = track_sel_ % Geometry::per_page;
    const int column = local / Geometry::rows;
    const int row = local % Geometry::rows;
    auto select = [&](int next_page, int next_column, int next_row) {
        track_sel_ = std::min(count - 1, next_page * Geometry::per_page + next_column * Geometry::rows + next_row);
    };
    if (play_all_focused_) {
        if (movement & down) play_all_focused_ = false;
    } else if (movement & up) {
        if (row > 0) select(page, column, row - 1);
        else play_all_focused_ = true;
    } else if (movement & down) {
        if (row + 1 < Geometry::rows && track_sel_ + 1 < count) select(page, column, row + 1);
        else compact_controls_focused_ = true;
    } else if (movement & left) {
        if (column == 1) select(page, 0, row);
        else if (page > 0) select(page - 1, 1, row);
    } else if (movement & right) {
        if (column == 0 && page * Geometry::per_page + Geometry::rows < count) select(page, 1, row);
        else if (column == 1 && page + 1 < Geometry::pages(count)) select(page + 1, 0, row);
    }
    if (!compact_controls_focused_ && pressed(HidNpadButton_A)) playSong(tracks_, play_all_focused_ ? 0 : track_sel_);
}

void App::handlePlayerInput(uint64_t movement) {
    if (queue_drawer_open_) {
        if (play_queue_.empty()) { if (pressed(HidNpadButton_A)) goBack(); return; }
        queue_sel_ = std::clamp(queue_sel_ + step(movement, up, down), 0, static_cast<int>(play_queue_.size()) - 1);
        if (pressed(HidNpadButton_A)) executeViewAction({ViewCommand::QueueItem, queue_sel_});
        return;
    }
    if (player_controls_focused_) {
        if (movement & up) player_controls_focused_ = false;
        else player_control_index_ = std::clamp(player_control_index_ + step(movement, left, right), 0,
                                                 static_cast<int>(layout::Control::Count) - 1);
    } else if (movement & down) {
        player_controls_focused_ = true;
    } else if (pressed(HidNpadButton_Up) && settings_.player_style == static_cast<int>(PlayerStyle::Lyrics)) {
        enterPureLyrics();
        return;
    } else if (movement & (left | right)) {
        player_.seek(player_.position() + 10.0 * step(movement, left, right));
    }
    if (pressed(HidNpadButton_A)) {
        if (player_controls_focused_) performPlaybackControl(layout::control_order[player_control_index_]);
        else togglePlayback();
    }
}

void App::handleSettingsInput(uint64_t movement) {
    const auto count = static_cast<int>(view_.settings_rows.size());
    if (settings_tabs_focused_ || !count) {
        const int next = std::clamp(settings_tab_ + step(movement, left, right), 0, 2);
        if (next != settings_tab_) { executeViewAction({ViewCommand::SettingsTab, next}); return; }
        if (count && ((movement & down) || pressed(HidNpadButton_A))) settings_tabs_focused_ = false;
        return;
    }
    if ((movement & up) && settings_row_ == 0) { settings_tabs_focused_ = true; return; }
    settings_row_ = std::clamp(settings_row_ + step(movement, up, down), 0, count - 1);
    if (pressed(HidNpadButton_A)) {
        const auto action = view_.actions.find(view_.settings_rows[settings_row_]);
        if (action != view_.actions.end()) executeViewAction(action->second);
    }
}

void App::cancelTouch() {
    view_action_.reset();
    lv_port_.cancelPointer();
}

void App::performPlaybackControl(layout::Control control) {
    using layout::Control;
    switch (control) {
    case Control::Previous: playAdjacent(-1); break;
    case Control::Play: togglePlayback(); break;
    case Control::Next: playAdjacent(1); break;
    case Control::Like: toggleLikeCurrent(); break;
    case Control::Quality: openQualityPicker(); break;
    case Control::Mode: cycleMode(); break;
    case Control::Style: cyclePlayerStyle(); break;
    case Control::Queue:
        if (play_queue_.empty()) return;
        if (screen_ != Screen::Player) enter(Screen::Player);
        queue_drawer_open_ = !queue_drawer_open_;
        queue_sel_ = std::max(0, playing_index_);
        break;
    case Control::Count: break;
    }
}

void App::executeViewAction(ViewAction action) {
    using Command = ViewCommand;
    if (screen_ == Screen::Login && action.command != Command::RefreshQr && action.command != Command::Back) return;
    const int index = action.value;
    const auto valid = [index](const auto &items) { return index >= 0 && index < static_cast<int>(items.size()); };
    switch (action.command) {
    case Command::Back: goBack(); break;
    case Command::RefreshQr: startLogin(); break;
    case Command::OpenPlayer: resumePlayback(); break;
    case Command::OpenLogin: if (!uid_) startLogin(); break;
    case Command::OpenSettings: enter(Screen::Settings); break;
    case Command::Nav: activateNav(index); break;
    case Command::RecommendCard:
        if (valid(home_blocks_) && action.secondary >= 0 && action.secondary < static_cast<int>(home_blocks_[index].cards.size())) {
            nav_focused_ = rec_load_more_focused_ = false;
            rec_block_ = index;
            rec_card_[index] = action.secondary;
            routeHomeCard(home_blocks_[index], action.secondary);
        }
        break;
    case Command::RecommendLoadMore: nav_focused_ = false; rec_load_more_focused_ = true; requestHomeBlocks(true); break;
    case Command::RecommendRetry:
    case Command::RefreshPage: refreshBrowsePage(); break;
    case Command::DiscoverChip: nav_focused_ = false; discover_zone_ = 0; requestDiscoverCategory(index); break;
    case Command::DiscoverPlayAll:
        if (!discover_loading_ && !discover_songs_.empty()) playSong(discover_songs_, 0);
        break;
    case Command::DiscoverRefresh:
        if (!discover_loading_) requestDiscoverCategory(discover_chip_, true);
        break;
    case Command::DiscoverItem:
        nav_focused_ = false;
        discover_zone_ = 2;
        discover_sel_ = index;
        if (valid(discover_songs_)) playSong(discover_songs_, index);
        else if (valid(discover_playlists_)) {
            const auto &list = discover_playlists_[index];
            openPlaylistAsync(list.id, list.name, list.cover_url);
        }
        break;
    case Command::MineProfileAction: if (uid_) requestLogout(); else startLogin(); break;
    case Command::MineBanner: if (index < 0) openDailyAsync(); else if (valid(mine_banners_)) routeBanner(mine_banners_[index]); break;
    case Command::MineTile:
        mine_zone_ = 1;
        mine_tile_sel_ = index;
        nav_focused_ = false;
        if (index == 0) openRecentTracks();
        else if (!uid_) startLogin();
        else if (index == 1) {
            if (liked_playlist_id_) openPlaylistAsync(liked_playlist_id_, "我喜欢的音乐");
            else if (!mine_loaded_ && !mine_request_) { requestMineData(); toast("正在同步喜欢的歌单…"); }
            else toast(mine_request_ ? "正在同步账号内容…" : "暂无喜欢的歌单");
        } else if (index >= 2 && index <= 5) setHomeView(static_cast<HomeView>(index - 1));
        break;
    case Command::MineSection:
        nav_focused_ = false;
        mine_sections_focused_ = true;
        selectMineSection(index);
        break;
    case Command::SubGridItem:
        if (index < 0 || index >= subGridCount()) break;
        mine_sections_focused_ = nav_focused_ = false;
        subGridSel() = index;
        if (home_view_ == HomeView::Artists) {
            const auto &artist = artists_[index];
            openArtistAsync(artist.id, artist.name, artist.avatar);
        } else {
            const auto &list = home_view_ == HomeView::Albums ? albums_[index] :
                home_view_ == HomeView::Voices ? voices_[index] : mineSectionPlaylists()[index];
            if (home_view_ == HomeView::Albums) openAlbumAsync(list.id, list.name, list.cover_url);
            else if (home_view_ == HomeView::Voices) openRadioAsync(list.id, list.name, list.cover_url);
            else openPlaylistAsync(list.id, list.name, list.cover_url);
        }
        break;
    case Command::SearchInput:
        nav_focused_ = false;
        search_zone_ = search_top_idx_ = 0;
        startSearchKeyboard();
        break;
    case Command::SearchType:
        nav_focused_ = false;
        search_zone_ = 0;
        search_top_idx_ = index + 1;
        setSearchTab(static_cast<SearchTab>(index));
        break;
    case Command::SearchKeyword:
        nav_focused_ = false;
        search_zone_ = search_top_idx_ = 0;
        if (action.secondary == 0 && valid(search_history_)) runSearch(search_history_[index], search_tab_, 0);
        else if (action.secondary == 1) runSearch(search_default_query_, search_tab_, 0);
        break;
    case Command::SearchPage: {
        const int offset = search_offset_ + index * search_page_size;
        if (!search_loading_ && offset >= 0 && offset < search_offset_limit && (index < 0 || offset < search_total_)) {
            nav_focused_ = false;
            search_zone_ = 0;
            search_top_idx_ = index < 0 ? 4 : 5;
            runSearch(search_keyword_, search_tab_, offset);
        }
        break;
    }
    case Command::SearchClearHistory:
        search_history_.clear();
        storage::clearSearchHistory();
        search_sel_ = search_top_idx_ = search_zone_ = 0;
        ++ui_revision_;
        break;
    case Command::SearchResult:
        nav_focused_ = false;
        search_zone_ = 1;
        search_sel_ = index;
        if (search_tab_ == SearchTab::Songs && valid(search_songs_)) playSong(search_songs_, index);
        else if (search_tab_ == SearchTab::Artists && valid(search_artists_)) {
            const auto &artist = search_artists_[index];
            openArtistAsync(artist.id, artist.name, artist.avatar);
        } else if (search_tab_ == SearchTab::Playlists && valid(search_playlists_)) {
            const auto &list = search_playlists_[index];
            openPlaylistAsync(list.id, list.name, list.cover_url);
        }
        break;
    case Command::PlayAll: play_all_focused_ = true; compact_controls_focused_ = false; playSong(tracks_, 0); break;
    case Command::Track:
        if (valid(tracks_)) { track_sel_ = index; play_all_focused_ = compact_controls_focused_ = false; playSong(tracks_, index); }
        break;
    case Command::TurnPage: {
        const int pages = layout::PlaylistDetail::pages(static_cast<int>(tracks_.size()));
        if (pages) {
            const int per_page = layout::PlaylistDetail::per_page;
            track_sel_ = std::clamp(track_sel_ / per_page + index, 0, pages - 1) * per_page;
            play_all_focused_ = compact_controls_focused_ = false;
        }
        break;
    }
    case Command::Control:
        if (valid(layout::control_order)) {
            if (screen_ == Screen::Player) {
                player_control_index_ = index;
                player_controls_focused_ = true;
            } else if (screen_ == Screen::Playlist) {
                const auto found = std::find(layout::compact_control_order.begin(), layout::compact_control_order.end(),
                                             layout::control_order[index]);
                compact_control_index_ = static_cast<int>(found - layout::compact_control_order.begin());
                compact_controls_focused_ = true;
            }
            performPlaybackControl(layout::control_order[index]);
        }
        break;
    case Command::Seek:
        if (screen_ == Screen::Player) player_controls_focused_ = false;
        player_.seek(player_.duration() * index / 10000.0);
        break;
    case Command::QueueItem: if (valid(play_queue_)) { queue_sel_ = index; playSong(play_queue_, index); } break;
    case Command::QualityChoose: selectQuality(index); break;
    case Command::QualityDismiss: goBack(); break;
    case Command::PureLyricsEnter: enterPureLyrics(); break;
    case Command::QueueClose: if (queue_drawer_open_) goBack(); break;
    case Command::SettingsTab:
        settings_tab_ = index;
        settings_tabs_focused_ = true;
        settings_row_ = 0;
        break;
    case Command::SettingsAction:
        settings_tabs_focused_ = false;
        settings_row_ = settings_tab_ == 0 ? index : 0;
        switch (index) {
        case 0: openQualityPicker(); break;
        case 1: cycleMode(); break;
        case 2: cyclePlayerStyle(); break;
        case 3: settings_.auto_immersive = !settings_.auto_immersive; saveUserSettings(); break;
        case 4: settings_.lyric_display = (settings_.lyric_display + 1) % 3; ++lyric_revision_; saveUserSettings(); break;
        case 5:
            settings_.eq_preset = (settings_.eq_preset + 1) % (AudioDsp::eq_count + 1);
            player_.setEffects(settings_.eq_preset, settings_.reverb_preset);
            saveUserSettings();
            break;
        case 6:
            settings_.reverb_preset = (settings_.reverb_preset + 1) % (AudioDsp::reverb_count + 1);
            player_.setEffects(settings_.eq_preset, settings_.reverb_preset);
            saveUserSettings();
            break;
        case 7:
            if (!audio_cache_clearing_) {
                ApiTask task;
                task.kind = ApiTaskKind::ClearAudioCache;
                audio_cache_clearing_ = postAuxTask(std::move(task), true) != 0;
                if (!audio_cache_clearing_) {
                    const auto removed = player_.cache().clear();
                    toast("已清除 " + std::to_string(removed.songs) + " 首歌曲缓存");
                }
            }
            break;
        case 8: clearResumeAndRecent(); break;
        case 9: clearCoverCache(); toast("已清除图片缓存"); break;
        case 10: if (uid_) requestLogout(); else startLogin(); break;
        }
        break;
    }
}

} // namespace ntv
