#define DR_MP3_IMPLEMENTATION
#include "mp3_stream.hpp"
#include "mp3_resampler.hpp"
#include "bg_queue.hpp"
#include "mp3_verify.hpp"
#include "eapi_lite.hpp"

#include <openssl/evp.h>
#include <future>
#include <thread>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {
using namespace ntv::bg;
namespace fs = std::filesystem;

void check(bool condition, const char* text, int line) {
    if (condition) return;
    std::fprintf(stderr, "line %d: %s\n", line, text);
    std::exit(1);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

bool same(StereoFrame a, StereoFrame b) { return a.left == b.left && a.right == b.right; }

void testResampler() {
    constexpr std::size_t input_frames = 147 * 257;
    std::vector<int16_t> input;
    for (std::size_t i = 0; i < input_frames; ++i) {
        const auto v = static_cast<int16_t>(static_cast<int>(i * 311 % 65535) - 32767);
        input.push_back(v);
        input.push_back(static_cast<int16_t>(-v));
    }
    const auto render = [&](uint32_t rate, uint32_t target, std::size_t block) {
        Mp3Resampler resampler;
        CHECK(resampler.reset(rate, target, 2));
        std::vector<StereoFrame> output;
        auto emit = [&](StereoFrame sample) { output.push_back(sample); };
        for (std::size_t i = 0; i < input_frames; i += block) {
            resampler.push(input.data() + 2 * i, std::min(block, input_frames - i), emit);
        }
        resampler.finish(emit);
        resampler.finish(emit);
        return output;
    };
    const auto whole = render(44100, 48000, input_frames);
    CHECK(whole.size() == 160 * 257);
    for (const auto block : {1, 73, 512, 1152}) {
        const auto split = render(44100, 48000, block);
        CHECK(split.size() == whole.size());
        CHECK(std::equal(split.begin(), split.end(), whole.begin(), same));
    }
    for (std::size_t i = 0; i < whole.size(); ++i) {
        const std::size_t src = i * 147 / 160;
        const auto fraction = static_cast<int>(i * 147 % 160);
        const auto a = input[src * 2];
        const auto b = input[std::min(input_frames - 1, src + 1) * 2];
        CHECK(whole[i].left == (a * (160 - fraction) + b * fraction) / 160);
        CHECK(whole[i].right == -whole[i].left);
    }
    for (const auto rate : {8000u, 22050u, 32000u, 48000u, 96000u}) {
        for (const auto level : {INT16_MIN, 0, INT16_MAX}) {
            std::array<int16_t, 137> pcm{};
            pcm.fill(static_cast<int16_t>(level));
            std::size_t out_count = 0;
            const auto emit = [&](StereoFrame sample) {
                CHECK(sample.left == level && sample.right == level);
                ++out_count;
            };
            Mp3Resampler resampler;
            CHECK(resampler.reset(rate, 48000, 1));
            resampler.push(pcm.data(), pcm.size(), emit);
            resampler.finish(emit);
            CHECK(out_count == (pcm.size() * 48000 + rate - 1) / rate);
        }
    }
    CHECK(render(48000, 44100, 7).size() == (input_frames * 44100 + 47999) / 48000);
    Mp3Resampler invalid;
    CHECK(!invalid.reset(44100, 48000, 3));
    CHECK(!invalid.reset(0, 48000, 1));
    CHECK(!invalid.reset(44100, 0, 1));
    std::array<int16_t, 4> extremes{INT16_MIN, INT16_MAX, INT16_MAX, INT16_MIN};
    std::vector<StereoFrame> midpoint;
    const auto emit = [&](StereoFrame sample) { midpoint.push_back(sample); };
    CHECK(invalid.reset(24000, 48000, 2));
    invalid.push(extremes.data(), 2, emit);
    invalid.finish(emit);
    CHECK(midpoint.size() == 4 && same(midpoint[1], {0, 0}));

    StereoRing<3> ring;
    StereoFrame frame{};
    CHECK(!ring.peek(0, frame) && !ring.discard(1));
    CHECK(ring.push({1, 2}) && ring.push({3, 4}) && ring.push({5, 6}));
    CHECK(!ring.push({7, 8}) && ring.free() == 0);
    CHECK(ring.discard(2) && ring.push({9, 10}));
    CHECK(ring.peek(0, frame) && same(frame, {5, 6}));
    CHECK(ring.peek(1, frame) && same(frame, {9, 10}));
    ring.clear();
    CHECK(ring.size() == 0 && ring.free() == 3);
}

void testProtocol() {
    CHECK(compatible(1) && !compatible(0) && !compatible(2));
    CHECK(static_cast<uint32_t>(Command::ReloadHandoff) == 32);
    CHECK(static_cast<uint32_t>(Command::SetOnlineQueue) == 64);
    CHECK(static_cast<uint32_t>(Command::SetSessionDirty) == 65);
    CHECK(static_cast<uint32_t>(Command::SetOnlineQuality) == 66);
    CHECK(static_cast<uint32_t>(PlayMode::Heartbeat) == 3);
    CHECK(static_cast<uint32_t>(Command::SwitchSource) == 33);
    CHECK(SourceHandoff == 8 && HandoffAvailable == 16);
    CHECK(sizeof(HandoffEntry) == 352 && sizeof(HandoffHeader) == 40);

    char small[6];
    copyUtf8(small, u8"音乐");
    CHECK(std::string_view(small) == u8"音" && small[5] == 0);
    char exact[7];
    copyUtf8(exact, u8"音乐");
    CHECK(std::string_view(exact) == u8"音乐");
    char supplementary[5];
    copyUtf8(supplementary, u8"𠮷x");
    CHECK(std::string_view(supplementary) == u8"𠮷");
    char bad[16];
    copyUtf8(bad, "a\xED\xA0\x80\xFF\nb");
    CHECK(std::string_view(bad) == "a?????b");
    copyUtf8(bad, std::string_view("abc\0d", 5));
    CHECK(std::string_view(bad) == "abc" && bad[4] == 0);

    // Golden libnx non-domain TLS message. HIPC's raw words begin at byte 8,
    // SFCI/SFCO at byte 16 and the protocol POD at byte 32.
    alignas(16) std::array<unsigned char, cmif::kTlsSize> tls{
        4, 0, 0, 0, 11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        'S', 'F', 'C', 'I', 0, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0,
        1, 0, 0, 0, 127, 0, 0, 0, 0x78, 0x56, 0x34, 0x12,
    };
    CHECK(cmif::dataWords(sizeof(Request)) == tls[4]);
    Command command{};
    Request request{};
    CHECK(cmif::decodeRequest(tls.data() + 16, tls[4], command, request) == 0);
    CHECK(command == Command::SelectTrack && request.value == 127 && request.queue_revision == 0x12345678);
    CHECK(cmif::decodeRequest(tls.data() + 16, 10, command, request) == result(Error::BadRequest));
    tls[32] = 2;
    CHECK(cmif::decodeRequest(tls.data() + 16, 11, command, request) == result(Error::VersionMismatch));
    tls[16] = 0;
    CHECK(cmif::decodeRequest(tls.data() + 16, 11, command, request) == result(Error::BadRequest));

    tls.fill(0);
    BgTrackInfo info{5, 7, "Title", "Artist"};
    cmif::encodeReply(tls.data() + 16, 0, &info, sizeof(info));
    const std::array<unsigned char, 40> prefix{
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        'S', 'F', 'C', 'O', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        5, 0, 0, 0, 7, 0, 0, 0,
    };
    CHECK(std::equal(prefix.begin(), prefix.end(), tls.begin()));
    CHECK(std::strcmp(reinterpret_cast<const char*>(tls.data() + 40), "Title") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(tls.data() + 168), "Artist") == 0);
    CHECK(cmif::dataWords(sizeof(info)) == 62 && tls[255] == 0);
    tls.fill(0);
    cmif::encodeReply(tls.data() + 16, result(Error::StaleQueue), nullptr, 0);
    CHECK((uint32_t{tls[24]} | (uint32_t{tls[25]} << 8)) == result(Error::StaleQueue));
}

