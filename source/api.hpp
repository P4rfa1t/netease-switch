#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "http.hpp"
#include "json.hpp"

namespace ntv {

namespace tv { enum class AudioQuality; }

struct SongArtist {
    uint64_t id = 0;
    std::string name;
};

void appendSongArtists(const nlohmann::json &array, std::vector<SongArtist> &out);

struct Song {
    uint64_t id = 0;
    std::string name;
    std::string artist;
    std::string album;
    std::string cover_url;
    int duration_ms = 0;
    std::vector<SongArtist> artists{}; // Named, nonzero IDs, unique in credit order.
    int fee = 0;
    bool playable = true;
};

struct Playlist {
    uint64_t id = 0;
    std::string name;
    int track_count = 0;
    int64_t play_count = 0;
    int special_type = 0;
    bool subscribed = false;
    std::string creator;
    std::string cover_url;
    uint64_t creator_id = 0;
    int64_t publish_time_ms = 0; // Album release time, when supplied by the API.
};

struct ArtistAlbumPage {
    std::string cursor;
    int offset = 0;
    int total = 0;
    bool more = true;
    bool use_offset = false;
};

struct Artist {
    uint64_t id = 0;
    std::string name;
    std::string alias;
    std::string avatar;
    int track_count = 0;
    int album_count = 0;
};

enum class CardKind {
    Playlist,
    Entry,
    Song,
    Album,
    Artist,
    Radio,
    Video,
    Resume,
    Other,
};

struct HomeCard {
    CardKind kind = CardKind::Other;
    std::string showType;
    std::string resourceType;
    std::string title;
    std::string subtitle;
    std::string cover;
    std::string target; // nmcloudmusictv://ng/...
    uint64_t id = 0;
    int track_count = 0;
    int64_t play_count = 0;
    int duration_ms = 0;
};

struct HomeBlock {
    std::string blockCode;
    std::string showType; // BANNER / BIG_CARD / ENTRY / PLAYLIST / MUSIC / RADIO / VIDEO / GREETING / ...
    std::string title;
    std::vector<HomeCard> cards;
};

struct BannerItem {
    uint64_t resource_id = 0;
    std::string resource_type;
    std::string title;
    std::string subtitle;
    std::string pic_url;
    std::string target_url;
};

class NetEaseApi {
public:
    explicit NetEaseApi(HttpClient &http, std::string device = {}, std::string session = {}, uint64_t uid = 0);

    void loadSession();
    bool loggedIn() const;
    const std::string &lastError() const { return last_error_; }

    bool account(uint64_t &uid, std::string &nickname,
                 std::string *avatar = nullptr, std::string *vip = nullptr,
                 const std::atomic<bool> *cancel = nullptr);

    bool qrCreate(std::string &unikey, const std::atomic<bool> *cancel = nullptr);
    int qrCheck(const std::string &unikey, std::string *new_music_u = nullptr,
                const std::atomic<bool> *cancel = nullptr);

