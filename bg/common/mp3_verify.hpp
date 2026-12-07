#pragma once

#include "handoff_format.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <string>
#include <sys/stat.h>

namespace ntv::bg {
namespace detail {

inline bool nonMp3Prefix(const unsigned char* data, std::size_t size) {
    if (size >= 4 && (std::memcmp(data, "fLaC", 4) == 0 || std::memcmp(data, "OggS", 4) == 0 ||
                      std::memcmp(data, "RIFF", 4) == 0 || std::memcmp(data, "ftyp", 4) == 0)) return true;
    if (size >= 8 && std::memcmp(data + 4, "ftyp", 4) == 0) return true;
    std::size_t i = size >= 3 && std::memcmp(data, "\xEF\xBB\xBF", 3) == 0 ? 3 : 0;
    while (i < std::min<std::size_t>(size, 4096) && std::strchr(" \t\r\n\f\v", data[i]) && data[i]) ++i;
    return i < size && data[i] == '<';
}

struct Mp3Frame {
    unsigned size;
    unsigned version;
    unsigned rate;
};

inline Mp3Frame mp3Frame(const unsigned char* data) {
    const unsigned version = (data[1] >> 3) & 3;
    const unsigned bitrate = data[2] >> 4;
    const unsigned rate_index = (data[2] >> 2) & 3;
    if (data[0] != 0xFF || (data[1] & 0xE6) != 0xE2 || version == 1 ||
        bitrate == 0 || bitrate == 15 || rate_index == 3 || (data[3] & 3) == 2) return {};
    constexpr unsigned rates[]{44100, 48000, 32000};
    constexpr unsigned mpeg1[]{0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
    constexpr unsigned mpeg2[]{0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
    const unsigned rate = rates[rate_index] / (version == 3 ? 1 : version == 2 ? 2 : 4);
    const unsigned bytes = (version == 3 ? 144000 * mpeg1[bitrate] : 72000 * mpeg2[bitrate]) / rate +
                           ((data[2] >> 1) & 1);
    const bool mono = (data[3] >> 6) == 3;
    const unsigned side_info = version == 3 ? (mono ? 17 : 32) : (mono ? 9 : 17);
    return bytes >= 4 + side_info + ((data[1] & 1) ? 0 : 2) ? Mp3Frame{bytes, version, rate} : Mp3Frame{};
}

inline bool validHeader(const HandoffHeader& header) {
    return header.magic == kHandoffMagic && header.version == kHandoffVersion &&
           header.count > 0 && header.count <= kMaxTracks && header.selected_index < header.count &&
           static_cast<uint32_t>(header.play_mode) <= static_cast<uint32_t>(PlayMode::Heartbeat) &&
           header.volume_pct <= 100 && header.reserved == 0;
}

} // namespace detail

inline bool isVerifiedMp3(const unsigned char* data, std::size_t size) {
    if (!data || size < 4 || detail::nonMp3Prefix(data, size)) return false;
    std::size_t offset = 0;
    if (std::memcmp(data, "ID3", 3) == 0) {
        if (size < 10 || data[3] < 2 || data[3] > 4 || data[4] == 0xFF ||
            (data[5] & (0xFFu >> data[3]))) return false;
        std::size_t tag_size = 0;
        for (unsigned i = 6; i < 10; ++i) {
            if (data[i] & 0x80) return false;
            tag_size = (tag_size << 7) | data[i];
        }
        if (tag_size > size - 10) return false;
        offset = 10 + tag_size;
        if (data[3] == 4 && (data[5] & 0x10)) {
            if (size - offset < 10 || std::memcmp(data + offset, "3DI", 3) != 0 ||
                std::memcmp(data + offset + 3, data + 3, 7) != 0) return false;
            offset += 10;
        }
        if (detail::nonMp3Prefix(data + offset, size - offset)) return false;
    }

    constexpr std::size_t search_bytes = 4096;
    const auto window = std::min(search_bytes, size - offset);
    for (std::size_t i = 0; i < window && size - offset - i >= 4; ++i) {
        const auto* start = data + offset + i;
        const auto remaining = size - offset - i;
        const auto frame = detail::mp3Frame(start);
        if (!frame.size || frame.size > remaining) continue;
        const auto tail = remaining - frame.size;
        if (i == 0 && tail == 0) return true;
        if (tail < 4) continue;
        const auto next = detail::mp3Frame(start + frame.size);
        if (next.size && next.size <= tail && next.version == frame.version && next.rate == frame.rate) return true;
    }
    return false;
}

inline bool isSafeBasename(std::string_view name) {
    if (name.size() <= 4 || name.substr(name.size() - 4) != ".mp3" ||
        name.find("..") != std::string_view::npos || name.find_first_of("/\\:") != std::string_view::npos) return false;
    for (unsigned char ch : name) {
        if (ch < 0x20 || ch == 0x7F) return false;
    }
    return true;
}

inline void handoffWindow(std::size_t total, std::size_t selected, std::size_t limit,
                          std::size_t& out_start, std::size_t& out_count, std::size_t& out_selected) {
    out_count = std::min(total, limit);
    out_start = out_selected = 0;
    if (!out_count) return;
    selected = std::min(selected, total - 1);
    const auto half = out_count / 2;
    out_start = std::min(selected > half ? selected - half : 0, total - out_count);
    out_selected = selected - out_start;
}

inline bool validHandoffEntry(const HandoffEntry& entry) {
    const auto* end = static_cast<const char*>(std::memchr(entry.filename, 0, sizeof(entry.filename)));
    if (!std::memchr(entry.title, 0, sizeof(entry.title)) || !std::memchr(entry.artist, 0, sizeof(entry.artist))) return false;
    if (entry.flags == OnlineOnly) return entry.song_id > 0 && entry.filename[0] == 0;
    return entry.flags == LocalMp3 && end &&
           isSafeBasename({entry.filename, static_cast<std::size_t>(end - entry.filename)});
}

// On SD, callers serialize access and can recover the previous manifest after interrupted replacement.
template <class ReadEntry>
bool readHandoffManifest(const char* path, HandoffHeader& header, ReadEntry read_entry) {
    auto* file = std::fopen(path, "rb");
    if (!file && errno == ENOENT) file = std::fopen((std::string(path) + ".prev").c_str(), "rb");
    if (!file) return false;
    HandoffHeader candidate{};
    bool ok = std::fread(&candidate, sizeof(candidate), 1, file) == 1 && detail::validHeader(candidate);
    for (uint32_t i = 0; ok && i < candidate.count; ++i) {
        HandoffEntry entry{};
        ok = std::fread(&entry, sizeof(entry), 1, file) == 1 && validHandoffEntry(entry) &&
             read_entry(candidate, i, entry);
    }
    if (ok) ok = std::fgetc(file) == EOF && !std::ferror(file);
    const bool closed = std::fclose(file) == 0;
    if (ok && closed) header = candidate;
    return ok && closed;
}

inline bool replaceHandoffManifest(const char* part, const char* path) {
    std::error_code error;
    std::filesystem::rename(part, path, error);
    return !error;
}

inline bool replaceFileRecoverable(const char* part, const char* path) {
    const auto previous = std::string(path) + ".prev";
    if (std::rename(part, path) == 0) {
        std::remove(previous.c_str());
        return true;
    }
    // Horizon SD rename can reject an existing destination. Keep the previous
    // file available for recovery until the replacement is visible.
    struct stat info{};
    if (stat(path, &info) != 0 || !S_ISREG(info.st_mode)) return false;
    if (std::remove(previous.c_str()) != 0 && errno != ENOENT) return false;
    if (std::rename(path, previous.c_str()) != 0) return false;
    if (std::rename(part, path) != 0) {
        std::rename(previous.c_str(), path);
        return false;
    }
    std::remove(previous.c_str());
    return true;
}

inline bool writeHandoffManifestAtomic(const char* path, const HandoffHeader& header, const HandoffEntry* entries,
                                      bool (*replace)(const char*, const char*) = replaceHandoffManifest) {
    if (!entries || !detail::validHeader(header)) return false;
    for (uint32_t i = 0; i < header.count; ++i) {
        if (!validHandoffEntry(entries[i])) return false;
    }
    const auto part = std::string(path) + ".part";
    auto* file = std::fopen(part.c_str(), "wb");
    if (!file) return false;
    const bool written = std::fwrite(&header, sizeof(header), 1, file) == 1 &&
                         std::fwrite(entries, sizeof(*entries), header.count, file) == header.count;
    const bool closed = std::fclose(file) == 0;
    if (written && closed && replace(part.c_str(), path)) return true;
    std::remove(part.c_str());
    return false;
}

} // namespace ntv::bg