void testQueue(const fs::path& root) {
    const auto dir = root / "scan";
    CHECK(fs::create_directory(dir));
    BgQueue queue;
    uint32_t rng = 1;
    CHECK(queue.scan((root / "absent").string().c_str()) == BgQueue::ScanResult::Missing);
    CHECK(queue.scan(dir.string().c_str()) == BgQueue::ScanResult::Ok && queue.size() == 0);
    CHECK(queue.advance(0, PlayMode::Sequential, BgQueue::Advance::Next, rng) == kNoTrack);
    for (const char* name : {"A.MP3", "b.mp3", "c.mP3", ".hidden.mp3", "bad.wav", "bad.mp3.txt"}) {
        std::ofstream touch(dir / name);
        CHECK(touch.good());
    }
    CHECK(fs::create_directory(dir / "directory.mp3"));
#ifdef _WIN32
    const auto hidden = (dir / "hidden-attribute.mp3").string();
    { std::ofstream touch(hidden); CHECK(touch.good()); }
    CHECK(SetFileAttributesA(hidden.c_str(), FILE_ATTRIBUTE_HIDDEN));
#endif
    CHECK(queue.scan(dir.string().c_str()) == BgQueue::ScanResult::Ok && queue.size() == 3);
    BgTrackInfo track{};
    CHECK(queue.info(0, 41, track) && track.index == 0 && track.queue_revision == 41);
    CHECK(std::string_view(track.title) == "A" && track.artist[0] == 0);
    CHECK(!queue.info(3, 41, track) && !queue.info(kNoTrack, 41, track));
    char path[kPathCapacity];
    CHECK(queue.path(2, dir.string().c_str(), path) && fs::equivalent(path, dir / "c.mP3"));
    CHECK(!queue.path(kNoTrack, dir.string().c_str(), path));
    CHECK(queue.advance(2, PlayMode::Sequential, BgQueue::Advance::EndOfTrack, rng) == 0);
    CHECK(queue.advance(0, PlayMode::Sequential, BgQueue::Advance::Previous, rng) == 2);
    CHECK(queue.advance(kNoTrack, PlayMode::Sequential, BgQueue::Advance::Next, rng) == 0);
    CHECK(queue.advance(1, PlayMode::RepeatOne, BgQueue::Advance::EndOfTrack, rng) == 1);
    CHECK(queue.advance(1, PlayMode::RepeatOne, BgQueue::Advance::Next, rng) == 2);
    std::array<bool, kMaxTracks> skipped{};
    skipped[0] = skipped[2] = true;
    CHECK(queue.advance(0, PlayMode::RepeatOne, BgQueue::Advance::BadTrack, rng, &skipped) == 1);
    CHECK(queue.advance(2, PlayMode::Shuffle, BgQueue::Advance::BadTrack, rng, &skipped) == 1);
    skipped[1] = true;
    CHECK(queue.advance(2, PlayMode::Shuffle, BgQueue::Advance::BadTrack, rng, &skipped) == kNoTrack);
    CHECK(queue.advance(2, PlayMode::Sequential, BgQueue::Advance::BadTrack, rng, &skipped) == kNoTrack);
    std::array<bool, 3> seen{};
    for (int i = 0; i < 50; ++i) {
        const auto next = queue.advance(1, PlayMode::Shuffle, BgQueue::Advance::Next, rng);
        CHECK(next == 0 || next == 2);
        seen[next] = true;
    }
    CHECK(seen[0] && seen[2]);
    for (uint32_t i = 0; i < kMaxTracks; ++i) {
        std::ofstream touch(dir / (std::to_string(i) + ".mp3"));
        CHECK(touch.good());
    }
    CHECK(queue.scan(dir.string().c_str()) == BgQueue::ScanResult::Ok && queue.size() == kMaxTracks);
    const std::atomic<bool> cancel{true};
    CHECK(queue.scan(dir.string().c_str(), &cancel) == BgQueue::ScanResult::Cancelled && queue.size() == 0);
}