    bool homeBlocks(std::vector<HomeBlock> &out, int cursor = 0,
                    const std::string &next_tokens = {}, std::string *out_next = nullptr,
                    const std::atomic<bool> *cancel = nullptr);
    bool dailySongs(std::vector<Song> &out, const std::atomic<bool> *cancel = nullptr);
    bool recentSongs(std::vector<Song> &out, const std::atomic<bool> *cancel = nullptr);
    bool userPlaylists(std::vector<Playlist> &out, const std::atomic<bool> *cancel = nullptr);
    bool createdPlaylists(std::vector<Playlist> &out, const std::atomic<bool> *cancel);
    bool collectedPlaylists(std::vector<Playlist> &out, const std::atomic<bool> *cancel = nullptr);
    bool profileBackground(std::string &url, const std::atomic<bool> *cancel = nullptr);
    bool mineBanners(std::vector<BannerItem> &out, const std::atomic<bool> *cancel = nullptr);
    bool toplists(std::vector<Playlist> &out, const std::atomic<bool> *cancel = nullptr);
    bool recommendPlaylists(std::vector<Playlist> &out, const std::atomic<bool> *cancel = nullptr);
    bool playlistSquare(const std::string &category, std::vector<Playlist> &out,
                        const std::atomic<bool> *cancel = nullptr);
    bool heartbeatRecommendations(uint64_t song_id, uint64_t liked_playlist_id,
                                  const std::vector<uint64_t> &exclude_ids, int want,
                                  std::vector<Song> &out, const std::atomic<bool> *cancel);
    bool heartBeatSongs(const std::vector<uint64_t> &exclude_ids, int want, std::vector<Song> &out,
                        const std::atomic<bool> *cancel = nullptr);
    bool newSongs(std::vector<Song> &out, const std::atomic<bool> *cancel = nullptr);
    bool playlistDetail(uint64_t id, std::vector<Song> &out, std::string &name,
                        std::string *cover = nullptr, const std::atomic<bool> *cancel = nullptr,
                        Playlist *metadata = nullptr, std::vector<uint64_t> *track_ids = nullptr);
    // Returns available songs in request order, omitting IDs not returned by the server.
    bool songsByIds(const std::vector<uint64_t> &ids, std::vector<Song> &out,
                    const std::atomic<bool> *cancel);
    bool subscribePlaylist(uint64_t playlist_id, bool subscribe, const std::atomic<bool> *cancel);
    bool createPlaylist(const std::string &name, Playlist &out, const std::atomic<bool> *cancel);
    bool manipulatePlaylistTracks(uint64_t playlist_id, uint64_t song_id, bool add, const std::atomic<bool> *cancel);
    bool dislikeSong(uint64_t song_id, const std::atomic<bool> *cancel);
    bool radioPrograms(uint64_t radio_id, int limit, int offset, std::vector<Song> &out, bool &more,
                       const std::atomic<bool> *cancel = nullptr, int *next_offset = nullptr);
    bool radioPrograms(uint64_t radio_id, std::vector<Song> &out,
                       const std::atomic<bool> *cancel = nullptr);
    bool privateFm(std::vector<Song> &out, const std::atomic<bool> *cancel);
    bool fmTrash(uint64_t song_id, const std::atomic<bool> *cancel);
    bool fmSkip(uint64_t song_id, const std::atomic<bool> *cancel);
    std::vector<std::string> playlistPreview(uint64_t id, const std::atomic<bool> *cancel);
    // Accepts the original bitrate values and the persisted quality indices 0 through 7.
    bool songUrl(uint64_t id, int br, std::string &url, std::string &error,
                 const std::atomic<bool> *cancel = nullptr);
    // With a valid URL, error is empty or contains a quality downgrade notice.
    bool songUrl(uint64_t id, tv::AudioQuality quality, std::string &url, std::string &error,
                 const std::atomic<bool> *cancel = nullptr, int *actual_quality_index = nullptr);
    bool songChorus(uint64_t song_id, int &start_ms, int &end_ms, const std::atomic<bool> *cancel);
    bool scrobble(uint64_t song_id, uint64_t source_id, int played_seconds, const std::atomic<bool> *cancel);
    bool vipInfo(std::string &summary, const std::atomic<bool> *cancel);
    bool cloudSongs(int limit, int offset, std::vector<Song> &out, bool &more,
                    const std::atomic<bool> *cancel, int *next_offset = nullptr);
    bool lyricFull(uint64_t id, std::string &lrc, std::string &translated,
                   std::string &roman, bool &instrumental,
                   const std::atomic<bool> *cancel = nullptr);
    bool defaultSearchKeyword(std::string &label, const std::atomic<bool> *cancel);
    bool searchHotChart(std::vector<std::string> &out, const std::atomic<bool> *cancel);
    bool searchSuggest(const std::string &keyword, std::vector<std::string> &out, const std::atomic<bool> *cancel);
    bool searchSongs(const std::string &keyword, int limit, int offset,
                     std::vector<Song> &out, int &total,
                     const std::atomic<bool> *cancel = nullptr);
    bool searchArtists(const std::string &keyword, int limit, int offset,
                       std::vector<Artist> &out, int &total,
                       const std::atomic<bool> *cancel = nullptr);
    bool searchPlaylists(const std::string &keyword, int limit, int offset,
                         std::vector<Playlist> &out, int &total,
                         const std::atomic<bool> *cancel = nullptr);
    bool likedSongIds(std::vector<uint64_t> &out, const std::atomic<bool> *cancel = nullptr);
    bool likeSong(uint64_t id, bool like, const std::atomic<bool> *cancel = nullptr);

