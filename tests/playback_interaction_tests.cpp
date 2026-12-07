#include "../source/playback_interaction.hpp"
#include "../source/atomic_file.hpp"
#include "../source/app_layout.hpp"
#include "../source/app_logic.hpp"
#include "../source/artist_albums.hpp"
#include "../source/audio_cache.hpp"
#include "../source/tv_features.hpp"

#include <array>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string_view>
#include <string>
#include <vector>

using namespace ntv::playback;

namespace {

bool tap(WakeTaps &taps, double at, int x, int y, uint32_t id) {
    assert(!taps.update({1, x, y, id}, at));
    return taps.update({}, at + 0.04);
}

void wakesOnlyOnNearbyDoubleTap() {
    WakeTaps taps;
    assert(!tap(taps, 1.0, 100, 100, 1));
    assert(tap(taps, 1.449, 196, 100, 2));
    assert(!tap(taps, 2.0, 100, 100, 3));
    assert(!tap(taps, 2.451, 100, 100, 4));
    assert(!tap(taps, 2.60, 197, 100, 5));
    assert(tap(taps, 2.90, 190, 170, 6));
}

void rejectsHeldMovedAndMultipleTouches() {
    WakeTaps taps;
    assert(!tap(taps, 1.0, 200, 200, 1));
    assert(!taps.update({1, 200, 200, 2}, 1.1));
    assert(!taps.update({1, 230, 200, 2}, 1.15));
    assert(!taps.update({}, 1.16));
    assert(!tap(taps, 1.25, 200, 200, 3));
    assert(!taps.update({2, 200, 200, 4}, 1.35));
    assert(!taps.update({1, 200, 200, 4}, 1.4));
    assert(!taps.update({}, 1.42));
    assert(!tap(taps, 1.5, 200, 200, 5));
    assert(!taps.update({1, 200, 200, 6}, 1.6));
    assert(!taps.update({}, 1.9));
    assert(!tap(taps, 2, 200, 200, 7));
    taps.reset(true);
    assert(!taps.update({1, 200, 200, 8}, 2.1));
    assert(!taps.update({}, 2.2));
    assert(!tap(taps, 2.3, 200, 200, 9));
}

void waitsForTimeAndRelease() {
    InputBarrier barrier;
    assert(!barrier.consume(1, true, false));
    barrier.start(1, 0.22);
    assert(barrier.consume(1.21, false, false));
    assert(barrier.active());
    assert(barrier.consume(1.3, true, false));
    assert(barrier.consume(2, false, true));
    assert(barrier.active());
    assert(barrier.consume(3, false, false));
    assert(!barrier.active());
    assert(!barrier.consume(3.01, true, false));
}

void autoSleepRequiresContinuousEligibleIdle() {
    IdleScreenTimer timer;
    assert(!timer.update(0, 1, true, false));
    assert(!timer.update(59.99, 1, true, false));
    assert(!timer.update(60, 1, true, true));
    assert(!timer.update(119.99, 1, true, false));
    assert(!timer.update(120, 1, false, false));
    assert(!timer.update(600, 1, true, false));
    assert(timer.update(660, 1, true, false));
    for (int option = 0; option < static_cast<int>(screen_off_minutes.size()); ++option) {
        IdleScreenTimer preset;
        assert(!preset.update(0, option, true, false));
        if (option == 0) {
            assert(!preset.update(9999, option, true, false));
        } else {
            const int timeout = screen_off_minutes[option] * 60;
            assert(!preset.update(timeout - 0.01, option, true, false));
            assert(preset.update(timeout, option, true, false));
        }
    }
}

void distinguishesDiscDragsAndSkips() {
    static_assert(!lockDiscDrag(9, 0));
    static_assert(lockDiscDrag(10, 10));
    static_assert(lockDiscDrag(-24, 19));
    static_assert(lockDiscDrag(-24, -24));
    static_assert(!lockDiscDrag(24, 25) && !rejectDiscDrag(24, 25));
    static_assert(!lockDiscDrag(32, 33) && !rejectDiscDrag(32, 33));
    static_assert(lockDiscDrag(35, 33));
    static_assert(!rejectDiscDrag(0, 31));
    static_assert(rejectDiscDrag(0, -32));
    static_assert(!rejectDiscDrag(-22, 33));
    static_assert(rejectDiscDrag(-22, 34));

    static_assert(discDragDirection(-60, 0.50, 2, false) == 1);
    static_assert(discDragDirection(60, 0.50, 2, false) == -1);
    static_assert(discDragDirection(-59, 0.241, 2, false) == 0);
    static_assert(discDragDirection(59, 0.241, 2, false) == 0);
    static_assert(discDragDirection(-36, 0.24, 2, false) == 1);
    static_assert(discDragDirection(36, 0.24, 2, false) == -1);
    static_assert(discDragDirection(36, 0.241, 2, false) == 0);
    static_assert(discDragDirection(-35, 0.10, 2, false) == 0);

    static_assert(discDragReachedThreshold(-60, 0.50));
    static_assert(discDragReachedThreshold(36, 0.24));
    static_assert(!discDragReachedThreshold(35, 0.24));
    static_assert(discDragDirection(-60, 0.50, 1, false) == 0);
    static_assert(discDragDirection(36, 0.24, 1, false) == 0);
    static_assert(discDragDirection(-60, 0.50, 1, true) == 1);
    static_assert(discDragDirection(-36, 0.24, 1, true) == 1);
    static_assert(discDragDirection(-36, 0.241, 1, true) == 0);
    static_assert(discDragDirection(60, 0.50, 1, true) == 0);
    static_assert(discDragDirection(60, 0.50, 2, true) == -1);
    static_assert(discDragDirection(-60, 0.50, 0, true) == 0);
    static_assert(ease(-1) == 0 && ease(0.5) == 0.5 && ease(2) == 1);
}

void accumulatesUncommittedSkips() {
    static_assert(adjacentIndex(0, -1, -1, 1) == -1);
    static_assert(adjacentIndex(1, 0, -1, 1) == 0);
    constexpr int first = adjacentIndex(5, 2, -1, 1);
    constexpr int second = adjacentIndex(5, 2, first, 1);
    constexpr int third = adjacentIndex(5, 2, second, 1);
    static_assert(first == 3 && second == 4 && third == 0);
    static_assert(adjacentIndex(5, 2, third, -1) == 4);
    static_assert(adjacentIndex(5, 0, 99, -1) == 4);
    static_assert(canCommitSeek(11, 11, false));
    static_assert(!canCommitSeek(11, 12, false));
    static_assert(!canCommitSeek(11, 11, true));
}

uint32_t tone(double hz, bool invert) {
    PcmMeter meter;
    std::array<int16_t, 4096> frames{};
    for (std::size_t i = 0; i < frames.size() / 2; ++i) {
        const auto sample = static_cast<int16_t>(5000 * std::sin(i * hz * 6.283185307 / 48000));
        frames[2 * i] = sample;
        frames[2 * i + 1] = invert ? -sample : sample;
    }
    return meter.measure(frames.data(), frames.size() / 2, 48000);
}

unsigned band(uint32_t packed, int channel) { return (packed >> (8 * channel)) & 255; }

void metersStereoWithoutCancellation() {
    PcmMeter meter;
    std::array<int16_t, 64> silence{};
    assert(meter.measure(nullptr, 0, 48000) == 0);
    assert(meter.measure(silence.data(), silence.size() / 2, 48000) == 0);
    const auto bass = tone(80, false);
    const auto mid = tone(900, false);
    const auto treble = tone(4400, false);
    assert(bass == tone(80, true));
    assert(band(bass, 0) > band(bass, 1) && band(bass, 1) > band(bass, 2));
    assert(band(mid, 1) > band(mid, 0) && band(mid, 1) > band(mid, 2));
    assert(band(treble, 2) > band(treble, 1));
    assert(band(treble, 3) > 0);
    std::array<int16_t, 2048> maximum{};
    maximum.fill(INT16_MIN);
    assert(band(meter.measure(maximum.data(), maximum.size() / 2, 44100), 3) == 255);
}

namespace fs = std::filesystem;

std::string readText(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    assert(file.is_open());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void atomicallyReplacesLocalRecords(const fs::path &root) {
    for (const char *name : {"settings.tsv", "recent.tsv", "resume.tsv", "search_history.txt"}) {
        const auto path = (root / name).string();
        const auto previous = path + ".prev";
        const auto temporary = path + ".tmp";
        assert(ntv::file::writeAtomic(path, "old\t1\n"));
        assert(fs::create_directory(temporary));
        assert(!ntv::file::writeAtomic(path, "new\t2\n") && readText(path) == "old\t1\n");
        assert(fs::remove(temporary));
        assert(!ntv::file::replaceWithBackup(temporary, path) && readText(path) == "old\t1\n");
        assert(!fs::exists(previous));
        fs::rename(path, previous);
        assert(ntv::file::recoverPrevious(path, previous) && readText(path) == "old\t1\n");
        assert(ntv::file::writeAtomic(path, "new\t2\n") && readText(path) == "new\t2\n");
        assert(!fs::exists(previous) && !fs::exists(temporary));
        assert(ntv::file::writeAtomic(path, {}) && readText(path).empty());
        assert(fs::remove(path));
    }
}

void evictsBadCacheAndReplacesQuality(const fs::path &root) {
    const auto directory = root / "cache";
    ntv::AudioCache cache(directory.string());
    cache.init();
    const auto generation = cache.generation();
    const auto path = directory / "42.bin";
    const auto previous = directory / "42.bin.prev";
    const auto part = directory / "42.bin.part";
    std::atomic<bool> cancel{false};
    const std::vector<unsigned char> old(ntv::AudioCache::minimum_bytes, 0x44);
    const std::vector<unsigned char> fresh(old.size() + 1, 0x88);
    std::vector<unsigned char> output;
    assert(cache.commit(42, old, generation, cancel));
    assert(cache.commit(42, fresh, generation, cancel));
    assert(cache.read(42, output, cancel) && output == old);
    assert(fs::create_directory(previous));
    assert(!cache.commit(42, fresh, generation, cancel, true));
    assert(!fs::exists(part) && cache.read(42, output, cancel) && output == old);
    assert(fs::remove(previous));
    cancel = true;
    assert(!cache.commit(42, fresh, generation, cancel, true));
    cancel = false;
    assert(cache.commit(42, fresh, generation, cancel, true));
    assert(!fs::exists(previous) && !fs::exists(part));
    assert(cache.stats().songs == 1 && cache.stats().bytes == fresh.size());
    assert(cache.read(42, output, cancel) && output == fresh);
    fs::rename(path, previous);
    cache.init();
    assert(!fs::exists(previous) && cache.read(42, output, cancel) && output == fresh);
    cache.remove(42, generation + 1);
    assert(cache.contains(42));
    cache.remove(42, generation);
    assert(!fs::exists(path) && !cache.read(42, output, cancel));
    assert(cache.stats().songs == 0 && cache.stats().bytes == 0);
    cache.clear();
    assert(!cache.commit(42, fresh, generation, cancel, true));
    assert(fs::remove(directory));
}

void listsAndDeletesOnlyCompleteCacheEntries(const fs::path &root) {
    const auto directory = root / "cache-list";
    ntv::AudioCache cache(directory.string());
    cache.init();
    const auto generation = cache.generation();
    const std::atomic<bool> cancel{false};
    const std::vector<unsigned char> normal(ntv::AudioCache::minimum_bytes, 0x44);
    const std::vector<unsigned char> larger(normal.size() + 80, 0x55);
    assert(cache.listEntries().empty());
    assert(cache.commit(1, normal, generation, cancel));
    assert(cache.commit(2, larger, generation, cancel));
    assert(ntv::file::writeAtomic((directory / "3.bin").string(), "truncated"));
    assert(ntv::file::writeAtomic((directory / "4.bin.part").string(), std::string(normal.size(), 'p')));
    assert(ntv::file::writeAtomic((directory / "5.bin.prev").string(), std::string(normal.size(), 'b')));
    auto entries = cache.listEntries();
    assert(entries.size() == 2);
    assert(entries[0].id == 2 && entries[0].bytes == larger.size());
    assert(entries[1].id == 1 && entries[1].bytes == normal.size());
    std::vector<unsigned char> output;
    assert(cache.read(1, output, cancel));
    assert(cache.listEntries().front().id == 1);
    assert(cache.eraseEntry(2));
    assert(!cache.commit(2, larger, generation, cancel));
    assert(cache.contains(1) && !cache.contains(2));
    entries = cache.listEntries();
    assert(entries.size() == 1 && entries.front().id == 1 && cache.stats().songs == 1);
    assert(fs::exists(directory / "4.bin.part") && fs::exists(directory / "5.bin.prev"));
    for (const auto &entry : fs::directory_iterator(directory)) assert(fs::remove(entry.path()));
    assert(fs::remove(directory));
}

void qualityAndPlayerStylesCoverEveryPersistedIndex() {
    using namespace ntv::tv;
    using ntv::PlayerStyle;
    constexpr std::array<std::string_view, 8> levels{
        "standard", "higher", "exhigh", "lossless", "hires", "jyeffect", "sky", "jymaster"
    };
    constexpr std::array<std::string_view, 8> labels{
        "标准", "较高", "极高", "无损", "高解析度无损", "高清臻音", "沉浸环绕声", "超清母带"
    };
    static_assert(static_cast<int>(AudioQuality::Jymaster) + 1 == audio_quality_count);
    static_assert(audio_quality_count == ntv::layout::quality_rows && audio_quality_count == levels.size());
    for (std::size_t i = 0; i < levels.size(); ++i) {
        assert(audio_qualities[i].level == levels[i]);
        assert(audio_qualities[i].label == labels[i]);
    }
    auto style = PlayerStyle::Vinyl;
    for (auto expected : {PlayerStyle::Immersive, PlayerStyle::Lyrics, PlayerStyle::FallCover, PlayerStyle::Vinyl}) {
        style = static_cast<PlayerStyle>(nextPlayerStyle(static_cast<int>(style)));
        assert(style == expected);
    }
}

void waveBHelpersHandleBoundsAndInvalidInput() {
    using namespace ntv::tv;
    assert(nextPageOffset(1000, 50) == 1050 && nextPageOffset(1050, 0) == 1050);
    assert(nextPageOffset(-3, 7) == 7 && nextPageOffset(INT32_MAX - 1, SIZE_MAX) == INT32_MAX);
    assert(chorusPixels(30000, 60000, 120000.0, 1000) == std::make_pair(250, 250));
    assert(chorusPixels(1, 2, 200000.0, 1000) == std::make_pair(0, 1));
    for (const auto duration : {0.0, 5.0, std::numeric_limits<double>::quiet_NaN()})
        assert(chorusPixels(1, 20, duration, 1000) == std::make_pair(0, 0));
    assert(chorusPixels(-1, 3, 10, 1000).second == 0);
    assert(chorusPixels(3, 3, 10, 1000).second == 0);
    assert(vipSong(1) && !vipSong(0) && !vipSong(4) && !vipSong(8));
    assert(scrobbleSeconds(29.99, false) == 0 && scrobbleSeconds(30, false) == 30);
    assert(scrobbleSeconds(5.9, true) == 5 && scrobbleSeconds(0.2, true) == 1);
    assert(scrobbleSeconds(0, true) == 0 && scrobbleSeconds(std::numeric_limits<double>::infinity(), true) == 0);
}

void sleepTimerTriggersOnce() {
    using ntv::tv::SleepTimer;
    using Mode = SleepTimer::Mode;
    SleepTimer timer;
    assert(timer.mode() == Mode::Off && timer.remainingSeconds(100.0) == 0);
    assert(!timer.tick(100.0) && !timer.onTrackFinished());
    timer.set(Mode::TrackEnd, 100.0);
    assert(!timer.tick(10000.0) && timer.remainingSeconds(10000.0) == 0);
    assert(timer.onTrackFinished() && !timer.onTrackFinished() && timer.mode() == Mode::Off);

    constexpr std::array<Mode, 3> modes{Mode::Minutes15, Mode::Minutes30, Mode::Minutes60};
    constexpr std::array<int, 3> durations{900, 1800, 3600};
    for (std::size_t i = 0; i < modes.size(); ++i) {
        timer.set(modes[i], 120.0);
        const double deadline = 120.0 + durations[i];
        assert(timer.remainingSeconds(120.0) == durations[i]);
        assert(!timer.onTrackFinished());
        assert(timer.remainingSeconds(deadline - 0.01) == 1 && !timer.tick(deadline - 0.01));
        assert(timer.remainingSeconds(deadline) == 0 && timer.tick(deadline));
        assert(timer.mode() == Mode::Off && !timer.tick(deadline + 1.0));
    }
    timer.set(Mode::Minutes15, 0.0);
    timer.set(Mode::Minutes30, 899.0);
    assert(!timer.tick(900.0) && timer.remainingSeconds(900.0) == 1799);
    timer.set(Mode::Off, 901.0);
    assert(!timer.tick(10000.0));
    assert(SleepTimer::formatRemaining(-1) == "00:00");
    assert(SleepTimer::formatRemaining(65) == "01:05");
    assert(SleepTimer::formatRemaining(3599) == "59:59");
    assert(SleepTimer::formatRemaining(3600) == "1:00:00");
}

void searchesParseMixedShapesAndFilterInvalidKeywords() {
    using ntv::tv::parseSearchKeywords;
    using nlohmann::json;
    const auto chart = json::parse(R"({"data":{"list":[null,7,{"searchWord":false},{"searchWord":" 春天 "},
        {"keyword":null,"searchWord":"夏天"},"春天",{},"  ","秋天","冬天"]}})");
    const std::vector<std::string> expected{"春天", "夏天", "秋天", "冬天"};
    assert(parseSearchKeywords(chart, 10) == expected);
    const std::vector<std::string> trimmed{"夏天", "秋天"};
    assert(parseSearchKeywords(chart, 2, "春天") == trimmed);
    assert(parseSearchKeywords(chart, 0).empty());
    const auto suggest = json::parse(R"({"data":"bad","result":{"allMatch":[{"keyword":"周杰伦"},
        {"keyword":"周杰伦 晴天"},{"first":"七里香"},{"name":[]},"七里香"]}})");
    const std::vector<std::string> related{"周杰伦 晴天", "七里香"};
    assert(parseSearchKeywords(suggest, 6, "周杰伦") == related);
    assert(parseSearchKeywords(json::parse(R"({"data":null,"result":{"list":{}}})"), 10).empty());
    assert(parseSearchKeywords(json::parse(R"([" a ","b","c","d","e","f","g","h","i","j","k"])"), 10).size() == 10);
}