void testMp3Verification() {
    constexpr std::array<unsigned char, 4> frame{0xFF, 0xFB, 0x90, 0};
    std::vector<unsigned char> mp3(834);
    std::copy(frame.begin(), frame.end(), mp3.begin());
    std::copy(frame.begin(), frame.end(), mp3.begin() + 417);
    const auto verified = [](const auto& bytes) { return isVerifiedMp3(bytes.data(), bytes.size()); };
    CHECK(verified(mp3));
    CHECK(isVerifiedMp3(mp3.data(), 417));
    CHECK(!isVerifiedMp3(mp3.data(), 416));
    CHECK(!isVerifiedMp3(mp3.data(), 421));
    CHECK(!isVerifiedMp3(nullptr, 100));
    std::vector<unsigned char> tagged{'I', 'D', '3', 4, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0};
    tagged.insert(tagged.end(), mp3.begin(), mp3.end());
    CHECK(verified(tagged));
    tagged[5] = 0x10;
    const std::array<unsigned char, 10> footer{'3', 'D', 'I', 4, 0, 0x10, 0, 0, 0, 4};
    CHECK(!verified(tagged));
    tagged.insert(tagged.begin() + 14, footer.begin(), footer.end());
    CHECK(verified(tagged));
    tagged[6] = 0x80;
    CHECK(!verified(tagged));
    tagged[6] = 1;
    CHECK(!verified(tagged));
    tagged.resize(9);
    CHECK(!verified(tagged));
    for (const std::string_view prefix : {"fLaC", "OggS", "RIFF", "abcdftyp", " \r\n<!DOCTYPE html>"}) {
        auto non_mp3 = std::vector<unsigned char>(prefix.begin(), prefix.end());
        non_mp3.insert(non_mp3.end(), mp3.begin(), mp3.end());
        CHECK(!verified(non_mp3));
    }
    CHECK(!verified(std::vector<unsigned char>(8192, 0xFF)));
    for (const auto invalid : {std::array<unsigned char, 4>{0xFF, 0xEB, 0x90, 0},
                                {0xFF, 0xFD, 0x90, 0}, {0xFF, 0xFB, 0xF0, 0},
                                {0xFF, 0xFB, 0x9C, 0}}) {
        auto bad = mp3;
        std::copy(invalid.begin(), invalid.end(), bad.begin());
        std::copy(invalid.begin(), invalid.end(), bad.begin() + 417);
        CHECK(!verified(bad));
    }
}

void testHandoffWindow() {
    CHECK(isSafeBasename("123.mp3") && isSafeBasename(u8"歌.mp3"));
    for (const std::string_view bad : {"", ".", "..", ".mp3", "a..b.mp3", "../a.mp3",
                                       "dir/a.mp3", "dir\\a.mp3", "a:b.mp3", "a\n.mp3", "a\x7F.mp3", "a.flac"}) {
        CHECK(!isSafeBasename(bad));
    }
    CHECK(!isSafeBasename(std::string_view("a\0b.mp3", 7)));
    const auto window = [](std::size_t total, std::size_t selected, std::size_t limit) {
        std::array<std::size_t, 3> result{};
        handoffWindow(total, selected, limit, result[0], result[1], result[2]);
        return result;
    };
    using Window = std::array<std::size_t, 3>;
    CHECK((window(300, 0, kMaxTracks) == Window{0, 128, 0}));
    CHECK((window(300, 150, kMaxTracks) == Window{86, 128, 64}));
    CHECK((window(300, 299, kMaxTracks) == Window{172, 128, 127}));
    CHECK((window(300, SIZE_MAX, kMaxTracks) == Window{172, 128, 127}));
    CHECK((window(12, 11, kMaxTracks) == Window{0, 12, 11}));
    CHECK((window(0, SIZE_MAX, kMaxTracks) == Window{}));
    CHECK((window(12, 9, 0) == Window{}));
}

void writeSilence(const fs::path& path, bool mono, std::size_t frames);

