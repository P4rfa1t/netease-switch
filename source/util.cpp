#include "util.hpp"

#include <cmath>
#include <cstdarg>
#include <limits>
#include <mutex>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>

#include <switch.h>

namespace ntv {

static FILE *g_log = nullptr;
static std::mutex g_log_mutex;

double clockSeconds() {
    return (double)armGetSystemTick() / (double)armGetSystemTickFreq();
}

void logInit() {
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/netease-switch", 0777);
    g_log = fopen("sdmc:/switch/netease-switch/last.log", "w");
}

void logShutdown() {
    if (g_log) fclose(g_log);
    g_log = nullptr;
}

void logf(const char *fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    std::lock_guard<std::mutex> lock(g_log_mutex);
    printf("%s\n", buf);
    if (g_log) {
        fprintf(g_log, "%s\n", buf);
        fflush(g_log);
    }
}

std::string urlEncode(const std::string &in) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(in.size() * 3);
    for (unsigned char c : in) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back((char)c);
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

std::string sizedImageUrl(const std::string &url, int size) {
    constexpr char suffix[] = "music.126.net";
    const bool insecure = url.rfind("http://", 0) == 0;
    if (!insecure && url.rfind("https://", 0) != 0) return url;
    const size_t start = insecure ? 7 : 8;
    const size_t end = url.find_first_of("/?#", start);
    const std::string host = url.substr(start, end - start);
    constexpr size_t suffix_length = sizeof(suffix) - 1;
    if (host != suffix && (host.size() <= suffix_length ||
        host.compare(host.size() - suffix_length, suffix_length, suffix) != 0 ||
        host[host.size() - suffix_length - 1] != '.')) return url;
    if (host.find_first_of("@\\:") != std::string::npos) return url;

    std::string result = insecure ? "https://" + url.substr(start) : url;
    if (size > 0) {
        const size_t fragment = result.find('#');
        const size_t query = result.find('?');
        const size_t cut = std::min(query, fragment);
        if (cut != std::string::npos) result.erase(cut);
        const auto dimension = std::to_string(size);
        result += "?param=" + dimension + "y" + dimension;
    }
    return result;
}

std::string formatTime(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0) seconds = 0;
    if (seconds > std::numeric_limits<int>::max()) seconds = std::numeric_limits<int>::max();
    int total = static_cast<int>(seconds);
    char buf[32];
    snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    return buf;
}

std::string formatDuration(int ms) {
    if (ms < 0) ms = 0;
    return formatTime(ms / 1000.0);
}

std::string formatPlayCount(int64_t count) {
    if (count <= 0) return {};
    char buf[32];
    if (count >= 100000000LL) {
        snprintf(buf, sizeof(buf), "%.1f亿", static_cast<double>(count) / 100000000.0);
        return buf;
    }
    if (count >= 10000LL) {
        snprintf(buf, sizeof(buf), "%.1f万", static_cast<double>(count) / 10000.0);
        return buf;
    }
    snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(count));
    return buf;
}

size_t utf8Length(const std::string &s) {
    size_t n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++n;
    }
    return n;
}

std::string utf8Truncate(const std::string &s, size_t maxChars) {
    size_t chars = 0;
    size_t i = 0;
    while (i < s.size() && chars < maxChars) {
        unsigned char c = (unsigned char)s[i];
        size_t len = 1;
        if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        if (i + len > s.size()) break;
        i += len;
        ++chars;
    }
    if (i < s.size()) return s.substr(0, i) + "…";
    return s;
}

} // namespace ntv
