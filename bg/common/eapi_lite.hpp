#pragma once

#include "json_lite.hpp"
#include <array>
#include <utility>

namespace ntv::bg::eapi_lite {

inline constexpr char kKey[] = "e82ckenh8dichen8";
inline constexpr std::string_view kSeparator = "-36cd479b6b5-";
inline constexpr std::string_view kHeader =
    R"("os":"android","appver":"1.1.80","versioncode":"1001080","osver":"9","mobilename":"NintendoSwitch","resolution":"1920x1080","channel":"netease","packageType":"official","sn":"")";
inline constexpr std::string_view kCookie =
    "os=android; appver=1.1.80; versioncode=1001080; osver=9; mobilename=NintendoSwitch; "
    "resolution=1920x1080; channel=netease; packageType=official; sn=";

inline void quote(std::string& out, std::string_view text) {
    out += '"';
    for (const unsigned char ch : text) {
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += static_cast<char>(ch);
        } else if (ch < 32) {
            constexpr char hex[] = "0123456789abcdef";
            out += "\\u00";
            out += hex[ch >> 4];
            out += hex[ch & 15];
        } else out += static_cast<char>(ch);
    }
    out += '"';
}

inline std::string payload(std::string_view body, std::string_view device, std::string_view session,
                           std::string_view request_id) {
    const auto object = json_lite::document(body);
    if (object.empty() || object.front() != '{' || !json_lite::field(object, "header").empty() ||
        !json_lite::field(object, "e_r").empty()) return {};
    std::string out(object.substr(0, object.size() - 1));
    json_lite::Scan scan(object);
    scan.take('{');
    if (scan.peek() != '}') out += ',';
    out += "\"header\":{";
    out += kHeader;
    out += ",\"deviceId\":";
    quote(out, device);
    out += ",\"requestId\":";
    quote(out, request_id);
    if (!session.empty()) {
        out += ",\"MUSIC_U\":";
        quote(out, session);
    }
    out += "},\"e_r\":\"true\"}";
    return out;
}

// Crypto provides md5(view, digest[16]), setKey(encrypt, key[16]) and block(in[16], out[16]).
template <class Crypto>
std::string encrypt(std::string_view path, std::string_view json, Crypto& crypto) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string input = "nobody";
    input += path;
    input += "use";
    input += json;
    input += "md5forencrypt";
    std::array<unsigned char, 16> digest{};
    if (!crypto.md5(input, digest.data())) return {};
    input.assign(path);
    input += kSeparator;
    input += json;
    input += kSeparator;
    for (const auto byte : digest) {
        input += "0123456789abcdef"[byte >> 4];
        input += "0123456789abcdef"[byte & 15];
    }
    const auto pad = 16 - input.size() % 16;
    input.append(pad, static_cast<char>(pad));
    if (!crypto.setKey(true, reinterpret_cast<const unsigned char*>(kKey))) return {};
    std::string out;
    out.reserve(2 * input.size());
    std::array<unsigned char, 16> block{};
    for (std::size_t offset = 0; offset < input.size(); offset += 16) {
        if (!crypto.block(reinterpret_cast<const unsigned char*>(input.data() + offset), block.data())) return {};
        for (const auto byte : block) {
            out += hex[byte >> 4];
            out += hex[byte & 15];
        }
    }
    return out;
}

template <class Crypto>
bool decrypt(std::string& body, Crypto& crypto) {
    if (body.empty() || body.size() % 16 ||
        !crypto.setKey(false, reinterpret_cast<const unsigned char*>(kKey))) return false;
    std::array<unsigned char, 16> block{};
    for (std::size_t offset = 0; offset < body.size(); offset += 16) {
        auto* bytes = reinterpret_cast<unsigned char*>(body.data() + offset);
        if (!crypto.block(bytes, block.data())) return false;
        std::copy(block.begin(), block.end(), bytes);
    }
    const auto pad = static_cast<unsigned char>(body.back());
    if (!pad || pad > 16 || !std::all_of(body.end() - pad, body.end(),
                                        [pad](unsigned char byte) { return byte == pad; })) return false;
    body.resize(body.size() - pad);
    const auto doc = json_lite::document(body);
    return !doc.empty() && (doc.front() == '{' || doc.front() == '[');
}

} // namespace ntv::bg::eapi_lite
