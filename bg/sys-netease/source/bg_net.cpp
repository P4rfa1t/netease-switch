#include "bg_net.hpp"

#include "ams_service.hpp"
#include "eapi_lite.hpp"
#include "handoff_format.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <mbedtls/aes.h>
#include <mbedtls/md5.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/platform_util.h>
#include <netdb.h>
extern "C" {
#include <switch/services/bsd.h>
}

// The custom sysmodule startup does not initialize the libc wall clock.
extern "C" std::time_t time(std::time_t* out) noexcept {
    u64 now = 0;
    const auto value = R_SUCCEEDED(timeGetCurrentTime(TimeType_UserSystemClock, &now)) ?
        static_cast<std::time_t>(now) : static_cast<std::time_t>(-1);
    if (out) *out = value;
    return value;
}

namespace ntv::bg {
namespace {

// Raw bsd:u calls use the service ABI, before libnx translates flags and errno to newlib.
constexpr int kBsdSetFlags = 4;
constexpr int kBsdNonblocking = 0x800;
constexpr int kBsdInterrupted = 4;
constexpr int kBsdWouldBlock = 35;
constexpr int kBsdInProgress = 36;
constexpr char kUserAgent[] = "NeteaseMusic/1.1.80.260122145233(1001080);Android 9;Switch";
constexpr char kApiHost[] = "interface3.music.163.com";
constexpr std::size_t kMaxResponse = 128 * 1024;
constexpr long kMaxCaBytes = 384 * 1024;
constexpr uint64_t kMaxMedia = 160 * 1024 * 1024;
constexpr uint64_t kIoTimeout = 8'000'000'000;
constexpr SocketInitConfig kSocketConfig{0x4000, 0x8000, 0x8000, 0x10000, 0x1000, 0x1000, 2, 2, BsdServiceType_User};

Result requireService(const char* service) {
    const auto probe = probeAtmosphereService(service);
    if (R_FAILED(probe.rc)) return probe.rc;
    return probe.present ? 0 : result(Error::NetworkUnavailable);
}

bool safeTarget(std::string_view text) {
    return std::none_of(text.begin(), text.end(), [](unsigned char c) { return c <= 32 || c >= 127 || c == '\\'; });
}

struct Url {
    bool tls = false;
    std::string host;
    std::string authority;
    std::string target;
    uint16_t port = 0;
};

bool parseUrl(std::string_view text, Url& url) {
    if (text.size() > 4096 || !safeTarget(text)) return false;
    url.tls = text.substr(0, 8) == "https://";
    if (!url.tls && text.substr(0, 7) != "http://") return false;
    text.remove_prefix(url.tls ? 8 : 7);
    text = text.substr(0, text.find('#'));
    const auto end = text.find_first_of("/?");
    const auto authority = text.substr(0, end);
    const auto colon = authority.find(':');
    const auto host = authority.substr(0, colon);
    if (host.empty() || host.size() > 253 || !std::all_of(host.begin(), host.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
    })) return false;
    unsigned port = url.tls ? 443 : 80;
    if (colon != std::string_view::npos) {
        const auto number = authority.substr(colon + 1);
        const auto result = std::from_chars(number.data(), number.data() + number.size(), port);
        if (result.ec != std::errc{} || result.ptr != number.data() + number.size() || !port || port > 65535) return false;
    }
    url.port = static_cast<uint16_t>(port);
    url.host = host;
    url.authority = authority;
    const auto path = end == std::string_view::npos ? std::string_view{} : text.substr(end);
    url.target = path.empty() || path.front() == '?' ? "/" : "";
    url.target += path;
    return true;
}

std::string redirectUrl(const Url& base, std::string_view location) {
    if (location.empty()) return {};
    if (location.find("://") != std::string_view::npos) return std::string(location);
    if (location.front() == '#') return {};
    std::string out = base.tls ? "https:" : "http:";
    if (location.substr(0, 2) == "//") return out + std::string(location);
    out += "//" + base.authority;
    if (location.front() != '/') {
        const auto path = std::string_view(base.target).substr(0, base.target.find('?'));
        out += location.front() == '?' ? path : path.substr(0, path.rfind('/') + 1);
    }
    out += location;
    return out;
}

struct Crypto {
    Crypto() { mbedtls_aes_init(&aes); }
    ~Crypto() { mbedtls_aes_free(&aes); }
    bool md5(std::string_view input, unsigned char* digest) {
        return mbedtls_md5_ret(reinterpret_cast<const unsigned char*>(input.data()), input.size(), digest) == 0;
    }
    bool setKey(bool encrypt, const unsigned char* key) {
        mode = encrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT;
        return (encrypt ? mbedtls_aes_setkey_enc(&aes, key, 128) : mbedtls_aes_setkey_dec(&aes, key, 128)) == 0;
    }
    bool block(const unsigned char* input, unsigned char* output) {
        return mbedtls_aes_crypt_ecb(&aes, mode, input, output) == 0;
    }
    mbedtls_aes_context aes;
    int mode = 0;
};

int randomBytes(void*, unsigned char* out, std::size_t size) {
    return R_SUCCEEDED(csrngGetRandomBytes(out, size)) ? 0 : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

void wipe(std::string& value) {
    mbedtls_platform_zeroize(value.data(), value.size());
    value.clear();
}

bool readSessionField(const char* path, std::string& out, std::size_t limit) {
    wipe(out);
    auto* file = std::fopen(path, "rb");
    if (!file) return errno == ENOENT;
    out.resize(limit + 1);
    const auto got = std::fread(out.data(), 1, out.size(), file);
    const bool ok = !std::ferror(file) && got <= limit;
    std::fclose(file);
    out.resize(got);
    while (!out.empty() && (out.back() == '\r' || out.back() == '\n')) out.pop_back();
    if (ok && safeTarget(out) && out.find(';') == std::string::npos) return true;
    wipe(out);
    return false;
}

std::string_view trim(std::string_view value) {
    const auto begin = value.find_first_not_of(" \t");
    return begin == std::string_view::npos ? std::string_view{} : value.substr(begin, value.find_last_not_of(" \t") - begin + 1);
}

bool iequal(std::string_view value, std::string_view lower) {
    return value.size() == lower.size() && std::equal(value.begin(), value.end(), lower.begin(), [](char a, char b) {
        return (a >= 'A' && a <= 'Z' ? a + ('a' - 'A') : a) == b;
    });
}

struct Response {
    int status = 0;
    uint64_t length = 0;
    bool has_length = false;
    bool chunked = false;
    std::string location;
};

bool parseLength(std::string_view value, uint64_t& size, int base = 10) {
    if (value.empty()) return false;
    const auto end = value.data() + value.size();
    const auto rc = std::from_chars(value.data(), end, size, base);
    return rc.ec == std::errc{} && rc.ptr == end;
}

} // namespace

class HttpConnection {
public:
    HttpConnection(BgNet& net, const std::atomic<bool>& cancel) : net_(net), cancel_(cancel) { mbedtls_ssl_init(&ssl_); }
    ~HttpConnection() { mbedtls_ssl_free(&ssl_); closeSocket(); }

