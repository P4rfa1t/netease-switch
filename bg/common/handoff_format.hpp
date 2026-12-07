#pragma once

#include "ipc_protocol.hpp"

namespace ntv::bg {

inline constexpr char kBgDirectory[] = "sdmc:/switch/netease-switch/bg";
inline constexpr char kMusicDirectory[] = "sdmc:/switch/netease-switch/bg/music";
inline constexpr char kHandoffDirectory[] = "sdmc:/switch/netease-switch/bg/handoff";
inline constexpr char kHandoffManifest[] = "sdmc:/switch/netease-switch/bg/handoff/queue.bin";
// Horizon SD files allow one write handle per path. Use append mode on this file to
// serialize publication and pruning across processes, including after process exit.
inline constexpr char kHandoffLock[] = "sdmc:/switch/netease-switch/bg/handoff/queue.lock";

inline constexpr char kCaCertPath[] = "sdmc:/switch/netease-switch/bg/cacert.pem";
inline constexpr char kCaCertPreviousPath[] = "sdmc:/switch/netease-switch/bg/cacert.pem.prev";
inline constexpr char kMusicUPath[] = "sdmc:/switch/netease-switch/music_u.txt";
inline constexpr char kDeviceIdPath[] = "sdmc:/switch/netease-switch/device_id.txt";

enum HandoffEntryFlag : uint32_t { LocalMp3 = 0, OnlineOnly = 1 };

inline constexpr uint32_t kHandoffMagic = 0x5156544E; // NTVQ, little endian
inline constexpr uint32_t kHandoffVersion = 2;

// On disk: header followed by count entries, all little endian.
struct alignas(8) HandoffHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    uint32_t selected_index;
    uint32_t elapsed_ms;
    PlayMode play_mode;
    uint32_t volume_pct;
    uint32_t reserved;
    uint64_t source_playlist_id;
};

struct alignas(8) HandoffEntry {
    uint64_t song_id;
    uint32_t duration_ms;
    uint32_t flags;
    char filename[128];
    char title[128];
    char artist[80];
};

static_assert(std::is_standard_layout_v<HandoffHeader> && std::is_trivial_v<HandoffHeader> &&
              sizeof(HandoffHeader) == 40 && alignof(HandoffHeader) == 8 &&
              offsetof(HandoffHeader, source_playlist_id) == 32);
static_assert(std::is_standard_layout_v<HandoffEntry> && std::is_trivial_v<HandoffEntry> &&
              sizeof(HandoffEntry) == 352 && alignof(HandoffEntry) == 8 &&
              offsetof(HandoffEntry, filename) == 16 && offsetof(HandoffEntry, title) == 144 &&
              offsetof(HandoffEntry, artist) == 272);

} // namespace ntv::bg