void testHandoffManifest(const fs::path& root) {
    const auto dir = root / "handoff";
    CHECK(fs::create_directory(dir));
    const auto path = dir / "queue.bin";
    const auto manifest = path.string();
    const auto directory = dir.string();
    HandoffHeader header{kHandoffMagic, kHandoffVersion, 5, 2, 1234, PlayMode::Shuffle, 47, 0, 4321};
    const std::array<HandoffEntry, 5> entries{{
        {1, 1, 0, "missing.mp3", "Missing", "Nobody"},
        {2, 2000, 0, "a.mp3", "First", "Artist A"},
        {0, 3000, 0, "directory.mp3", "Directory", "Nobody"},
        {4, 4000, 0, "b.mp3", u8"曲名", u8"歌手"},
        {5, 5000, 0, "last.mp3", "Missing tail", "Nobody"},
    }};
    CHECK(writeHandoffManifestAtomic(manifest.c_str(), header, entries.data()));
    CHECK(!fs::exists(manifest + ".part"));
    CHECK(fs::file_size(path) == sizeof(header) + sizeof(entries));
    HandoffHeader actual{};
    const auto read = [&] { return readHandoffManifest(manifest.c_str(), actual,
        [](const HandoffHeader&, uint32_t, const HandoffEntry&) { return true; }); };
    CHECK(read() && std::memcmp(&header, &actual, sizeof(header)) == 0);
    auto replacement = header;
    replacement.volume_pct = 100;
    CHECK(writeHandoffManifestAtomic(manifest.c_str(), replacement, entries.data()));
    CHECK(read() && actual.volume_pct == 100);
    CHECK(!writeHandoffManifestAtomic(manifest.c_str(), header, entries.data(),
                                      [](const char*, const char*) { return false; }));
    CHECK(read() && actual.volume_pct == 100 && !fs::exists(manifest + ".part"));
    CHECK(writeHandoffManifestAtomic(manifest.c_str(), header, entries.data(), replaceFileRecoverable));
    CHECK(read() && actual.volume_pct == 47 && !fs::exists(manifest + ".prev"));
    CHECK(writeHandoffManifestAtomic(manifest.c_str(), replacement, entries.data()));
    fs::rename(path, manifest + ".prev");
    CHECK(read() && actual.volume_pct == 100);
    fs::rename(manifest + ".prev", path);
    const auto malformed = [&](const HandoffHeader& bad_header, const auto& bad_entries) {
        {
            std::ofstream file(path, std::ios::binary);
            file.write(reinterpret_cast<const char*>(&bad_header), sizeof(bad_header));
            file.write(reinterpret_cast<const char*>(bad_entries.data()), sizeof(bad_entries));
            CHECK(file.good());
        }
        CHECK(!read());
        CHECK(!writeHandoffManifestAtomic(manifest.c_str(), bad_header, bad_entries.data()));
    };
    auto bad = header;
    bad.magic = 0;
    malformed(bad, entries);
    bad = header;
    bad.version = 1;
    malformed(bad, entries);
    bad = header;
    bad.count = kMaxTracks + 1;
    malformed(bad, entries);
    bad.count = 0;
    malformed(bad, entries);
    bad = header;
    bad.selected_index = bad.count;
    malformed(bad, entries);
    bad = header;
    bad.play_mode = static_cast<PlayMode>(4);
    malformed(bad, entries);
    bad = header;
    bad.volume_pct = 101;
    malformed(bad, entries);
    bad = header;
    bad.reserved = 1;
    malformed(bad, entries);
    auto bad_entries = entries;
    copyUtf8(bad_entries[0].filename, "../a.mp3");
    malformed(header, bad_entries);
    bad_entries = entries;
    bad_entries[0].flags = 1;
    malformed(header, bad_entries);
    bad_entries = entries;
    std::memset(bad_entries[0].artist, 'a', sizeof(bad_entries[0].artist));
    malformed(header, bad_entries);
    CHECK(writeHandoffManifestAtomic(manifest.c_str(), header, entries.data()));
    fs::resize_file(path, fs::file_size(path) - 1);
    CHECK(!read());
    CHECK(writeHandoffManifestAtomic(manifest.c_str(), header, entries.data()));
    { std::ofstream file(path, std::ios::binary | std::ios::app); file.put(0); CHECK(file.good()); }
    CHECK(!read());
    CHECK(writeHandoffManifestAtomic(manifest.c_str(), header, entries.data()));

    for (const char* name : {"old.MP3", "stale.mp3.part", "queue.bin.part", "unrelated.txt"}) {
        std::ofstream file(dir / name);
        CHECK(file.good());
    }
    writeSilence(dir / "a.mp3", false, 2);
    writeSilence(dir / "b.mp3", false, 2);
    CHECK(fs::create_directory(dir / "directory.mp3"));
    BgQueue queue{};
    CHECK(queue.loadHandoff(directory.c_str(), manifest.c_str(), actual) == BgQueue::ScanResult::Ok);
    CHECK(queue.size() == 4 && actual.count == 4 && actual.selected_index == 2 && actual.elapsed_ms == 0);
    CHECK(queue.online(0) && queue.songId(0) == 1);
    CHECK(queue.online(3) && queue.songId(3) == 5);
    CHECK(actual.play_mode == PlayMode::Shuffle && actual.volume_pct == 47 && actual.source_playlist_id == 4321);
    BgTrackInfo track{};
    CHECK(queue.info(2, 9, track) && std::string_view(track.title) == u8"曲名" && std::string_view(track.artist) == u8"歌手");
    CHECK(queue.duration(2) == 4000);
    char track_path[kPathCapacity];
    CHECK(queue.path(2, track_path) && std::string_view(track_path) == std::string(kHandoffDirectory) + "/b.mp3");
    for (uint32_t selected : {3u, 4u}) {
        header.selected_index = selected;
        CHECK(writeHandoffManifestAtomic(manifest.c_str(), header, entries.data()));
        CHECK(queue.loadHandoff(directory.c_str(), manifest.c_str(), actual) == BgQueue::ScanResult::Ok);
        CHECK(actual.selected_index == selected - 1 && actual.elapsed_ms == 1234);
    }
    queue.pruneOrphanHandoffFiles(directory.c_str());
    for (const char* keep : {"a.mp3", "b.mp3", "queue.bin", "directory.mp3", "unrelated.txt"}) CHECK(fs::exists(dir / keep));
    for (const char* removed : {"old.MP3", "stale.mp3.part", "queue.bin.part"}) CHECK(!fs::exists(dir / removed));
    const std::atomic<bool> cancel{true};
    CHECK(queue.loadHandoff(directory.c_str(), manifest.c_str(), actual, &cancel) == BgQueue::ScanResult::Cancelled);
    CHECK(queue.size() == 0);
}