    Result open(const Url& url) {
        tls_ = url.tls;
        const auto rc = net_.init(tls_);
        if (R_FAILED(rc)) return rc;
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        addrinfo* list = nullptr;
        if (cancel_.load()) return result(Error::Cancelled);
        resolverSetEnableServiceDiscovery(false);
        const auto handle = resolverGetCancelHandle();
        if (!handle) return cancelledOr(Error::NetworkIo);
        mutexLock(&net_.dns_mutex_);
        net_.dns_handle_ = handle;
        net_.dns_active_ = true;
        mutexUnlock(&net_.dns_mutex_);
        const auto service = std::to_string(url.port);
        const int lookup = cancel_.load() ? EAI_FAIL : getaddrinfo(url.host.c_str(), service.c_str(), &hints, &list);
        mutexLock(&net_.dns_mutex_);
        net_.dns_active_ = false;
        mutexUnlock(&net_.dns_mutex_);
        if (lookup != 0) return cancelledOr(Error::NetworkIo);

        deadline_ = armGetSystemTick();
        for (auto* addr = list; addr && !cancel_.load(); addr = addr->ai_next) {
            fd_ = bsdSocket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
            if (fd_ < 0) continue;
            if (bsdFcntl(fd_, kBsdSetFlags, kBsdNonblocking) >= 0 && connectSocket(*addr)) break;
            closeSocket();
        }
        freeaddrinfo(list);
        if (fd_ < 0) return cancelledOr(Error::NetworkIo);
        if (!tls_) return 0;
        if (mbedtls_ssl_setup(&ssl_, &net_.tls_) != 0 || mbedtls_ssl_set_hostname(&ssl_, url.host.c_str()) != 0)
            return result(Error::TlsFailure);
        mbedtls_ssl_set_bio(&ssl_, this, sendBytes, recvBytes, nullptr);
        deadline_ = armGetSystemTick();
        int err;
        do { err = mbedtls_ssl_handshake(&ssl_); } while (waitRetry(err));
        return err == 0 && mbedtls_ssl_get_verify_result(&ssl_) == 0 && !cancel_.load() ? 0 : cancelledOr(Error::TlsFailure);
    }

