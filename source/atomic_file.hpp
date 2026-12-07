#pragma once

#include <cerrno>
#include <cstdio>
#include <string>
#include <sys/stat.h>

namespace ntv::file {

// Callers serialize access. Recover an interrupted replacement before writing again.
inline bool recoverPrevious(const std::string &path, const std::string &previous) {
    struct stat info{};
    if (::stat(path.c_str(), &info) == 0) return S_ISREG(info.st_mode);
    if (errno != ENOENT) return false;
    if (::stat(previous.c_str(), &info) != 0) return errno == ENOENT;
    return S_ISREG(info.st_mode) && std::rename(previous.c_str(), path.c_str()) == 0;
}

inline bool replaceWithBackup(const std::string &temporary, const std::string &path) {
    const auto previous = path + ".prev";
    if (!recoverPrevious(path, previous)) return false;
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0) {
        return errno == ENOENT && std::rename(temporary.c_str(), path.c_str()) == 0;
    }
    if (!S_ISREG(info.st_mode)) return false;
    if (::stat(previous.c_str(), &info) == 0) {
        if (!S_ISREG(info.st_mode) || std::remove(previous.c_str()) != 0) return false;
    } else if (errno != ENOENT) {
        return false;
    }
    if (std::rename(path.c_str(), previous.c_str()) != 0) return false;
    if (std::rename(temporary.c_str(), path.c_str()) != 0) {
        std::rename(previous.c_str(), path.c_str());
        return false;
    }
    std::remove(previous.c_str());
    return true;
}

inline bool writeAtomic(const std::string &path, const std::string &content) {
    const auto temporary = path + ".tmp";
    auto *stream = std::fopen(temporary.c_str(), "wb");
    if (!stream) return false;
    const bool written = std::fwrite(content.data(), 1, content.size(), stream) == content.size();
    const bool flushed = std::fflush(stream) == 0;
    const bool closed = std::fclose(stream) == 0;
    if (written && flushed && closed && replaceWithBackup(temporary, path)) return true;
    std::remove(temporary.c_str());
    return false;
}

} // namespace ntv::file
