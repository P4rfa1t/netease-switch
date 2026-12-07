#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "app_layout.hpp"

namespace ntv {

enum class DetailFocus { Back, HotSongs, Albums, Subscribe, PlayAll, Item, Previous, Next, More, Controls };

struct DetailNavigation {
    using P = layout::PlaylistDetail;

    bool artist = false;
    bool albums = false;
    bool subscribe = false;
    bool play_all = false;
    bool more = false;
    int count = 0;

    DetailFocus normalize(DetailFocus focus, int &selected) const {
        selected = std::clamp(selected, 0, std::max(0, count - 1));
        const auto top = header();
        if (std::find(top.begin(), top.end(), focus) != top.end()) return focus;
        if (focus == DetailFocus::Item && count) return focus;
        if (focus == DetailFocus::Controls) return focus;
        const auto actions = footer(selected);
        if (std::find(actions.begin(), actions.end(), focus) != actions.end()) return focus;
        if (focus == DetailFocus::More && count) return DetailFocus::Item;
        return last(top);
    }

    DetailFocus move(DetailFocus focus, int &selected, int dx, int dy) const {
        focus = normalize(focus, selected);
        if (!dx && !dy) return focus;
        const auto top = header();
        const auto actions = footer(selected);
        if (focus == DetailFocus::Controls)
            return dy < 0 ? last(actions, count ? DetailFocus::Item : last(top)) : focus;
        if (std::find(top.begin(), top.end(), focus) != top.end()) {
            const auto next = adjacent(top, focus, dy ? dy : dx);
            if (dy > 0 && next == focus)
                return count ? DetailFocus::Item : more ? DetailFocus::More : DetailFocus::Controls;
            return next;
        }
        if (focus != DetailFocus::Item) {
            if (dy < 0) return count ? DetailFocus::Item : last(top);
            if (dy > 0) return DetailFocus::Controls;
            return adjacent(actions, focus, dx);
        }
        return albums ? moveAlbum(selected, dx, dy) : moveTrack(selected, dx, dy, actions);
    }

private:
    // Back doubles as the empty-state header when there are no available actions.
    std::array<DetailFocus, 3> header() const {
        using F = DetailFocus;
        if (artist) return {F::HotSongs, F::Albums, play_all ? F::PlayAll : F::Back};
        return {subscribe ? F::Subscribe : F::Back, play_all ? F::PlayAll : F::Back, F::Back};
    }

    std::array<DetailFocus, 3> footer(int selected) const {
        using F = DetailFocus;
        const int page = selected / P::per_page;
        return {!albums && page > 0 ? F::Previous : F::Back,
                !albums && page + 1 < P::pages(count) ? F::Next : F::Back,
                more && (albums || page + 1 >= P::pages(count)) ? F::More : F::Back};
    }

    static DetailFocus last(const std::array<DetailFocus, 3> &items, DetailFocus fallback = DetailFocus::Back) {
        for (auto it = items.rbegin(); it != items.rend(); ++it)
            if (*it != DetailFocus::Back) return *it;
        return fallback;
    }

    static DetailFocus adjacent(const std::array<DetailFocus, 3> &items, DetailFocus focus, int delta) {
        const int start = static_cast<int>(std::find(items.begin(), items.end(), focus) - items.begin());
        for (int i = start + delta; i >= 0 && i < static_cast<int>(items.size()); i += delta)
            if (items[i] != DetailFocus::Back) return items[i];
        return focus;
    }

    DetailFocus moveAlbum(int &selected, int dx, int dy) const {
        using F = DetailFocus;
        constexpr int columns = P::album_columns;
        if (dy < 0 && selected < columns) return F::Albums;
        if (dy > 0 && selected / columns == (count - 1) / columns) return more ? F::More : F::Controls;
        if (dy) selected = std::min(count - 1, selected + dy * columns);
        else if (dx && selected % columns + dx >= 0 && selected % columns + dx < columns)
            selected = std::min(count - 1, selected + dx);
        return F::Item;
    }