    bool send(std::string_view text) {
        deadline_ = armGetSystemTick();
        while (!text.empty() && !cancel_.load()) {
            const auto* data = reinterpret_cast<const unsigned char*>(text.data());
            const int sent = tls_ ? mbedtls_ssl_write(&ssl_, data, text.size()) : sendBytes(this, data, text.size());
            if (sent > 0) text.remove_prefix(static_cast<std::size_t>(sent));
            else if (!waitRetry(sent)) return false;
        }
        return text.empty();
    }

    bool headers(Response& response) {
        deadline_ = armGetSystemTick();
        std::string line;
        if (!readLine(line) || (line.compare(0, 9, "HTTP/1.1 ") && line.compare(0, 9, "HTTP/1.0 ")) ||
            line.size() < 12 || (line.size() > 12 && line[12] != ' ')) return false;
        uint64_t code;
        if (!parseLength(std::string_view(line).substr(9, 3), code) || code < 200 || code > 599) return false;
        response.status = static_cast<int>(code);
        std::size_t total = line.size();
        while (readLine(line)) {
            if (line.empty()) return !(response.chunked && response.has_length);
            total += line.size() + 2;
            if (total > 16 * 1024) return false;
            const auto colon = line.find(':');
            if (colon == std::string::npos) return false;
            const auto name = std::string_view(line).substr(0, colon);
            const auto value = trim(std::string_view(line).substr(colon + 1));
            if (iequal(name, "content-length")) {
                if (response.has_length || !parseLength(value, response.length)) return false;
                response.has_length = true;
            } else if (iequal(name, "transfer-encoding")) {
                if (response.chunked || !iequal(value, "chunked")) return false;
                response.chunked = true;
            } else if (iequal(name, "location")) {
                if (!response.location.empty()) return false;
                response.location = value;
            } else if (iequal(name, "content-encoding") && !iequal(value, "identity")) return false;
        }
        return false;
    }

    template <class Sink>
    bool body(const Response& response, uint64_t limit, uint64_t expected, Sink sink) {
        reading_headers_ = false;
        uint64_t total = 0;
        const auto deliver = [&](uint64_t count) {
            if (count > limit - total) return false;
            while (count) {
                if (!available() && refill() <= 0) return false;
                const auto chunk = static_cast<std::size_t>(std::min<uint64_t>(count, available()));
                if (cancel_.load() || !sink(buffer_.data() + begin_, chunk)) return false;
                begin_ += chunk;
                count -= chunk;
                total += chunk;
            }
            return true;
        };
        if (response.chunked) {
            std::string line;
            while (readLine(line)) {
                uint64_t chunk;
                if (!parseLength(std::string_view(line).substr(0, line.find(';')), chunk, 16)) return false;
                if (!chunk) {
                    std::size_t trailers = 0;
                    while (readLine(line)) {
                        if (line.empty()) return !expected || total == expected;
                        trailers += line.size() + 2;
                        if (trailers > 16 * 1024 || line.find(':') == std::string::npos) return false;
                    }
                    return false;
                }
                if (!deliver(chunk) || !readLine(line) || !line.empty()) return false;
            }
            return false;
        }
        if (response.has_length) return (!expected || expected == response.length) && deliver(response.length);
        while (!cancel_.load()) {
            const int count = available() ? static_cast<int>(available()) : refill();
            if (count <= 0) return count == 0 && (!tls_ || clean_tls_end_) && (!expected || total == expected);
            if (!deliver(static_cast<unsigned>(count))) return false;
        }
        return false;
    }

private:
    Result cancelledOr(Error error) const { return result(cancel_.load() ? Error::Cancelled : error); }
    std::size_t available() const { return end_ - begin_; }
    void closeSocket() { if (fd_ >= 0) bsdClose(fd_); fd_ = -1; }