void testOnlineHandoff(const fs::path& root) {
    const auto manifest = (root / "online.bin").string();
    HandoffHeader header{kHandoffMagic, kHandoffVersion, 1, 0, 0, PlayMode::Heartbeat, 100, 0, 532};
    HandoffEntry entry{};
    entry.flags = OnlineOnly;
    CHECK(!validHandoffEntry(entry));
    entry.song_id = 123;
    entry.duration_ms = 2000;
    entry.filename[0] = 'x';
    CHECK(!validHandoffEntry(entry));
    entry.filename[0] = 0;
    CHECK(writeHandoffManifestAtomic(manifest.c_str(), header, &entry));
    BgQueue queue{};
    const auto directory = root.string();
    CHECK(queue.loadHandoff(directory.c_str(), manifest.c_str(), header) == BgQueue::ScanResult::Ok);
    CHECK(queue.sourcePlaylistId() == 532 && queue.online(0) && queue.duration(0) == 2000 && queue.songId(0) == 123);
    BgTrackInfo info{};
    char path[kPathCapacity];
    CHECK(!queue.path(0, path) && queue.info(0, 1, info) && std::string_view(info.title) == "123");
    const std::vector<HeartbeatTrack> incoming{{123, "duplicate", "", 1}, {42, "song", "artist", 3200}, {42, "again", "", 1}};
    CHECK(queue.appendOnlineTracks(incoming) == 1 && queue.size() == 2 && queue.songId(1) == 42);
    uint32_t rng = 0;
    CHECK(queue.advance(0, PlayMode::Heartbeat, BgQueue::Advance::EndOfTrack, rng) == 1);
    CHECK(queue.advance(1, PlayMode::Heartbeat, BgQueue::Advance::Next, rng) == kNoTrack);
    const auto local = root / "cached.mp3";
    std::ofstream(local, std::ios::binary).put('x');
    copyUtf8(entry.title, "Online title");
    copyUtf8(entry.artist, "Online artist");
    const std::array<HandoffEntry, 2> mixed{{
        {456, 1000, LocalMp3, "cached.mp3", "Cached title", "Cached artist"},
        entry,
    }};
    header.count = mixed.size();
    header.selected_index = 1;
    header.elapsed_ms = 500;
    CHECK(writeHandoffManifestAtomic(manifest.c_str(), header, mixed.data(), replaceFileRecoverable));
    HandoffHeader loaded{};
    CHECK(queue.loadHandoff(directory.c_str(), manifest.c_str(), loaded) == BgQueue::ScanResult::Ok);
    CHECK(loaded.selected_index == 1 && loaded.elapsed_ms == 500 && loaded.play_mode == PlayMode::Heartbeat);
    CHECK(queue.sourcePlaylistId() == 532 && queue.size() == 2);
    CHECK(queue.online(0) && queue.songId(0) == 456 && !queue.path(0, path));
    CHECK(queue.online(1) && queue.songId(1) == 123 && !queue.path(1, path));
    CHECK(queue.info(1, 1, info) && std::string_view(info.title) == "Online title" &&
          std::string_view(info.artist) == "Online artist");
    CHECK(fs::remove(local));
    CHECK(fs::remove(manifest));
}

void writeSilence(const fs::path& path, bool mono, std::size_t frames) {
    auto file = std::ofstream(path, std::ios::binary);
    // Valid MPEG-1 Layer III stereo/mono frames, 128 kbps at 44.1 kHz. Zero side
    // information and main data encode silence, without a bit reservoir or external assets.
    std::array<unsigned char, 417> frame{0xFF, 0xFB, 0x90, static_cast<unsigned char>(mono ? 0xC0 : 0)};
    for (std::size_t i = 0; i < frames; ++i) file.write(reinterpret_cast<const char*>(frame.data()), frame.size());
    CHECK(file.good());
}

void testHeartbeatSlidingWindow(const fs::path& root) {
    const auto manifest = (root / "heartbeat.bin").string();
    const HandoffHeader header{kHandoffMagic, kHandoffVersion, kMaxTracks, kMaxTracks - 1,
                               0, PlayMode::Heartbeat, 100, 0, 0};
    std::array<HandoffEntry, kMaxTracks> entries{};
    for (uint32_t i = 0; i < entries.size(); ++i) {
        entries[i].song_id = i + 1;
        entries[i].flags = OnlineOnly;
    }
    CHECK(writeHandoffManifestAtomic(manifest.c_str(), header, entries.data()));
    HandoffHeader loaded{};
    BgQueue queue{};
    CHECK(queue.loadHandoff(root.string().c_str(), manifest.c_str(), loaded) == BgQueue::ScanResult::Ok);
    auto index = loaded.selected_index;
    std::array<bool, kMaxTracks> bad{};
    bad[0] = bad[2] = bad[index] = true;
    const std::vector<HeartbeatTrack> incoming{{1, "old", "", 1}, {129, "new", "", 1},
        {129, "duplicate", "", 1}, {130, "next", "", 1}, {0, "invalid", "", 1}};
    CHECK(queue.appendHeartbeatTracks(incoming, index, bad) == 2);
    CHECK(queue.size() == kMaxTracks && index == kMaxTracks - 3 && queue.songId(index) == 128);
    CHECK(queue.songId(0) == 3 && queue.songId(index + 1) == 129 && queue.songId(index + 2) == 130);
    CHECK(bad[0] && !bad[1] && bad[index] && !bad[index + 1] && !bad[index + 2]);
    uint32_t rng = 0;
    CHECK(queue.advance(index, PlayMode::Heartbeat, BgQueue::Advance::EndOfTrack, rng, &bad) == index + 1);
    const auto current = index;
    const std::vector<HeartbeatTrack> duplicate{{128, "duplicate", "", 1}};
    CHECK(queue.appendHeartbeatTracks(duplicate, index, bad) == 0 && index == current);
    index = 0;
    const std::vector<HeartbeatTrack> extra{{131, "new", "", 1}};
    CHECK(queue.appendHeartbeatTracks(extra, index, bad) == 0 && queue.songId(0) == 3);
    CHECK(fs::remove(manifest));
}

