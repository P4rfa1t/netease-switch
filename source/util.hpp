#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace ntv {

double clockSeconds();
void logInit();
void logShutdown();
void logf(const char *fmt, ...);

std::string urlEncode(const std::string &in);
std::string sizedImageUrl(const std::string &url, int size);
std::string formatTime(double seconds);
std::string formatDuration(int ms);
std::string formatPlayCount(int64_t count);

size_t utf8Length(const std::string &s);
std::string utf8Truncate(const std::string &s, size_t maxChars);

} // namespace ntv