    bool wait(short flags) const {
        while (!cancel_.load() && armTicksToNs(armGetSystemTick() - deadline_) < kIoTimeout) {
            pollfd fd{fd_, flags, 0};
            const auto ready = bsdPoll(&fd, 1, 20);
            if (ready > 0) return !(fd.revents & POLLNVAL);
            if (ready < 0 && g_bsdErrno != kBsdInterrupted) return false;
        }
        return false;
    }
    bool waitRetry(int rc) const {
        if (rc == MBEDTLS_ERR_SSL_WANT_READ) return wait(POLLIN);
        if (rc == MBEDTLS_ERR_SSL_WANT_WRITE) return wait(POLLOUT);
        return false;
    }
    bool connectSocket(const addrinfo& addr) {
        if (bsdConnect(fd_, addr.ai_addr, addr.ai_addrlen) == 0) return true;
        if (g_bsdErrno != kBsdInProgress && g_bsdErrno != kBsdWouldBlock) return false;
        int err = 0;
        socklen_t size = sizeof(err);
        return wait(POLLOUT) && bsdGetSockOpt(fd_, SOL_SOCKET, SO_ERROR, &err, &size) == 0 && !err;
    }
    static int sendBytes(void* ctx, const unsigned char* data, std::size_t size) {
        auto& self = *static_cast<HttpConnection*>(ctx);
        if (self.cancel_.load()) return MBEDTLS_ERR_NET_SEND_FAILED;
        const auto n = bsdSend(self.fd_, data, size, 0);
        if (n >= 0) return static_cast<int>(n);
        return g_bsdErrno == kBsdWouldBlock || g_bsdErrno == kBsdInterrupted ?
            MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
    }
    static int recvBytes(void* ctx, unsigned char* data, std::size_t size) {
        auto& self = *static_cast<HttpConnection*>(ctx);
        if (self.cancel_.load()) return MBEDTLS_ERR_NET_RECV_FAILED;
        const auto n = bsdRecv(self.fd_, data, size, 0);
        if (n >= 0) return static_cast<int>(n);
        return g_bsdErrno == kBsdWouldBlock || g_bsdErrno == kBsdInterrupted ?
            MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_RECV_FAILED;
    }
    int refill() {
        if (!reading_headers_) deadline_ = armGetSystemTick();
        int n;
        do {
            n = tls_ ? mbedtls_ssl_read(&ssl_, buffer_.data(), buffer_.size()) : recvBytes(this, buffer_.data(), buffer_.size());
        } while (waitRetry(n));
        begin_ = 0;
        end_ = n > 0 ? static_cast<std::size_t>(n) : 0;
        clean_tls_end_ = n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
        return clean_tls_end_ ? 0 : n;
    }
    bool readLine(std::string& line) {
        line.clear();
        while (!cancel_.load() && line.size() <= 4096) {
            if (!available() && refill() <= 0) return false;
            const auto ch = static_cast<char>(buffer_[begin_++]);
            if (ch == '\n') {
                if (line.empty() || line.back() != '\r') return false;
                line.pop_back();
                return line.find('\r') == std::string::npos;
            }
            if ((static_cast<unsigned char>(ch) < 32 && ch != '\r' && ch != '\t') || ch == 127) return false;
            line += ch;
        }
        return false;
    }