void testLocalInitialSeek(const fs::path& root) {
    using Stream = Mp3Stream;
    CHECK(Stream::initialSeekFrame(1001, 44100, 100000) == 44144);
    CHECK(Stream::initialSeekFrame(1, 48000, 49) == 48);
    CHECK(Stream::initialSeekFrame(1, 48000, 48) == 0);
    CHECK(Stream::initialSeekFrame(UINT32_MAX, 48000, 0) == 0);
    CHECK(Stream::initialSeekFrame(UINT32_MAX, UINT32_MAX, UINT64_MAX) ==
          static_cast<uint64_t>(UINT32_MAX) * UINT32_MAX / 1000);
    const auto path = root / "seek.mp3";
    writeSilence(path, false, 768);
    const auto name = path.string();
    Stream decoder;
    CHECK(decoder.open(name.c_str()));
    uint64_t frame = 0;
    CHECK(decoder.restorePosition(name.c_str(), 17000, frame) && frame == 749700);
    CHECK(decoder.decodedFrames() == frame);
    std::array<int16_t, 64> pcm{};
    CHECK(decoder.decode(pcm.data(), 32) == 32 && decoder.decodedFrames() == frame + 32);
    CHECK(decoder.open(name.c_str()));
    CHECK(decoder.restorePosition(name.c_str(), UINT32_MAX, frame) && frame == 0);
    CHECK(decoder.decode(pcm.data(), 32) == 32 && decoder.decodedFrames() == 32);
    decoder.close();
    CHECK(fs::remove(path));
}

void testStreaming(const fs::path& root) {
    constexpr std::size_t mp3_frames = 768;
    const auto song = root / "silence.mp3";
    const auto bad = root / "bad.mp3";
    {
        std::ofstream corrupt(bad, std::ios::binary);
        std::array<char, 4096> zeros{};
        for (int i = 0; i < 100; ++i) corrupt.write(zeros.data(), zeros.size());
        CHECK(corrupt.good());
    }
    std::atomic<bool> cancel{false};
    Mp3Stream stream(&cancel);
    for (const bool mono : {false, true}) {
        writeSilence(song, mono, mp3_frames);
        CHECK(fs::file_size(song) > 256 * 1024);
        CHECK(!stream.open(bad.string().c_str()));
        CHECK(stream.open(song.string().c_str()) && stream.sampleRate() == 44100);
        CHECK(stream.channels() == (mono ? 1u : 2u));
        Mp3Resampler resampler;
        CHECK(resampler.reset(stream.sampleRate(), 48000, stream.channels()));
        StereoRing<4096> ring;
        auto emit = [&](StereoFrame sample) { CHECK(ring.push(sample)); };
        std::size_t frame_count = 0;
        std::size_t output = 0;
        std::size_t blocks = 0;
        std::array<int16_t, 2 * 317> pcm{};
        const auto drain = [&] {
            StereoFrame sample{};
            while (ring.peek(0, sample)) {
                CHECK(same(sample, {0, 0}) && ring.discard(1));
                ++output;
            }
        };
        while (const auto got = stream.decode(pcm.data(), pcm.size() / 2)) {
            CHECK(got <= pcm.size() / 2);
            frame_count += got;
            ++blocks;
            resampler.push(pcm.data(), got, emit);
            drain();
        }
        resampler.finish(emit);
        drain();
        CHECK(!stream.failed() && blocks > 100 && frame_count == mp3_frames * 1152);
        CHECK(output == (frame_count * 160 + 146) / 147);
        CHECK(stream.durationMs() == frame_count * 1000 / 44100);
        stream.close();
        CHECK(fs::remove(song));
    }
    writeSilence(song, false, mp3_frames);
    cancel.store(true);
    CHECK(!stream.open(song.string().c_str()));
    cancel.store(false);
    // Repeated open/close also checks that the fixed decoder arena is returned after failure.
    for (int i = 0; i < 30; ++i) {
        CHECK(!stream.open(bad.string().c_str()));
        CHECK(stream.open(song.string().c_str()));
        stream.close();
    }
    CHECK(fs::remove(song) && fs::remove(bad));
}