void searchHotChartParsesOfficialItemListInRankOrder() {
    using ntv::tv::parseSearchKeywords;
    using ntv::tv::search_hot_limit;
    const auto chart = nlohmann::json::parse(R"({"code":200,"data":{"itemList":[
        {"searchWord":" 晴天 ","toUserWord":"热搜标题"},{"searchWord":"七里香"},
        null,{"searchWord":42},{"toUserWord":"只有标题"},{"searchWord":"晴天"},
        {"searchWord":"稻香"},{"searchWord":"夜曲"},{"searchWord":"搁浅"},
        {"searchWord":"倒带"},{"searchWord":"遇见"},{"searchWord":"后来"},
        {"searchWord":"年少有为"},{"searchWord":"十年"},{"searchWord":"超出上限"}]}})");
    const std::vector<std::string> expected{
        "晴天", "七里香", "稻香", "夜曲", "搁浅", "倒带", "遇见", "后来", "年少有为", "十年"
    };
    assert(parseSearchKeywords(chart, search_hot_limit) == expected);
}

void searchHotFallbacksFillSparseListsWithoutDuplicates() {
    using ntv::tv::appendSearchKeywords;
    using ntv::tv::search_hot_limit;
    using ntv::tv::search_hot_minimum;
    using nlohmann::json;
    std::vector<std::string> words;
    appendSearchKeywords(json::parse(R"({"data":{"itemList":null}})"), words, search_hot_limit);
    assert(words.empty());
    appendSearchKeywords(json::parse(R"({"data":{"itemList":[{"searchWord":"A"}]}})"), words, search_hot_limit);
    appendSearchKeywords(json::parse(R"({"data":[{"searchWord":"A"},{"searchWord":"B"},null,
        {"searchWord":"C"},{"searchWord":{}},{"searchWord":"  "}]})"), words, search_hot_limit);
    assert((words == std::vector<std::string>{"A", "B", "C"}));
    appendSearchKeywords(json::parse(R"({"result":{"hots":[{"first":" C "},{"first":"D"},
        {"first":null},{"first":"E"}]}})"), words, search_hot_limit);
    assert(words.size() < search_hot_minimum);
    appendSearchKeywords(json::parse(R"({"result":{"hots":[{"first":"A"},{"first":"F"},{"first":"G"},{"first":"H"},
        {"first":"I"},{"first":"J"},{"first":"K"}]}})"), words, search_hot_limit);
    assert((words == std::vector<std::string>{"A", "B", "C", "D", "E", "F", "G", "H", "I", "J"}));
}

