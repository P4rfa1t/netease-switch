#include "app.hpp"
#include "app_logic.hpp"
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
    return static_cast<int>(tab == SearchTab::Comprehensive ? songs + artists :
        tab == SearchTab::Songs ? songs : tab == SearchTab::Artists ? artists : lists);
}

} // namespace

void App::enter(Screen screen, bool push_same_screen) {
    if (screen_ == screen && !push_same_screen) return;
    closeMorePopup();
    closeAudioCachePopup();
    player_more_focused_ = false;
    quality_picker_index_ = effects_picker_tab_ = artist_picker_index_ = -1;
    pure_mode_ = false;
    pure_progress_ = 0;
    cancelDiscGesture(clockSeconds());
    cancelBrowseTasks();
    cancelTouch();
    history_.push_back(screen_);
    screen_ = screen;
    if (screen == Screen::Player) {
        player_controls_focused_ = player_artist_focused_ = false;
        player_control_index_ = layout::controlIndex(layout::control_order, layout::Control::Play);
        player_last_input_ = clockSeconds();
        if (playing_id_ && (lyrics_song_ != playing_id_ || lyrics_status_ == LyricsStatus::Failed)) loadLyrics(playing_id_);
    } else if (screen == Screen::Settings) {
        settings_focus_.row = -1;
    }
}