void testJsonLite() {
    ParsedSongUrl song;
    CHECK(parseSongUrlResponse(R"({"data":[{"url":"https:\/\/cdn.test/x\u003fkey=1","code":200,"fee":8,"br":320000,"type":"mp3","size":456,"time":2345,"freeTrialInfo":null,"nested":[{"ignore":"\"\\"}]}]})", song));
    CHECK(song.url == "https://cdn.test/x?key=1" && song.code == 200 && song.fee == 8 && song.br == 320000 &&
          song.type == "mp3" && song.size == 456 && song.time == 2345 && !song.trial);
    CHECK(!parseSongUrlResponse(R"({"data":[{"url":"http://cdn.test/x","code":200,"type":"mp3","freeTrialInfo":{}}]})", song) && song.trial);
    CHECK(!parseSongUrlResponse(R"({"data":[{"url":"http://cdn.test/x","code":200,"type":"mp3","freeTrialInfo":false}]})", song) && song.trial);
    for (const auto* invalid : {
        R"({"data":[{"url":"http://cdn.test/x","code":404,"type":"mp3"}]})",
        R"({"data":[{"url":"http://cdn.test/x","type":"mp3"}]})",
        R"({"data":[{"code":200,"type":"mp3"}]})",
        R"({"data":[{"url":"http://cdn.test/x","code":200}]})",
        R"({"data":[{"url":"http://cdn.test/x","code":200,"type":"flac"}]})",
        R"({"data":[{"url":"http://cdn.test/x\u000d","code":200,"type":"mp3"}]})",
        R"({"data":[{"url":"http://cdn.test/x","code":200,"type":"mp3"}]} garbage)"
    }) CHECK(!parseSongUrlResponse(invalid, song));
    std::vector<HeartbeatTrack> tracks;
    CHECK(parseHeartbeatSongs(R"({"code":200,"data":[{"songInfo":{"id":9,"name":"a\"b\\c\uD83D\uDE00","dt":5,"ar":[{"name":"one"},{"name":"two"}]}}]})",
                              HeartbeatResponseKind::Intelligence, tracks, 3));
    CHECK(tracks.size() == 1 && tracks[0].song_id == 9 && tracks[0].title == "a\"b\\c\xF0\x9F\x98\x80" &&
          tracks[0].artist == "one / two" && tracks[0].duration_ms == 5);
    CHECK(parseHeartbeatSongs(R"({"data":{"spList":[{}, {"simpleSongData":{"songId":"5","songName":"tv","artistName":"singer","duration":"321"}}]}})",
                              HeartbeatResponseKind::Tv, tracks, 30));
    CHECK(tracks.size() == 1 && tracks[0].song_id == 5 && tracks[0].title == "tv" && tracks[0].artist == "singer" &&
          tracks[0].duration_ms == 321);
    CHECK(parseHeartbeatSongs(R"({"songs":[{"id":7,"name":"similar","artists":[{"name":"a"}]},{"id":7},{"id":8}]})",
                              HeartbeatResponseKind::Similar, tracks, 1));
    CHECK(tracks.size() == 1 && tracks[0].song_id == 7 && tracks[0].artist == "a");
    CHECK(!parseHeartbeatSongs(R"({"songs":[{"id":7,"name":"\uD800"}]})", HeartbeatResponseKind::Similar, tracks, 3));
    const auto deep = std::string(40, '[') + "0" + std::string(40, ']');
    CHECK(json_lite::document(deep).empty());
}

struct TestCrypto {
    EVP_CIPHER_CTX* aes = EVP_CIPHER_CTX_new();
    ~TestCrypto() { EVP_CIPHER_CTX_free(aes); }
    bool md5(std::string_view input, unsigned char* digest) {
        unsigned length = 0;
        return EVP_Digest(input.data(), input.size(), digest, &length, EVP_md5(), nullptr) == 1 && length == 16;
    }
    bool setKey(bool encrypt, const unsigned char* key) {
        return aes && EVP_CipherInit_ex(aes, EVP_aes_128_ecb(), nullptr, key, nullptr, encrypt) == 1 &&
               EVP_CIPHER_CTX_set_padding(aes, 0) == 1;
    }
    bool block(const unsigned char* input, unsigned char* out) {
        int count = 0;
        return EVP_CipherUpdate(aes, out, &count, input, 16) == 1 && count == 16;
    }
};

void testEapiLite() {
    const std::string_view path = "/api/song/demo";
    const auto payload = eapi_lite::payload(R"({"ids":"[123]"})", "dev\"ice", "test\\session", "1000_1");
    const auto header = json_lite::field(json_lite::document(payload), "header");
    CHECK(json_lite::field(header, "os") == R"("android")" && json_lite::field(header, "appver") == R"("1.1.80")");
    CHECK(json_lite::field(header, "versioncode") == R"("1001080")" && json_lite::field(payload, "e_r") == R"("true")");
    CHECK(json_lite::text(json_lite::field(header, "deviceId"), 30) == "dev\"ice" &&
          json_lite::text(json_lite::field(header, "MUSIC_U"), 30) == "test\\session");
    CHECK(eapi_lite::payload("[]", "", "", "").empty());
    CHECK(eapi_lite::payload(R"({"header":{}})", "", "", "").empty());
    TestCrypto crypto;
    const auto hex = eapi_lite::encrypt(path, "{}", crypto);
    CHECK(!hex.empty() && hex.size() % 32 == 0);
    const auto* key = reinterpret_cast<const unsigned char*>(eapi_lite::kKey);
    CHECK(crypto.setKey(false, key));
    std::string plain;
    for (std::size_t i = 0; i < hex.size(); i += 32) {
        std::array<unsigned char, 16> input{}, output{};
        for (std::size_t j = 0; j < input.size(); ++j) {
            unsigned value = 0;
            const auto* start = hex.data() + i + j * 2;
            CHECK(std::from_chars(start, start + 2, value, 16).ec == std::errc{});
            input[j] = static_cast<unsigned char>(value);
        }
        CHECK(crypto.block(input.data(), output.data()));
        plain.append(reinterpret_cast<const char*>(output.data()), output.size());
    }
    const auto pad = static_cast<unsigned char>(plain.back());
    CHECK(pad > 0 && pad <= 16 && plain.substr(plain.size() - pad) == std::string(pad, static_cast<char>(pad)));
    plain.resize(plain.size() - pad);
    CHECK(plain == "/api/song/demo-36cd479b6b5-{}-36cd479b6b5-c9157d5f68802dc45fbea484bbfe188b");
    const std::string response = R"({"data":[],"code":200})";
    const auto padding = 16 - response.size() % 16;
    std::string ciphertext = response + std::string(padding, static_cast<char>(padding));
    CHECK(crypto.setKey(true, key));
    for (std::size_t i = 0; i < ciphertext.size(); i += 16) {
        std::array<unsigned char, 16> block{};
        auto* bytes = reinterpret_cast<unsigned char*>(ciphertext.data() + i);
        CHECK(crypto.block(bytes, block.data()));
        std::copy(block.begin(), block.end(), bytes);
    }
    CHECK(eapi_lite::decrypt(ciphertext, crypto) && ciphertext == response);
    CHECK(!eapi_lite::decrypt(ciphertext, crypto));
}