    BgNet& net_;
    const std::atomic<bool>& cancel_;
    mbedtls_ssl_context ssl_;
    std::array<unsigned char, 4096> buffer_{};
    std::size_t begin_ = 0;
    std::size_t end_ = 0;
    uint64_t deadline_ = 0;
    int fd_ = -1;
    bool tls_ = false;
    bool reading_headers_ = true;
    bool clean_tls_end_ = false;
};

const char* networkErrorText(Result error) {
    if (error == result(Error::MissingCa)) return "缺少 TLS 证书，请先打开主程序";
    if (error == result(Error::TlsFailure)) return "TLS 证书校验或连接失败";
    if (error == result(Error::NetworkUnavailable)) return "网络服务尚未就绪";
    if (error == result(Error::TrialOnly)) return "该歌曲仅提供试听";
    if (error == result(Error::SongUnavailable)) return "没有可用的 MP3 音源";
    if (error == result(Error::InvalidResponse)) return "在线接口返回无效数据";
    if (error == result(Error::HttpFailure)) return "在线服务器拒绝了请求";
    if (error == result(Error::Busy)) return "无法启动后台网络线程";
    return "在线音频连接中断";
}

BgNet::~BgNet() {
    wipe(session_);
    wipe(device_);
    mbedtls_ssl_config_free(&tls_);
    mbedtls_x509_crt_free(&ca_);
    if (rng_ready_) csrngExit();
    if (time_ready_) timeExit();
    if (socket_ready_) socketExit();
}

Result BgNet::init(bool tls) {
    const char* ca_path = kCaCertPath;
    if (tls && !tls_ready_) {
        auto* file = std::fopen(ca_path, "rb");
        if (!file && errno == ENOENT) {
            ca_path = kCaCertPreviousPath;
            file = std::fopen(ca_path, "rb");
        }
        if (!file) return result(errno == ENOENT ? Error::MissingCa : Error::TlsFailure);
        const auto length = std::fseek(file, 0, SEEK_END) == 0 ? std::ftell(file) : -1;
        std::fclose(file);
        if (length <= 0 || length > kMaxCaBytes) return result(Error::TlsFailure);
    }
    if (!socket_ready_) {
        // libnx opens sfdnsres per resolver request, so check both services before connecting.
        Result rc = requireService("bsd:u");
        if (R_SUCCEEDED(rc)) rc = requireService("sfdnsres");
        if (R_FAILED(rc)) return rc;
        socket_ready_ = R_SUCCEEDED(socketInitialize(&kSocketConfig));
        if (!socket_ready_) return result(Error::NetworkUnavailable);
    }
    if (!tls || tls_ready_) return 0;
    if (!time_ready_) {
        const Result rc = requireService("time:u");
        if (R_FAILED(rc)) return rc;
        time_ready_ = R_SUCCEEDED(timeInitialize());
    }
    if (!rng_ready_) {
        const Result rc = requireService("csrng");
        if (R_FAILED(rc)) return rc;
        rng_ready_ = R_SUCCEEDED(csrngInitialize());
    }
    if (!time_ready_ || !rng_ready_ || std::time(nullptr) == static_cast<std::time_t>(-1))
        return result(Error::NetworkUnavailable);
    mbedtls_x509_crt_init(&ca_);
    mbedtls_ssl_config_init(&tls_);
    if (mbedtls_x509_crt_parse_file(&ca_, ca_path) == 0 &&
        mbedtls_ssl_config_defaults(&tls_, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) == 0) {
        mbedtls_ssl_conf_authmode(&tls_, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&tls_, &ca_, nullptr);
        mbedtls_ssl_conf_rng(&tls_, randomBytes, nullptr);
        mbedtls_ssl_conf_min_version(&tls_, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
        tls_ready_ = true;
        return 0;
    }
    mbedtls_ssl_config_free(&tls_);
    mbedtls_x509_crt_free(&ca_);
    return result(Error::TlsFailure);
}

void BgNet::interruptDns() {
    mutexLock(&dns_mutex_);
    if (dns_active_) resolverCancel(dns_handle_);
    mutexUnlock(&dns_mutex_);
}

bool BgNet::reloadSession() {
    if (session_dirty_.exchange(false)) {
        const bool session_ok = readSessionField(kMusicUPath, session_, 4096);
        const bool device_ok = readSessionField(kDeviceIdPath, device_, 256);
        session_valid_ = session_ok && device_ok;
    }
    return session_valid_;
}

Result BgNet::postEapi(std::string_view path, std::string_view body_json, std::string_view query_string,
                       std::string& out_body, const std::atomic<bool>& cancel) {
    out_body.clear();
    if (cancel.load()) return result(Error::Cancelled);
    if (path.empty() || path.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/") != path.npos ||
        !safeTarget(query_string) || query_string.find('#') != query_string.npos) return result(Error::BadRequest);
    Url url;
    std::string endpoint = std::string("https://") + kApiHost + "/eapi/" + std::string(path);
    if (!query_string.empty()) endpoint += "?" + std::string(query_string);
    if (!parseUrl(endpoint, url)) return result(Error::BadRequest);
    HttpConnection connection(*this, cancel);
    const auto opened = connection.open(url);
    if (R_FAILED(opened)) return opened;
    if (!reloadSession()) return result(Error::InvalidResponse);
    const auto request_id = std::to_string(static_cast<uint64_t>(std::time(nullptr)) * 1000) + "_" +
                            std::to_string(++request_sequence_);
    auto payload = eapi_lite::payload(body_json, device_, session_, request_id);
    Crypto crypto;
    auto encrypted = payload.empty() ? std::string{} : eapi_lite::encrypt("/api/" + std::string(path), payload, crypto);
    wipe(payload);
    if (encrypted.empty()) return result(Error::InvalidResponse);
    std::string request = "POST " + url.target + " HTTP/1.1\r\nHost: " + url.authority +
        "\r\nConnection: close\r\nAccept-Encoding: identity\r\nUser-Agent: " + kUserAgent +
        "\r\nContent-Type: application/x-www-form-urlencoded\r\nCookie: ";
    request += eapi_lite::kCookie;
    if (!device_.empty()) request += "; deviceId=" + device_;
    if (!session_.empty()) request += "; MUSIC_U=" + session_;
    request += "\r\nContent-Length: " + std::to_string(7 + encrypted.size()) + "\r\n\r\nparams=" + encrypted;
    wipe(encrypted);
    const bool sent = connection.send(request);
    wipe(request);
    Response response;
    if (!sent || !connection.headers(response)) return result(cancel.load() ? Error::Cancelled : Error::NetworkIo);
    if (response.status != 200) return result(Error::HttpFailure);
    out_body.reserve(response.has_length ? std::min<uint64_t>(response.length, kMaxResponse) : kMaxResponse);
    if (!connection.body(response, kMaxResponse, 0, [&](const unsigned char* data, std::size_t size) {
        out_body.append(reinterpret_cast<const char*>(data), size);
        return true;
    })) return result(cancel.load() ? Error::Cancelled : Error::NetworkIo);
    const auto doc = json_lite::document(out_body);
    if (!doc.empty() && doc.front() == '{') return 0;
    return eapi_lite::decrypt(out_body, crypto) ? 0 : result(Error::InvalidResponse);
}

bool BgNet::resolveMp3Url(uint64_t song_id, bool high_quality, std::string& out_url,
                         uint32_t& out_duration_ms, uint64_t& out_size, Result& out_error, const std::atomic<bool>& cancel) {
    const auto id = std::to_string(song_id);
    std::string response;
    for (const char* level : {high_quality ? "exhigh" : "standard", "standard"}) {
        const std::string body = "{\"ids\":\"[" + id + "]\",\"level\":\"" + level +
            "\",\"encodeType\":\"mp3\",\"trialMode\":\"0\"}";
        const std::string query = "ids=%5B" + id + "%5D&level=" + level + "&encodeType=mp3&trialMode=0";
        out_error = postEapi("song/enhance/player/url/v1", body, query, response, cancel);
        if (R_FAILED(out_error)) return false;
        ParsedSongUrl parsed;
        Url url;
        if (parseSongUrlResponse(response, parsed) && parseUrl(parsed.url, url)) {
            out_url = std::move(parsed.url);
            out_duration_ms = parsed.time;
            out_size = parsed.size;
            return true;
        }
        out_error = result(parsed.trial ? Error::TrialOnly : Error::SongUnavailable);
        if (std::string_view(level) == "standard") break;
    }
    return false;
}

Result BgNet::fetchHeartbeat(uint64_t seed_song_id, uint64_t playlist_id, const std::vector<uint64_t>& exclude_ids,
                             std::vector<HeartbeatTrack>& out_tracks, const std::atomic<bool>& cancel) {
    out_tracks.clear();
    constexpr char intelligence[] = "playmode/intelligence/list";
    constexpr char tv[] = "music/multi/terminal/tv/heart/beat/song/list";
    constexpr char similar[] = "v1/discovery/simiSong";
    const auto seed = std::to_string(seed_song_id);
    std::string exclude = "[";
    const auto count = std::min<std::size_t>(40, exclude_ids.size());
    for (std::size_t i = 0; i < count; ++i) {
        if (i) exclude += ',';
        exclude += std::to_string(exclude_ids[exclude_ids.size() - 1 - i]);
    }
    exclude += ']';
    std::string response;
    Result last = result(Error::SongUnavailable);
    const auto fetch = [&](std::string_view path, HeartbeatResponseKind kind, const std::string& body) {
        last = postEapi(path, body, {}, response, cancel);
        if (R_FAILED(last)) return false;
        if (!parseHeartbeatSongs(response, kind, out_tracks, 30)) {
            last = result(Error::InvalidResponse);
            out_tracks.clear();
            return false;
        }
        out_tracks.erase(std::remove_if(out_tracks.begin(), out_tracks.end(), [&](const auto& track) {
            return track.song_id == seed_song_id || std::find(exclude_ids.begin(), exclude_ids.end(), track.song_id) != exclude_ids.end();
        }), out_tracks.end());
        if (out_tracks.empty()) last = result(Error::SongUnavailable);
        return !out_tracks.empty();
    };
    if (seed_song_id && playlist_id && fetch(intelligence, HeartbeatResponseKind::Intelligence,
        "{\"songId\":" + seed + ",\"startMusicId\":" + seed + ",\"playlistId\":" + std::to_string(playlist_id) +
        ",\"type\":\"fromPlayOne\",\"count\":30}")) return 0;
    if (fetch(tv, HeartbeatResponseKind::Tv, "{\"limit\":\"30\",\"unPlaySongIds\":\"" + exclude + "\"}")) return 0;
    if (seed_song_id && fetch(similar, HeartbeatResponseKind::Similar,
                              "{\"songid\":" + seed + ",\"limit\":30,\"offset\":0}")) return 0;
    return last;
}

Result BgNet::streamHttpToRing(std::string_view initial, MediaRing& ring, const std::atomic<bool>& cancel,
                              int& out_http_status, uint64_t expected_bytes) {
    out_http_status = 0;
    std::string target(initial);
    for (unsigned redirects = 0; redirects <= 3 && !cancel.load(); ++redirects) {
        Url url;
        if (!parseUrl(target, url)) return result(Error::InvalidResponse);
        HttpConnection connection(*this, cancel);
        const auto rc = connection.open(url);
        if (R_FAILED(rc)) return rc;
        const auto request = "GET " + url.target + " HTTP/1.1\r\nHost: " + url.authority +
                             "\r\nConnection: close\r\nAccept-Encoding: identity\r\n\r\n";
        Response response;
        if (!connection.send(request) || !connection.headers(response)) break;
        out_http_status = response.status;
        if (response.status == 301 || response.status == 302 || response.status == 303 ||
            response.status == 307 || response.status == 308) {
            if (redirects == 3 || response.location.empty()) return result(Error::HttpFailure);
            target = redirectUrl(url, response.location);
            continue;
        }
        if (response.status != 200) return result(Error::HttpFailure);
        if (connection.body(response, kMaxMedia, expected_bytes, [&](const unsigned char* data, std::size_t size) {
            return ring.write(data, size, cancel);
        })) return 0;
        break;
    }
    return result(cancel.load() ? Error::Cancelled : Error::NetworkIo);
}

} // namespace ntv::bg