    DetailFocus moveTrack(int &selected, int dx, int dy, const std::array<DetailFocus, 3> &actions) const {
        using F = DetailFocus;
        const int page = selected / P::per_page;
        const int column = (selected % P::per_page) / P::rows;
        const int row = selected % P::rows;
        if (dy < 0 && row == 0) return column == 0 && subscribe ? F::Subscribe : last(header());
        if (dy > 0 && (row + 1 == P::rows || selected + 1 == count))
            return column == 0 && actions[0] == F::Previous ? F::Previous : last(actions, F::Controls);
        if (dy) selected += dy;
        else if (dx < 0 && (column || page)) selected -= P::rows;
        else if (dx > 0) {
            const int next_column = selected - row + P::rows;
            if (next_column < count) selected = std::min(next_column + row, count - 1);
            else if (actions[2] == F::More) return F::More;
        }
        return F::Item;
    }
};

struct SettingsFocus {
    int tab = 0;
    int row = -1;

    void move(int dx, int dy, int rows, bool activate = false) {
        if (row < 0 || !rows) {
            row = -1;
            const int next = std::clamp(tab + dx, 0, static_cast<int>(layout::settings_tabs.size()) - 1);
            if (next != tab) {
                tab = next;
            } else if (rows && (dy > 0 || activate)) row = 0;
        } else {
            row = std::clamp(row + dy, -1, rows - 1);
        }
    }
};

inline std::string localCalendarDate() {
    const auto now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    if (::localtime_s(&local, &now) != 0) return {};
#else
    if (!::localtime_r(&now, &local)) return {};
#endif
    char date[16];
    if (!std::strftime(date, sizeof(date), "%Y-%m-%d", &local)) return {};
    return date;
}

template<class Api, class Artists, class Songs>
bool searchComprehensive(Api &api, const std::string &keyword, Artists &artists, Songs &songs,
                         const std::atomic<bool> *cancel) {
    int total = 0;
    const bool artists_ok = api.searchArtists(keyword, 4, 0, artists, total, cancel);
    if (cancel && cancel->load()) return false;
    const bool songs_ok = api.searchSongs(keyword, 24, 0, songs, total, cancel);
    if (!artists_ok) artists.clear();
    else if (artists.size() > 4) artists.resize(4);
    if (!songs_ok) songs.clear();
    else if (songs.size() > 24) songs.resize(24);
    return artists_ok || songs_ok;
}

inline int adjacentSearchRow(int index, int column, int artists, int songs, int direction) {
    const int base = index < artists ? 0 : artists;
    const int count = index < artists ? artists : songs;
    const int row = (index - base) / 2 + direction;
    const int next = 2 * row;
    if (next >= 0 && next < count) return base + std::min(next + column, count - 1);
    if (direction < 0 && index >= artists && artists)
        return std::min(((artists - 1) / 2) * 2 + column, artists - 1);
    if (direction > 0 && index < artists && songs) return artists + std::min(column, songs - 1);
    return direction < 0 ? -1 : index;
}

template<class Song>
int updateHeartbeatQueue(std::vector<Song> &queue, int current, bool replace_upcoming,
                         std::vector<Song> &recommendations) {
    if (current < 0 || static_cast<size_t>(current) >= queue.size()) return 0;
    const size_t keep = replace_upcoming ? static_cast<size_t>(current) + 1 : queue.size();
    std::set<uint64_t> seen;
    for (size_t i = 0; i < keep; ++i) seen.insert(queue[i].id);
    recommendations.erase(std::remove_if(recommendations.begin(), recommendations.end(), [&](const Song &song) {
        return !song.id || !seen.insert(song.id).second;
    }), recommendations.end());
    if (recommendations.empty()) return 0;
    queue.reserve(keep + recommendations.size());
    queue.resize(keep);
    queue.insert(queue.end(), std::make_move_iterator(recommendations.begin()),
                 std::make_move_iterator(recommendations.end()));
    return static_cast<int>(recommendations.size());
}

inline std::optional<double> lyricSeekTime(double timestamp, double duration, bool seekable) {
    if (!seekable || duration <= 0 || !std::isfinite(duration) || !std::isfinite(timestamp)) return std::nullopt;
    return std::clamp(timestamp, 0.0, duration);
}

} // namespace ntv