void fmQueuePreservesOrderAndIgnoresInvalidOrRepeatedIds() {
    using ntv::tv::appendUniqueById;
    using ntv::tv::fmNeedsMore;
    struct Entry { uint64_t id; std::string title; };
    std::vector<Entry> queue{{1, "original"}, {2, "second"}};
    std::vector<Entry> batch{{0, "invalid"}, {1, "duplicate"}, {3, "third"}, {3, "repeated"}, {4, "fourth"}};
    assert(!fmNeedsMore(0, 0) && !fmNeedsMore(2, -1) && !fmNeedsMore(2, 2));
    assert(fmNeedsMore(queue.size(), 0));
    assert(appendUniqueById(queue, batch, 3) == 1);
    assert(queue.size() == 3 && queue.front().title == "original" && queue.back().title == "third");
    assert(fmNeedsMore(queue.size(), 0));
    assert(appendUniqueById(queue, batch) == 1 && queue.back().id == 4);
    assert(!fmNeedsMore(queue.size(), 0) && fmNeedsMore(queue.size(), 1) && fmNeedsMore(queue.size(), 3));
    assert(appendUniqueById(queue, batch) == 0);
}

void artistAlbumsParseTvCursorAndFallbackFormats() {
    using ntv::ArtistAlbumPage;
    using ntv::tv::artistAlbumRequest;
    using ntv::tv::parseArtistAlbumPage;
    using nlohmann::json;
    std::vector<ntv::Playlist> albums;

    ArtistAlbumPage page;
    const auto first = artistAlbumRequest("42", 36, page);
    assert(first == json::parse(R"({"artistId":"42","page":{"cursor":"","size":36,"more":true,"total":0}})"));
    assert(parseArtistAlbumPage(json::parse(R"({"code":200,"data":{
        "albumlist":[{"id":12,"name":"TV album","coverUrl":"https://example.com/tv.jpg"}],
        "albumids":{"page":"{\"cursor\":\"opaque:dt+1\",\"more\":true,\"size\":36,\"total\":42}"}
    }})"), 36, page, albums));
    assert(albums.size() == 1 && albums[0].id == 12 && albums[0].cover_url == "https://example.com/tv.jpg");
    assert(page.more && page.cursor == "opaque:dt+1" && page.total == 42 && page.offset == 1);
    assert(artistAlbumRequest("42", 36, page)["page"] ==
           json::parse(R"({"cursor":"opaque:dt+1","more":true,"total":42,"size":36})"));

    assert(parseArtistAlbumPage(json::parse(R"({"code":200,"data":{"albumList":[
        null,{"id":false,"name":"invalid"},
        {"album":{"albumId":"13","albumName":"Alias","picUrl":null,"blurPicUrl":"https://example.com/blur.jpg",
                  "size":8,"publishTime":1640995200000}},
        {"id":13,"name":"Duplicate"}],"hasMore":false}})"), 2, page, albums));
    assert(albums.size() == 1 && albums[0].id == 13 && albums[0].name == "Alias");
    assert(albums[0].cover_url == "https://example.com/blur.jpg" && albums[0].track_count == 8);
    assert(albums[0].publish_time_ms == 1640995200000LL && !page.more && page.offset == 5);

    page = {};
    page.use_offset = true;
    assert(parseArtistAlbumPage(json::parse(R"({"code":200,"hotAlbums":[
        {"id":21,"name":"Generic album","picUrl":"https://example.com/album.jpg","size":"4"}],"more":true})"),
        36, page, albums));
    assert(albums.size() == 1 && albums[0].track_count == 4 && albums[0].cover_url == "https://example.com/album.jpg");
    assert(page.use_offset && page.cursor.empty() && page.more && page.offset == 1);
    assert(parseArtistAlbumPage(json::parse(R"({"code":200,"albums":[{"id":22,"name":"Last"}],"more":false})"),
                                1, page, albums));
    assert(albums.size() == 1 && albums[0].id == 22 && !page.more && page.offset == 2);
    assert(!parseArtistAlbumPage(json::parse(R"({"code":403,"hotAlbums":[]})"), 1, page, albums));
    assert(!parseArtistAlbumPage(json::parse(R"({"code":200,"data":{"albums":[null,{"id":4}]}})"), 1, page, albums));
    assert(!parseArtistAlbumPage(json::parse(R"({"code":200,"data":{"albumlist":null}})"), 1, page, albums));
    assert(page.offset == 2 && albums[0].id == 22);
    assert(parseArtistAlbumPage(json::parse(R"({"code":200,"data":{"albums":[]},"more":true})"), 1, page, albums));
    assert(albums.empty() && !page.more && page.offset == 2);
}