void App::goBack() {
    if (closeMorePopup()) return;
    if (audio_cache_list_open_) { closeAudioCachePopup(); return; }
    if (artist_picker_index_ >= 0) {
        artist_picker_index_ = -1;
        player_last_input_ = clockSeconds();
        cancelTouch();
        return;
    }
    if (effects_picker_tab_ >= 0) {
        effects_picker_tab_ = -1;
        player_last_input_ = clockSeconds();
        cancelTouch();
        return;
    }
    if (quality_picker_index_ >= 0) {
        quality_picker_index_ = -1;
        player_last_input_ = clockSeconds();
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
    pure_mode_ = false;
    pure_progress_ = 0;
    cancelDiscGesture(clockSeconds());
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
    if (previous == Screen::Playlist && screen_ != Screen::Home && !detail_history_.empty()) {
        auto detail = std::move(detail_history_.back());
        detail_history_.pop_back();
        detail_kind_ = detail.kind;
        detail_id_ = detail.id;
        tracks_ = std::move(detail.tracks);
        tracks_title_ = std::move(detail.title);
        tracks_cover_ = std::move(detail.cover);
        tracks_kind_label_ = std::move(detail.kind_label);
        track_sel_ = detail.selected;
        detail_focus_ = detail.focus;
        compact_control_index_ = detail.compact_control_index;
        detail_playlist_ = std::move(detail.playlist);
        artist_detail_ = std::move(detail.artist);
        track_pagination_ = std::move(detail.pagination);
        track_pagination_.page.request = 0;
        ++track_revision_;
        if (screen_ == Screen::Playlist && artist_detail_.albums_tab && !artist_detail_.albums_loaded)
            requestArtistAlbums();
    }
    if (screen_ == Screen::Player) {
        player_last_input_ = clockSeconds();
    } else if (screen_ == Screen::Home && previous != Screen::Home) {
        detail_history_.clear();
        tracks_ = std::vector<Song>{};
        if (page_ == Page::Discover && discover_songs_.empty() && discover_playlists_.empty() && discover_error_.empty()) {
            requestDiscoverCategory(discover_chip_);
        } else if (page_ == Page::Search) {
            requestSearchHotChart();
            if (!search_keyword_.empty() && !search_completed_ && search_error_.empty() &&
                search_songs_.empty() && search_artists_.empty() && search_playlists_.empty()) {
                runSearch(search_keyword_, search_tab_, search_offset_);
            }
        } else if (page_ == Page::Mine && home_view_ != HomeView::Main && uid_ && !minePageLoaded() && mine_error_.empty()) {
            requestMineSubView(home_view_);
        }
    }
}

void App::switchPage(Page page) {
    closeMorePopup();
    player_more_focused_ = false;
    quality_picker_index_ = effects_picker_tab_ = artist_picker_index_ = -1;
    pure_mode_ = false;
    pure_progress_ = 0;
    cancelDiscGesture(clockSeconds());
    const bool changed = page_ != page || screen_ != Screen::Home || home_view_ != HomeView::Main;
    if (changed) {
        cancelBrowseTasks();
        cancelTouch();
    }
    screen_ = Screen::Home;
    history_.clear();
    detail_history_.clear();
    tracks_ = std::vector<Song>{};
    home_view_ = HomeView::Main;
    page_ = page;
    nav_index_ = static_cast<int>(page);
    nav_focused_ = false;
    if (page == Page::Discover && !discover_loading_ && discover_playlists_.empty() && discover_songs_.empty()) {
        discover_zone_ = 0;
        requestDiscoverCategory(discover_chip_);
    } else if (page == Page::Mine && uid_ && !mine_loaded_ && !mine_request_) {
        requestMineData();
    } else if (page == Page::Search) {
        requestSearchHotChart();
        if (!search_keyword_.empty() && !search_completed_ && !search_loading_ && search_error_.empty())
            runSearch(search_keyword_, search_tab_, search_offset_);
    }
}

void App::setHomeView(HomeView view) {
    cancelBrowseTasks();
    cancelTouch();
    home_view_ = view;
    mine_more_focused_ = false;
    nav_focused_ = false;
    if (view == HomeView::Main) return;
    mine_error_.clear();
    mine_sections_focused_ = view == HomeView::Playlists;
    if (view == HomeView::Playlists) mine_section_ = 0;
    if (!minePageLoaded()) requestMineSubView(view);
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
    const double now = clockSeconds();
    const bool new_touch = !raw_touch_.count;
    raw_touch_ = lv_port_.sampleTouch();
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
    constexpr uint64_t volume = HidNpadButton_ZL | HidNpadButton_ZR;
    if (screen_off_) {
        constexpr uint64_t wake = HidNpadButton_A | HidNpadButton_B | HidNpadButton_Plus | HidNpadButton_Minus;
        if ((down_ & wake) || wake_taps_.update(raw_touch_, now)) {
            wakeScreen(now);
            return;
        }
        const auto blind_volume = repeatButtons(volume);
        if (pressed(HidNpadButton_X)) togglePlayback();
        if (pressed(HidNpadButton_L)) playAdjacent(-1);
        if (pressed(HidNpadButton_R)) playAdjacent(1);
        if (blind_volume & HidNpadButton_ZL) player_.adjustVolume(-0.05f);
        if (blind_volume & HidNpadButton_ZR) player_.adjustVolume(0.05f);
        return;
    }
    if (input_barrier_.consume(now, held_ != 0, raw_touch_.count != 0) || (!pure_mode_ && pure_progress_ > 0)) {
        view_action_.reset();
        return;
    }
    const bool player_ready = screen_ == Screen::Player && !playerModalOpen() && !queue_drawer_open_ &&
                              !artist_request_ && !detail_request_;
    const bool activity = held_ || down_ || raw_touch_.count || view_action_;
    if (screen_ == Screen::Player && activity) player_last_input_ = now;
    const bool auto_ready = player_ready && player_.state() == Player::State::Playing &&
                            appletGetFocusState() == AppletFocusState_InFocus;
    if (idle_screen_.update(now, settings_.auto_screen_off, auto_ready, activity)) {
        enterScreenOff(now);
        return;
    }
    if (pure_mode_ && down_) {
        leavePureMode(now);
        return;
    }
    if (handlePlayerTouch(raw_touch_, new_touch, now) || pure_mode_) {
        view_action_.reset();
        return;
    }
    lv_port_.blockPointer(false);
    if (player_ready && pressed(HidNpadButton_StickRDown)) {
        enterScreenOff(now);
        if (screen_off_) {
            cancelTouch();
            return;
        }
    }
    if (player_ready && pressed(HidNpadButton_StickRLeft)) {
        enterPureMode();
        return;
    }
    const auto movement = repeatButtons(directions | volume);
    if (handleMoreInput(movement)) return;
    if (audio_cache_list_open_) {
        if (pressed(HidNpadButton_B)) closeAudioCachePopup();
        else if (view_action_) {
            const auto action = *view_action_;
            view_action_.reset();
            if (action.command == ViewCommand::CacheClose || action.command == ViewCommand::CachePlay ||
                action.command == ViewCommand::CacheRemove) executeViewAction(action);
        } else if (!audio_cache_entries_.empty()) {
            const int count = static_cast<int>(audio_cache_entries_.size());
            audio_cache_selected_ = std::clamp(audio_cache_selected_ + step(movement, up, down), 0, count - 1);
            if (pressed(HidNpadButton_A)) playCachedSongs(audio_cache_selected_);
            else if (pressed(HidNpadButton_X)) removeAudioCacheEntry(audio_cache_entries_[audio_cache_selected_].id);
        }
        return;
    }
    if (artist_picker_index_ >= 0) {
        const auto *song = currentSong();
        if (!song || song->artists.empty() || pressed(HidNpadButton_B)) goBack();
        else if (view_action_) {
            const auto action = *view_action_;
            view_action_.reset();
            if (action.command == ViewCommand::ArtistChoose || action.command == ViewCommand::ArtistDismiss)
                executeViewAction(action);
        } else {
            artist_picker_index_ = std::clamp(artist_picker_index_ + step(movement, up, down),
                                               0, static_cast<int>(song->artists.size()) - 1);
            if (pressed(HidNpadButton_A)) selectCurrentArtist(artist_picker_index_);
        }
        return;
    }
    if (effects_picker_tab_ >= 0) {
        if (pressed(HidNpadButton_B)) goBack();
        else if (view_action_) {
            const auto action = *view_action_;
            view_action_.reset();
            if (action.command == ViewCommand::EffectsTab || action.command == ViewCommand::EffectsChoose ||
                action.command == ViewCommand::EffectsReset || action.command == ViewCommand::EffectsDismiss) {
                executeViewAction(action);
            }
        } else if (pressed(HidNpadButton_X)) {
            executeViewAction({ViewCommand::EffectsReset});
        } else {
            if ((movement & left) || pressed(HidNpadButton_L)) setEffectsTab(0);
            else if ((movement & right) || pressed(HidNpadButton_R)) setEffectsTab(1);
            const int max = effects_picker_tab_ == 0 ? AudioDsp::eq_count : AudioDsp::reverb_count;
            effects_picker_index_ = std::clamp(effects_picker_index_ + step(movement, up, down), 0, max);
            if (pressed(HidNpadButton_A)) chooseEffect(effects_picker_index_);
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
            quality_picker_index_ = std::clamp(quality_picker_index_ + step(movement, up, down), 0, tv::audio_quality_count - 1);
            if (pressed(HidNpadButton_A)) selectQuality(quality_picker_index_);
        }
        return;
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
        if (screen_ == Screen::Playlist && detail_focus_ == DetailFocus::Item && canRemovePlaylistTrack()) {
            removeSelectedTrackFromPlaylist();
            return;
        }
        if (screen_ == Screen::Player && queue_drawer_open_) {
            executeViewAction({ViewCommand::QueueHandoff});
            return;
        }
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

bool App::handleMoreInput(uint64_t movement) {
    if (more_popup_ == MorePopup::Closed) return false;
    if (pressed(HidNpadButton_B)) { closeMorePopup(); return true; }
    if (view_action_) {
        const auto action = *view_action_;
        view_action_.reset();
        switch (action.command) {
        case ViewCommand::MoreDismiss:
        case ViewCommand::MoreChoose:
        case ViewCommand::PlaylistTargetChoose: executeViewAction(action); break;
        default: break;
        }
        return true;
    }
    const int delta = step(movement, up, down);
    const int count = static_cast<int>(view_.more_choices.size());
    if (delta) {
        for (int index = more_index_ + delta; index >= 0 && index < count; index += delta) {
            if (!lv_obj_has_state(view_.more_choices[index], LV_STATE_DISABLED)) {
                more_index_ = index;
                break;
            }
        }
    }
    if (pressed(HidNpadButton_A) && more_index_ >= 0 && more_index_ < count &&
        !lv_obj_has_state(view_.more_choices[more_index_], LV_STATE_DISABLED)) {
        if (more_popup_ == MorePopup::PlaylistTargets) choosePlaylistTarget(more_index_);
        else chooseMore(more_index_);
    }
    return true;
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
        if (mineHasMore() && (mine_more_focused_ || !count)) {
            if (movement & up) {
                mine_more_focused_ = false;
                if (!count) {
                    if (sections) mine_sections_focused_ = true;
                    else nav_focused_ = true;
                }
            } else if (pressed(HidNpadButton_A)) requestMineMore();
            return;
        }
        if (mineHasMore() && (movement & down) && selected / grid.columns == (count - 1) / grid.columns) {
            mine_more_focused_ = true;
            return;
        }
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
    moveGrid(layout::mine_tiles.columns, layout::mine_tile_count, mine_tile_sel_, movement);
    if (pressed(HidNpadButton_A)) executeViewAction({ViewCommand::MineTile, mine_tile_sel_});
}

bool App::searchPageEnabled(int direction) const {
    if (search_tab_ == SearchTab::Comprehensive || search_keyword_.empty() || search_loading_) return false;
    return direction < 0 ? search_offset_ > 0 :
        search_offset_ + search_page_size < std::min(search_total_, search_offset_limit);
}

void App::handleSearchInput(uint64_t movement) {
    const bool no_query = search_keyword_.empty();
    const auto &groups = view_.search_default_chips;
    const int suggestions = static_cast<int>(view_.search_suggest_chips.size());
    const int count = resultCount(search_tab_, search_songs_.size(), search_artists_.size(), search_playlists_.size());
    if (search_zone_ == 0) {
        if (movement & up) { nav_focused_ = true; return; }
        if (movement & down) {
            if (no_query && (!groups[0].empty() || !groups[1].empty())) {
                search_default_group_ = groups[0].empty() ? 1 : 0;
                search_sel_ = 0;
                search_zone_ = 1;
            } else if (suggestions) search_zone_ = 2;
            else if (count || view_.retry_btn) search_zone_ = 1;
            return;
        }
        const std::array<bool, 8> options{true, true, true, true, true, searchPageEnabled(-1),
                                          searchPageEnabled(1), no_query && !search_history_.empty()};
        const int delta = step(movement, left, right);
        if (delta) {
            for (int i = search_top_idx_ + delta; i >= 0 && i < static_cast<int>(options.size()); i += delta) {
                if (options[i]) { search_top_idx_ = i; break; }
            }
        }
        if (pressed(HidNpadButton_A)) {
            if (search_top_idx_ == 0) startSearchKeyboard();
            else if (search_top_idx_ < layout::search_previous_focus) setSearchTab(static_cast<SearchTab>(search_top_idx_ - 1));
            else if (search_top_idx_ == layout::search_clear_focus) executeViewAction({ViewCommand::SearchClearHistory});
            else executeViewAction({ViewCommand::SearchPage, search_top_idx_ == layout::search_previous_focus ? -1 : 1});
        }
        return;
    }
    if (search_zone_ == 2) {
        if (!suggestions) {
            search_zone_ = count || view_.retry_btn ? 1 : 0;
        } else if (movement & up) search_zone_ = 0;
        else if ((movement & down) && (count || view_.retry_btn)) search_zone_ = 1;
        else {
            search_suggest_sel_ = std::clamp(search_suggest_sel_ + step(movement, left, right), 0, suggestions - 1);
            if (pressed(HidNpadButton_A)) executeViewAction({ViewCommand::SearchSuggestedKeyword, search_suggest_sel_});
        }
        return;
    }
    if (no_query) {
        if (groups[search_default_group_].empty()) search_default_group_ = 1 - search_default_group_;
        const int group_count = static_cast<int>(groups[search_default_group_].size());
        constexpr int chip_columns = layout::search_default_chip_columns;
        search_sel_ = std::clamp(search_sel_, 0, std::max(0, group_count - 1));
        if (!group_count || ((movement & up) && search_sel_ < chip_columns)) { search_zone_ = 0; return; }
        const int column = search_sel_ % chip_columns;
        const int row_start = search_sel_ - column;
        if ((movement & right) && search_default_group_ == 0 && !groups[1].empty() &&
            (column == chip_columns - 1 || search_sel_ + 1 == group_count)) {
            search_default_group_ = 1;
            search_sel_ = std::min(row_start, static_cast<int>(groups[1].size()) - 1);
        } else if ((movement & left) && search_default_group_ == 1 && column == 0 && !groups[0].empty()) {
            search_default_group_ = 0;
            search_sel_ = std::min(row_start + chip_columns - 1, static_cast<int>(groups[0].size()) - 1);
        } else moveGrid(chip_columns, group_count, search_sel_, movement);
        if (pressed(HidNpadButton_A)) {
            const auto action = view_.actions.find(groups[search_default_group_][search_sel_]);
            if (action != view_.actions.end()) executeViewAction(action->second);
        }
    } else {
        const int columns = search_tab_ == SearchTab::Songs ? layout::song_grid.columns : layout::cover_grid.columns;
        const int above = suggestions ? 2 : 0;
        if (search_tab_ == SearchTab::Comprehensive && count) {
            const int artists = static_cast<int>(search_artists_.size());
            const int songs = static_cast<int>(search_songs_.size());
            const int vertical = step(movement, up, down);
            if (vertical) {
                const int next = adjacentSearchRow(search_sel_, search_column_, artists, songs, vertical);
                if (next < 0) { search_zone_ = above; return; }
                search_sel_ = next;
            } else if (search_sel_ < artists) {
                moveGrid(2, artists, search_sel_, movement);
                if (movement & (left | right)) search_column_ = search_sel_ % 2;
            } else {
                int song = search_sel_ - artists;
                moveGrid(2, songs, song, movement);
                search_sel_ = artists + song;
                if (movement & (left | right)) search_column_ = song % 2;
            }
        } else {
            if ((movement & up) && search_sel_ < columns) { search_zone_ = above; return; }
            moveGrid(columns, count, search_sel_, movement);
        }
        if (pressed(HidNpadButton_A)) {
            if (count) executeViewAction({ViewCommand::SearchResult, search_sel_});
            else if (view_.retry_btn) refreshBrowsePage();
        }
    }
}

DetailNavigation App::detailNavigation() const {
    const bool artist = detail_kind_ == ApiTaskKind::OpenArtist;
    const bool albums = artist && artist_detail_.albums_tab;
    return {artist, albums, !albums && canSubscribePlaylist(), !albums && !tracks_.empty(),
            albums ? artist_detail_.album_page.more : track_pagination_.page.more,
            static_cast<int>(albums ? artist_detail_.albums.size() : tracks_.size())};
}

int &App::detailSelection() {
    return detail_kind_ == ApiTaskKind::OpenArtist && artist_detail_.albums_tab
        ? artist_detail_.album_selected : track_sel_;
}

void App::handlePlaylistInput(uint64_t movement) {
    using F = DetailFocus;
    const auto navigation = detailNavigation();
    auto &selected = detailSelection();
    const int dx = step(movement, left, right);
    const int dy = step(movement, up, down);
    detail_focus_ = navigation.move(detail_focus_, selected, dx, dy);
    if (detail_focus_ == F::Controls)
        compact_control_index_ = std::clamp(compact_control_index_ + dx, 0,
                                            static_cast<int>(layout::compact_control_order.size()) - 1);
    if (dx || dy || !pressed(HidNpadButton_A)) return;

    switch (detail_focus_) {
    case F::Back: goBack(); break;
    case F::HotSongs: setArtistTab(false); break;
    case F::Albums: setArtistTab(true); break;
    case F::Subscribe: executeViewAction({ViewCommand::PlaylistSubscribe}); break;
    case F::PlayAll: executeViewAction({ViewCommand::PlayAll}); break;
    case F::Item:
        executeViewAction({navigation.albums ? ViewCommand::ArtistAlbumOpen : ViewCommand::Track, selected});
        break;
    case F::Previous: executeViewAction({ViewCommand::TurnPage, -1}); break;
    case F::Next: executeViewAction({ViewCommand::TurnPage, 1}); break;
    case F::More:
        executeViewAction({navigation.albums ? ViewCommand::ArtistAlbumsMore : ViewCommand::TrackLoadMore});
        break;
    case F::Controls: performPlaybackControl(layout::compact_control_order[compact_control_index_]); break;
    }
}

void App::handlePlayerInput(uint64_t movement) {
    if (queue_drawer_open_) {
        if (play_queue_.empty()) { if (pressed(HidNpadButton_A)) goBack(); return; }
        queue_sel_ = std::clamp(queue_sel_ + step(movement, up, down), 0, static_cast<int>(play_queue_.size()) - 1);
        if (pressed(HidNpadButton_A)) executeViewAction({ViewCommand::QueueItem, queue_sel_});
        return;
    }
    const auto style = static_cast<PlayerStyle>(settings_.player_style);
    if (player_more_focused_) {
        if (movement & down) {
            player_more_focused_ = false;
            player_artist_focused_ = currentSong() != nullptr;
        } else if (pressed(HidNpadButton_A)) openMoreActionsPicker();
        return;
    }
    // Keep D-pad Up from the Lyrics progress bar as the pure-mode shortcut.
    if (pressed(HidNpadButton_StickRUp)) {
        player_more_focused_ = !currentSong();
        player_artist_focused_ = !player_more_focused_;
        player_controls_focused_ = false;
        return;
    }
    if (player_artist_focused_ && currentSong()) {
        if (movement & up) {
            player_artist_focused_ = false;
            player_more_focused_ = true;
        } else if (movement & down) player_artist_focused_ = false;
        else if (pressed(HidNpadButton_A)) executeViewAction({ViewCommand::OpenCurrentArtist});
        return;
    }
    if (player_controls_focused_) {
        if (movement & up) player_controls_focused_ = false;
        else player_control_index_ = std::clamp(player_control_index_ + step(movement, left, right), 0,
                                                 static_cast<int>(layout::Control::Count) - 1);
    } else if (movement & down) {
        player_controls_focused_ = true;
    } else if (pressed(HidNpadButton_Up) && style == PlayerStyle::Lyrics) {
        enterPureMode();
        return;
    } else if ((movement & up) && style != PlayerStyle::Lyrics && currentSong()) {
        player_artist_focused_ = true;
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
    const int count = static_cast<int>(view_.settings_rows.size());
    const int previous_tab = settings_focus_.tab;
    const int previous_row = settings_focus_.row;
    const bool activate = pressed(HidNpadButton_A);
    settings_focus_.move(step(movement, left, right), step(movement, up, down), count, activate);
    if (activate && !movement && settings_focus_.tab == previous_tab && settings_focus_.row == previous_row &&
        previous_row >= 0 && previous_row < count) {
        const auto action = view_.actions.find(view_.settings_rows[previous_row]);
        if (action != view_.actions.end()) executeViewAction(action->second);
    }
}

void App::cancelTouch() {
    view_action_.reset();
    lv_port_.cancelPointer();
}

void App::lockInput(double now, double seconds) {
    input_barrier_.start(now, seconds);
    std::fill(std::begin(repeat_next_), std::end(repeat_next_), 0);
    cancelTouch();
    lv_port_.blockPointer(true);
}

void App::cancelDiscGesture(double now) {
    player_touch_captured_ = disc_touch_ = disc_drag_ = player_touch_tap_ = false;
    disc_drag_dx_ = 0;
    if (disc_motion_.phase == DiscPhase::Drag) {
        disc_motion_.phase = DiscPhase::Return;
        disc_motion_.at = now;
    }
}

bool App::handlePlayerTouch(const playback::Touch &touch, bool new_touch, double now) {
    if (screen_ != Screen::Player || playerModalOpen() || queue_drawer_open_) {
        cancelDiscGesture(now);
        return false;
    }
    const auto style = static_cast<PlayerStyle>(settings_.player_style);
    if (style == PlayerStyle::FallCover) {
        const bool on_cover = touch.y >= layout::player_top_bar.h && touch.y < layout::player_dock.progress.y - 12;
        if (new_touch && touch.count && (pure_mode_ || on_cover)) {
            player_touch_captured_ = true;
            player_touch_start_ = touch;
            player_touch_started_at_ = now;
            player_touch_tap_ = disc_touch_ = touch.count == 1;
        }
        if (!player_touch_captured_) return false;
        lv_port_.blockPointer(true);
        if (touch.count) {
            const int dx = touch.x - player_touch_start_.x;
            const int dy = touch.y - player_touch_start_.y;
            if (touch.count != 1 || touch.id != player_touch_start_.id) {
                player_touch_tap_ = disc_touch_ = false;
            } else {
                if (!playback::nearby(dx, dy, 22)) player_touch_tap_ = false;
                if (playback::rejectDiscDrag(dx, dy)) disc_touch_ = false;
                disc_drag_dx_ = playback::lockDiscDrag(dx, dy) ? dx : 0;
            }
        } else {
            const bool heartbeat = !offline_queue_ && settings_.play_mode == static_cast<int>(PlayMode::Heartbeat);
            const int count = static_cast<int>(play_queue_.size());
            const double seconds = now - player_touch_started_at_;
            const int direction = disc_touch_ ? playback::discDragDirection(disc_drag_dx_, seconds, count, heartbeat) : 0;
            const SDL_Point start{player_touch_start_.x, player_touch_start_.y};
            const bool tap = player_touch_tap_ && seconds <= 0.35;
            cancelDiscGesture(now);
            if (direction && playing_index_ >= 0) playAdjacent(direction);
            else if (tap && pure_mode_) leavePureMode(now);
            else if (tap && SDL_PointInRect(&start, &layout::fall_artist) && currentSong() && !serial_play_pending_) {
                player_artist_focused_ = true;
                player_more_focused_ = player_controls_focused_ = false;
                openCurrentArtist();
            }
        }
        return true;
    }
    if (new_touch && touch.count && !player_touch_captured_) {
        const bool above_dock = touch.y >= layout::player_top_bar.h && touch.y < layout::player_dock.progress.y - 12;
        bool on_stage = false;
        if (style == PlayerStyle::Vinyl) {
            on_stage = touch.x < layout::vinyl_lyrics.x && (pure_mode_ || above_dock);
        } else if (style == PlayerStyle::Immersive) {
            const auto &stage = layout::immersive_stage;
            on_stage = touch.x >= stage.x && touch.x < stage.x + stage.w &&
                (pure_mode_ ? touch.y < layout::clean_immersive_title.y
                            : above_dock && touch.y < layout::immersive_title.y);
        }
        disc_touch_ = on_stage && touch.count == 1;
        player_touch_captured_ = pure_mode_ || disc_touch_;
        player_touch_start_ = touch;
        player_touch_started_at_ = now;
        player_touch_tap_ = touch.count == 1;
    }
    if (!player_touch_captured_) return false;
    const bool scroll_pure_lyrics = pure_mode_ && settings_.player_style == static_cast<int>(PlayerStyle::Vinyl) &&
        player_touch_start_.x >= layout::vinyl_lyrics.x;
    lv_port_.blockPointer(!scroll_pure_lyrics);
    if (touch.count > 1 || (touch.count && touch.id != player_touch_start_.id)) {
        if (scroll_pure_lyrics) lv_port_.cancelPointer();
        player_touch_tap_ = disc_touch_ = disc_drag_ = false;
        if (disc_motion_.phase == DiscPhase::Drag) {
            disc_motion_.phase = DiscPhase::Return;
            disc_motion_.at = now;
        }
        return true;
    }
    if (touch.count) {
        const int dx = touch.x - player_touch_start_.x;
        const int dy = touch.y - player_touch_start_.y;
        if (!playback::nearby(dx, dy, 22)) player_touch_tap_ = false;
        if (!disc_drag_ && disc_touch_) {
            if (playback::rejectDiscDrag(dx, dy)) {
                disc_touch_ = false;
            } else if (playback::lockDiscDrag(dx, dy) && disc_motion_.phase != DiscPhase::Pending) {
                const bool animated = disc_motion_.phase == DiscPhase::Slide || disc_motion_.phase == DiscPhase::Return;
                disc_drag_start_offset_ = animated && view_.disc.box
                    ? lv_obj_get_style_x(view_.disc.box, LV_PART_MAIN) : 0;
                clearDiscMotion();
                disc_drag_ = true;
                player_touch_tap_ = false;
                disc_motion_.phase = DiscPhase::Drag;
                disc_motion_.at = now;
            }
        }
        if (disc_drag_ && disc_motion_.phase == DiscPhase::Drag) {
            disc_drag_dx_ = dx;
            const bool heartbeat = settings_.play_mode == static_cast<int>(PlayMode::Heartbeat);
            const int left_limit = play_queue_.size() >= 2 || (play_queue_.size() == 1 && heartbeat) ? 100 : 38;
            const int right_limit = play_queue_.size() >= 2 ? 100 : 38;
            disc_motion_.offset = disc_drag_start_offset_ + std::clamp(dx, -left_limit, right_limit);
            disc_motion_.tilt = std::clamp(disc_motion_.offset, -100.0, 100.0) * 0.08;
        }
        return true;
    }
    player_last_input_ = now;
    if (disc_drag_ && disc_motion_.phase == DiscPhase::Drag) {
        const int count = static_cast<int>(play_queue_.size());
        const bool heartbeat = settings_.play_mode == static_cast<int>(PlayMode::Heartbeat);
        const double held_seconds = now - player_touch_started_at_;
        const int direction = playback::discDragDirection(disc_drag_dx_, held_seconds, count, heartbeat);
        if (direction && playing_index_ >= 0) {
            playAdjacent(direction);
        } else if (count == 1 && !heartbeat && playback::discDragReachedThreshold(disc_drag_dx_, held_seconds)) {
            toast("当前播放队列仅 1 首曲目");
        }
    } else if (pure_mode_ && player_touch_tap_) {
        leavePureMode(now);
    }
    cancelDiscGesture(now);
    return true;
}

void App::performPlaybackControl(layout::Control control) {
    using layout::Control;
    switch (control) {
    case Control::Previous: playAdjacent(-1); break;
    case Control::Play: togglePlayback(); break;
    case Control::Next: playAdjacent(1); break;
    case Control::Like: toggleLikeCurrent(); break;
    case Control::Quality: openQualityPicker(); break;
    case Control::Effect: openEffectsPicker(); break;
    case Control::Mode: cycleMode(); break;
    case Control::Style: cyclePlayerStyle(); break;
    case Control::Queue:
        if (play_queue_.empty()) return;
        if (screen_ != Screen::Player) enter(Screen::Player);
        else if (artist_request_ || detail_request_) cancelBrowseTasks();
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
        else if (index == 6) openCloudSongs();
        break;
    case Command::MineLoadMore:
        if (screen_ == Screen::Home && page_ == Page::Mine && home_view_ != HomeView::Main) {
            nav_focused_ = mine_sections_focused_ = false;
            requestMineMore();
        }
        break;
    case Command::MineSection:
        nav_focused_ = false;
        mine_sections_focused_ = true;
        selectMineSection(index);
        break;
    case Command::SubGridItem:
        if (index < 0 || index >= subGridCount()) break;
        mine_sections_focused_ = nav_focused_ = mine_more_focused_ = false;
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
        if (valid(search_history_)) runSearch(search_history_[index], search_tab_, 0);
        break;
    case Command::SearchHotKeyword:
    case Command::SearchSuggestedKeyword: {
        const auto &words = action.command == Command::SearchHotKeyword ? search_hot_words_ : search_suggestions_;
        if (valid(words)) {
            nav_focused_ = false;
            search_zone_ = search_top_idx_ = 0;
            runSearch(words[index], search_tab_, 0);
        }
        break;
    }
    case Command::SearchPage: {
        const int offset = search_offset_ + index * search_page_size;
        if ((index == -1 || index == 1) && searchPageEnabled(index)) {
            nav_focused_ = false;
            search_zone_ = 0;
            search_top_idx_ = index < 0 ? layout::search_previous_focus : layout::search_next_focus;
            runSearch(search_keyword_, search_tab_, offset);
        }
        break;
    }
    case Command::SearchClearHistory:
        search_history_.clear();
        storage::clearSearchHistory();
        search_sel_ = search_column_ = search_top_idx_ = search_zone_ = 0;
        ++ui_revision_;
        break;
    case Command::SearchResult:
        nav_focused_ = false;
        search_zone_ = 1;
        search_sel_ = index;
        if (search_tab_ == SearchTab::Comprehensive) {
            const int artists = static_cast<int>(search_artists_.size());
            search_column_ = (index < artists ? index : index - artists) % 2;
            if (valid(search_artists_)) {
                const auto &artist = search_artists_[index];
                openArtistAsync(artist.id, artist.name, artist.avatar);
            } else {
                playSong(search_songs_, index - artists);
            }
        } else if (search_tab_ == SearchTab::Songs && valid(search_songs_)) playSong(search_songs_, index);
        else if (search_tab_ == SearchTab::Artists && valid(search_artists_)) {
            const auto &artist = search_artists_[index];
            openArtistAsync(artist.id, artist.name, artist.avatar);
        } else if (search_tab_ == SearchTab::Playlists && valid(search_playlists_)) {
            const auto &list = search_playlists_[index];
            openPlaylistAsync(list.id, list.name, list.cover_url);
        }
        break;
    case Command::OpenMoreActions:
        player_more_focused_ = true;
        player_artist_focused_ = player_controls_focused_ = false;
        openMoreActionsPicker();
        break;
    case Command::MoreDismiss: closeMorePopup(); break;
    case Command::MoreChoose: chooseMore(index); break;
    case Command::PlaylistTargetChoose: choosePlaylistTarget(index); break;
    case Command::SleepTimerCycle:
        settings_focus_.row = action.secondary;
        cycleSleepTimer();
        break;
    case Command::PlaylistSubscribe:
        if (screen_ != Screen::Playlist || !canSubscribePlaylist()) break;
        detail_focus_ = DetailFocus::Subscribe;
        toggleSubscribeCurrentPlaylist();
        break;
    case Command::ArtistDetailTab:
        if (screen_ != Screen::Playlist || detail_kind_ != ApiTaskKind::OpenArtist || (index != 0 && index != 1)) break;
        setArtistTab(index == 1);
        break;
    case Command::ArtistAlbumOpen:
        if (screen_ == Screen::Playlist && detail_kind_ == ApiTaskKind::OpenArtist &&
            artist_detail_.albums_tab && valid(artist_detail_.albums)) {
            artist_detail_.album_selected = index;
            if (view_.artist_album_list)
                artist_detail_.album_scroll = std::max(0, lv_obj_get_scroll_y(view_.artist_album_list));
            detail_focus_ = DetailFocus::Item;
            const auto &album = artist_detail_.albums[index];
            openAlbumAsync(album.id, album.name, album.cover_url);
        }
        break;
    case Command::ArtistAlbumsMore:
        if (screen_ != Screen::Playlist || detail_kind_ != ApiTaskKind::OpenArtist || !artist_detail_.albums_tab) break;
        if (view_.artist_album_list)
            artist_detail_.album_scroll = std::max(0, lv_obj_get_scroll_y(view_.artist_album_list));
        detail_focus_ = DetailFocus::More;
        requestArtistAlbums();
        break;
    case Command::TrackLoadMore:
        if (screen_ != Screen::Playlist) break;
        detail_focus_ = DetailFocus::More;
        requestMoreTracks();
        break;
    case Command::PlayAll:
        if (tracks_.empty()) break;
        detail_focus_ = DetailFocus::PlayAll;
        playSong(tracks_, 0);
        break;
    case Command::Track:
        if (valid(tracks_)) {
            track_sel_ = index;
            detail_focus_ = DetailFocus::Item;
            playSong(tracks_, index);
        }
        break;
    case Command::TurnPage: {
        const int pages = layout::PlaylistDetail::pages(static_cast<int>(tracks_.size()));
        if (pages) {
            const int per_page = layout::PlaylistDetail::per_page;
            track_sel_ = std::clamp(track_sel_ / per_page + index, 0, pages - 1) * per_page;
            detail_focus_ = DetailFocus::Item;
        }
        break;
    }
    case Command::Control:
        if (valid(layout::control_order)) {
            if (screen_ == Screen::Player) {
                player_control_index_ = index;
                player_more_focused_ = player_artist_focused_ = false;
                player_controls_focused_ = true;
            } else if (screen_ == Screen::Playlist) {
                compact_control_index_ = layout::controlIndex(layout::compact_control_order, layout::control_order[index]);
                detail_focus_ = DetailFocus::Controls;
            }
            performPlaybackControl(layout::control_order[index]);
        }
        break;
    case Command::Seek:
        if (!playback::canCommitSeek(action.serial, play_serial_, serial_play_pending_)) break;
        if (screen_ == Screen::Player) player_more_focused_ = player_controls_focused_ = player_artist_focused_ = false;
        player_.seek(player_.duration() * index / 10000.0);
        break;
    case Command::LyricSeek: {
        if (screen_ != Screen::Player || pure_mode_ || serial_play_pending_ ||
            lyrics_status_ != LyricsStatus::Loaded || lyrics_song_ != playing_id_ || !valid(lyrics_)) break;
        const auto state = player_.state();
        const auto time = lyricSeekTime(lyrics_[index].time, player_.duration(),
                                        state == Player::State::Playing || state == Player::State::Paused);
        if (time) {
            player_.seek(*time);
            player_last_input_ = clockSeconds();
        }
        break;
    }
    case Command::OpenCurrentArtist: openCurrentArtist(); break;
    case Command::ArtistChoose: selectCurrentArtist(index); break;
    case Command::ArtistDismiss: goBack(); break;
    case Command::EffectsOpen: openEffectsPicker(); break;
    case Command::EffectsTab: setEffectsTab(index); break;
    case Command::EffectsChoose: if (action.secondary == effects_picker_tab_) chooseEffect(index); break;
    case Command::EffectsReset:
        applyEffects(0, 0);
        effects_picker_index_ = 0;
        break;
    case Command::EffectsDismiss: goBack(); break;
    case Command::QueueItem: if (valid(play_queue_)) { queue_sel_ = index; playSong(play_queue_, index); } break;
    case Command::QualityChoose: selectQuality(index); break;
    case Command::QualityDismiss: goBack(); break;
    case Command::PureModeEnter: enterPureMode(); break;
    case Command::ScreenOff: enterScreenOff(clockSeconds()); break;
    case Command::VinylStyle: setPlayerStyle(PlayerStyle::Vinyl); break;
    case Command::AutoScreenOff:
        settings_focus_.row = action.secondary;
        settings_.auto_screen_off = (settings_.auto_screen_off + 1) % playback::screen_off_minutes.size();
        saveUserSettings();
        break;
    case Command::QueueClose: if (queue_drawer_open_) goBack(); break;
    case Command::QueueHandoff: if (screen_ == Screen::Player && queue_drawer_open_) handoffToBackground(); break;
    case Command::CacheClose: closeAudioCachePopup(); break;
    case Command::CachePlay:
    case Command::CacheRemove:
        if (valid(audio_cache_entries_) && audio_cache_entries_[index].id == action.serial) {
            audio_cache_selected_ = index;
            if (action.command == Command::CachePlay) playCachedSongs(index);
            else removeAudioCacheEntry(action.serial);
        }
        break;
    case Command::SettingsTab:
        if (!valid(layout::settings_tabs)) break;
        settings_focus_ = {index, -1};
        break;
    case Command::SettingsAction:
        settings_focus_.row = action.secondary;
        switch (index) {
        case 0: openQualityPicker(); break;
        case 1: cycleMode(); break;
        case 2: cyclePlayerStyle(); break;
        case 3: settings_.auto_immersive = !settings_.auto_immersive; saveUserSettings(); break;
        case 4: settings_.lyric_display = (settings_.lyric_display + 1) % 3; ++lyric_revision_; saveUserSettings(); break;
        case 5: applyEffects((settings_.eq_preset + 1) % (AudioDsp::eq_count + 1), settings_.reverb_preset); break;
        case 6: applyEffects(settings_.eq_preset, (settings_.reverb_preset + 1) % (AudioDsp::reverb_count + 1)); break;
        case 7: handoffToBackground(); break;
        case 8:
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
        case 9: clearResumeAndRecent(); break;
        case 10: clearCoverCache(); toast("已清除图片缓存"); break;
        case 11: if (uid_) requestLogout(); else startLogin(); break;
        case 12: requestAudioCacheEntries(); break;
        }
        break;
    }
}

} // namespace ntv