    bool albumSongs(uint64_t album_id, std::vector<Song> &out, std::string &name,
                    std::string &cover, const std::atomic<bool> *cancel = nullptr);
    bool artistHotSongs(uint64_t artist_id, std::vector<Song> &out, std::string &name,
                        std::string *cover = nullptr, const std::atomic<bool> *cancel = nullptr);
    bool artistDetail(uint64_t artist_id, std::string &brief, int &song_count, int &album_count,
                      const std::atomic<bool> *cancel, std::string *name = nullptr, std::string *cover = nullptr);
    bool artistAlbums(uint64_t artist_id, int limit, ArtistAlbumPage &page, std::vector<Playlist> &out,
                      const std::atomic<bool> *cancel);
    bool followedArtists(std::vector<Artist> &out, std::string &cursor, bool &more, std::string &error,
                         const std::atomic<bool> *cancel = nullptr);
    bool followedArtists(std::vector<Artist> &out, std::string &error,
                         const std::atomic<bool> *cancel = nullptr);
    bool collectedAlbums(int limit, int offset, std::vector<Playlist> &out, bool &more, std::string &error,
                         const std::atomic<bool> *cancel = nullptr, int *next_offset = nullptr);
    bool collectedAlbums(std::vector<Playlist> &out, std::string &error,
                         const std::atomic<bool> *cancel = nullptr);
    bool subscribedVoices(int limit, int offset, std::vector<Playlist> &out, bool &more, std::string &error,
                          const std::atomic<bool> *cancel = nullptr, int *next_offset = nullptr);
    bool subscribedVoices(std::vector<Playlist> &out, std::string &error,
                          const std::atomic<bool> *cancel = nullptr);

    std::string deviceId() const { return device_id_; }
    uint64_t uid() const { return uid_; }
    void setUid(uint64_t uid) { uid_ = uid; }
    void setMusicU(const std::string &value);
    void logoutRemote(const std::atomic<bool> *cancel);
    void clearSession();
    std::string musicU() const { return music_u_; }

    static Song parseSong(const nlohmann::json &j);
    bool songArtists(uint64_t song_id, std::vector<SongArtist> &out, const std::atomic<bool> *cancel);
    static uint64_t queryParamU64(const std::string &url, const std::string &key);

private:
    bool minePlaylistSection(const char *path, bool subscribed, std::vector<Playlist> &out,
                             const std::atomic<bool> *cancel);
    nlohmann::json call(const std::string &path, const nlohmann::json &body,
                        const nlohmann::json &query = nlohmann::json(),
                        const std::atomic<bool> *cancel = nullptr);
    nlohmann::json headerJson();
    std::string cookieHeader() const;

    HttpClient &http_;
    std::string device_id_;
    std::string music_u_;
    bool tvHeartbeatSongs(const std::vector<uint64_t> &exclude_ids, int want, int rounds,
                          std::vector<Song> &out, const std::atomic<bool> *cancel);
    uint64_t uid_ = 0;
    uint64_t request_sequence_ = 0;
    std::string last_error_;
};

} // namespace ntv