void detailFocusTraversesHeadersTracksPagingAlbumsAndRetry() {
    using F = ntv::DetailFocus;
    using ntv::DetailNavigation;
    int item = 0;
    const DetailNavigation hot{true, false, false, true, false, 11};
    assert(hot.move(F::HotSongs, item, 0, 1) == F::Albums);
    assert(hot.move(F::Albums, item, -1, 0) == F::HotSongs);
    assert(hot.move(F::Albums, item, 1, 0) == F::PlayAll);
    assert(hot.move(F::PlayAll, item, 0, -1) == F::Albums);
    assert(hot.move(F::PlayAll, item, 0, 1) == F::Item && item == 0);
    assert(hot.move(F::Item, item, 0, -1) == F::PlayAll);
    assert(hot.move(F::Item, item, 1, 0) == F::Item && item == 4);
    assert(hot.move(F::Item, item, 1, 0) == F::Item && item == 8);
    assert(hot.move(F::Item, item, -1, 0) == F::Item && item == 4);
    item = 7;
    assert(hot.move(F::Item, item, 0, 1) == F::Next);
    assert(hot.move(F::Next, item, 0, 1) == F::Controls);
    assert(hot.move(F::Controls, item, 0, -1) == F::Next);
    assert(hot.move(F::Next, item, 0, -1) == F::Item && item == 7);

    const DetailNavigation playlist{false, false, true, true, true, 11};
    assert(playlist.move(F::Subscribe, item, 0, 1) == F::PlayAll);
    assert(playlist.move(F::PlayAll, item, -1, 0) == F::Subscribe);
    item = 10;
    assert(playlist.move(F::Item, item, 0, 1) == F::Previous);
    assert(playlist.move(F::Previous, item, 1, 0) == F::More);
    assert(playlist.move(F::More, item, 0, 1) == F::Controls);
    assert(playlist.move(F::Controls, item, 0, -1) == F::More);

    const DetailNavigation albums{true, true, false, false, true, 7};
    item = 0;
    assert(albums.move(F::Albums, item, 0, 1) == F::Item);
    assert(albums.move(F::Item, item, 0, -1) == F::Albums);
    assert(albums.move(F::Item, item, 1, 0) == F::Item && item == 1);
    assert(albums.move(F::Item, item, 0, 1) == F::Item && item == 3);
    assert(albums.move(F::Item, item, 0, 1) == F::Item && item == 5);
    assert(albums.move(F::Item, item, 0, 1) == F::Item && item == 6);
    assert(albums.move(F::Item, item, 0, 1) == F::More);
    assert(albums.move(F::More, item, 0, -1) == F::Item && item == 6);
    assert(albums.normalize(F::Item, item) == F::Item && item == 6);

    const DetailNavigation retry{true, true, false, false, true, 0};
    assert(retry.move(F::Albums, item, 0, 1) == F::More);
    assert(retry.move(F::More, item, 0, -1) == F::Albums);
    assert(retry.move(F::More, item, 0, 1) == F::Controls);
    assert(retry.move(F::Controls, item, 0, -1) == F::More);
    const DetailNavigation empty{true, true, false, false, false, 0};
    assert(empty.normalize(F::More, item) == F::Albums);
    assert(empty.move(F::Albums, item, 0, 1) == F::Controls);
    assert(empty.move(F::Controls, item, 0, -1) == F::Albums);
    const DetailNavigation empty_playlist;
    assert(empty_playlist.move(F::Back, item, 0, 1) == F::Controls);
    assert(empty_playlist.move(F::Controls, item, 0, -1) == F::Back);
}

