#pragma once

#include <charconv>
#include <climits>
#include <cstdint>
#include <string>

#include "json.hpp"

namespace ntv {

// nlohmann's value()/at()/get() throw on null or type mismatch; an uncaught
// exception aborts on libnx. Always use these null-safe helpers.
inline std::string jsonStr(const nlohmann::json &j, const char *key, const char *fallback = "") {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null() || !it->is_string()) return fallback;
    return it->get<std::string>();
}

inline long long jsonInt(const nlohmann::json &j, const char *key, long long fallback = 0) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    if (it->is_number_unsigned()) {
        const auto v = it->get<uint64_t>();
        return v > static_cast<uint64_t>(LLONG_MAX) ? fallback : static_cast<long long>(v);
    }
    if (it->is_number_integer()) return it->get<long long>();
    if (it->is_number_float()) {
        const double value = it->get<double>();
        if (value >= static_cast<double>(LLONG_MIN) && value < static_cast<double>(LLONG_MAX))
            return static_cast<long long>(value);
    }
    if (it->is_string()) {
        const auto s = it->get<std::string>();
        long long v = fallback;
        const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
        if (r.ec == std::errc{} && r.ptr == s.data() + s.size()) return v;
    }
    return fallback;
}

inline uint64_t jsonId(const nlohmann::json &j, const char *key) {
    if (!j.is_object()) return 0;
    const auto it = j.find(key);
    if (it == j.end() || it->is_null()) return 0;
    if (it->is_number_unsigned()) return it->get<uint64_t>();
    if (it->is_number_integer()) {
        const auto value = it->get<int64_t>();
        return value > 0 ? static_cast<uint64_t>(value) : 0;
    }
    if (it->is_string()) {
        const auto s = it->get<std::string>();
        uint64_t value = 0;
        const auto r = std::from_chars(s.data(), s.data() + s.size(), value);
        if (r.ec == std::errc{} && r.ptr == s.data() + s.size()) return value;
    }
    return 0;
}

inline bool jsonBool(const nlohmann::json &j, const char *key, bool fallback = false) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null() || !it->is_boolean()) return fallback;
    return it->get<bool>();
}

} // namespace ntv