void testByteRing() {
    using namespace std::chrono_literals;
    StreamingByteRing<16> ring;
    std::atomic<bool> cancel{false};
    std::array<char, 40> buffer{};
    auto reader = std::async(std::launch::async, [&] { return ring.readExact(buffer.data(), buffer.size(), cancel); });
    for (int i = 0; i < 9; ++i) {
        CHECK(ring.write("abcd", 4, cancel));
        CHECK(reader.wait_for(2ms) == std::future_status::timeout);
    }
    ring.finish(false);
    CHECK(reader.get() == 36 && std::string_view(buffer.data(), 36) == "abcdabcdabcdabcdabcdabcdabcdabcdabcd");
    CHECK(!ring.failed());
    ring.reset();
    CHECK(ring.write("ab", 2, cancel));
    auto blocked = std::async(std::launch::async, [&] { return ring.readExact(buffer.data(), buffer.size(), cancel); });
    CHECK(blocked.wait_for(10ms) == std::future_status::timeout);
    cancel.store(true);
    ring.wake();
    CHECK(blocked.wait_for(250ms) == std::future_status::ready && blocked.get() <= 2);
    ring.reset();
    cancel.store(false);
    auto writer = std::async(std::launch::async, [&] { return ring.write(buffer.data(), buffer.size(), cancel); });
    CHECK(ring.waitPrebuffer(16, cancel) && writer.wait_for(10ms) == std::future_status::timeout);
    cancel.store(true);
    ring.wake();
    CHECK(writer.wait_for(250ms) == std::future_status::ready && !writer.get());
    ring.reset();
    cancel.store(false);
    CHECK(ring.write("bad", 3, cancel));
    ring.finish(true);
    CHECK(!ring.waitPrebuffer(10, cancel) && ring.readExact(buffer.data(), 10, cancel) == 3 && ring.failed());
}

void testNonSeekableMp3() {
    using namespace std::chrono_literals;
    constexpr std::size_t frames = 80;
    const std::array<unsigned char, 417> frame{0xFF, 0xFB, 0x90, 0};
    const std::array<unsigned char, 19> id3{'I','D','3',4,0,0,0,0,0,9};
    StreamingByteRing<192 * 1024> ring;
    std::atomic<bool> cancel{false};
    for (bool tagged : {false, true}) {
        ring.reset();
        std::thread producer([&] {
            if (tagged) CHECK(ring.write(id3.data(), id3.size(), cancel));
            for (std::size_t i = 0; i < frames; ++i) {
                CHECK(ring.write(frame.data(), 71, cancel));
                CHECK(ring.write(frame.data() + 71, frame.size() - 71, cancel));
                if (i % 8 == 0) std::this_thread::sleep_for(1ms);
            }
            ring.finish(false);
        });
        CHECK(ring.waitPrebuffer(1024, cancel));
        Mp3Stream decoder(&cancel);
        CHECK(decoder.openStream(ring) && decoder.sampleRate() == 44100 && decoder.channels() == 2);
        Mp3Resampler resampler;
        CHECK(resampler.reset(decoder.sampleRate(), 48000, decoder.channels()));
        std::size_t count = 0, output = 0;
        const auto emit = [&](StereoFrame pcm) { CHECK(same(pcm, {0, 0})); ++output; };
        std::array<int16_t, 2 * 317> pcm{};
        while (auto read = decoder.decode(pcm.data(), pcm.size() / 2)) {
            count += read;
            resampler.push(pcm.data(), read, emit);
        }
        resampler.finish(emit);
        producer.join();
        CHECK(!decoder.failed() && count == frames * 1152 && decoder.decodedFrames() == count);
        CHECK(output == (count * 160 + 146) / 147 && decoder.durationMs() == count * 1000 / 44100);
    }
}

} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 2);
    const fs::path root = argv[1];
    CHECK(fs::exists(root) && fs::is_empty(root));
    testProtocol();
    std::puts("CMIF protocol and UTF-8: PASS");
    testResampler();
    std::puts("Resampler and ring: PASS");
    testQueue(root);
    std::puts("Local queue: PASS");
    testMp3Verification();
    std::puts("MP3 signature validation: PASS");
    testHandoffWindow();
    std::puts("Handoff basenames and queue windows: PASS");
    testHandoffManifest(root);
    std::puts("Handoff manifests, queue loading and orphan pruning: PASS");
    testStreaming(root);
    std::puts("Streaming MP3 decode and resampling: PASS");
    testOnlineHandoff(root);
    std::puts("Online handoff and heartbeat queue: PASS");
    testHeartbeatSlidingWindow(root);
    std::puts("Full heartbeat queue sliding window: PASS");
    testLocalInitialSeek(root);
    std::puts("Local handoff resume and frame boundaries: PASS");
    testJsonLite();
    std::puts("Bounded song URL and heartbeat JSON: PASS");
    testEapiLite();
    std::puts("eAPI payload and AES/MD5: PASS");
    testByteRing();
    std::puts("Concurrent byte ring: PASS");
    testNonSeekableMp3();
    std::puts("Non-seekable raw and ID3v2 MP3: PASS");
}