void settingsFocusReachesAllTabsAndEveryHelpRow() {
    ntv::SettingsFocus focus;
    for (int tab = 0; tab < 4; ++tab) {
        assert(focus.tab == tab && focus.row == -1);
        focus.move(1, 0, 4);
    }
    assert(focus.tab == 3);
    focus.move(-1, 0, 4);
    assert(focus.tab == 2);
    focus.move(0, 0, 3, true);
    assert(focus.row == 0);
    focus.move(0, 1, 3);
    focus.move(0, 1, 3);
    assert(focus.row == 2);
    for (int i = 0; i < 3; ++i) focus.move(0, -1, 3);
    focus.move(-1, 0, 3);
    assert(focus.tab == 1 && focus.row == -1);
    constexpr int help_rows = 12;
    for (int row = 0; row < help_rows; ++row) {
        focus.move(0, 1, help_rows);
        assert(focus.row == row);
    }
    focus.move(0, 1, help_rows);
    assert(focus.row == help_rows - 1);
    for (int row = help_rows - 2; row >= -1; --row) {
        focus.move(0, -1, help_rows);
        assert(focus.row == row);
    }
    focus.move(-1, 0, help_rows);
    assert(focus.tab == 0 && focus.row == -1);
}

} // namespace

int main(int argc, char **argv) {
    assert(argc == 2);
    const fs::path root(argv[1]);
    assert(fs::is_directory(root) && fs::is_empty(root));
    wakesOnlyOnNearbyDoubleTap();
    rejectsHeldMovedAndMultipleTouches();
    waitsForTimeAndRelease();
    autoSleepRequiresContinuousEligibleIdle();
    distinguishesDiscDragsAndSkips();
    accumulatesUncommittedSkips();
    metersStereoWithoutCancellation();
    atomicallyReplacesLocalRecords(root);
    evictsBadCacheAndReplacesQuality(root);
    sleepTimerTriggersOnce();
    searchesParseMixedShapesAndFilterInvalidKeywords();
    searchHotChartParsesOfficialItemListInRankOrder();
    searchHotFallbacksFillSparseListsWithoutDuplicates();
    fmQueuePreservesOrderAndIgnoresInvalidOrRepeatedIds();
    listsAndDeletesOnlyCompleteCacheEntries(root);
    qualityAndPlayerStylesCoverEveryPersistedIndex();
    waveBHelpersHandleBoundsAndInvalidInput();
    artistAlbumsParseTvCursorAndFallbackFormats();
    detailFocusTraversesHeadersTracksPagingAlbumsAndRetry();
    settingsFocusReachesAllTabsAndEveryHelpRow();
    std::puts("21 playback interaction, storage and TV feature test groups passed");
}
