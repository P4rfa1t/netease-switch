#include "http.hpp"

#include <cstdio>
#include <new>

#include "util.hpp"

namespace ntv {
namespace {

constexpr char kCaPath[] = "romfs:/cacert.pem";
constexpr char kUserAgent[] = "NeteaseMusic/1.1.80.260122145233(1001080);Android 9;Switch";
constexpr size_t kApiLimit = 16 * 1024 * 1024;
constexpr size_t kAudioLimit = 160 * 1024 * 1024;

struct FormHeaders {
    curl_slist *list = nullptr;
    ~FormHeaders() { curl_slist_free_all(list); }
    bool append(const char *value) {
        auto *next = curl_slist_append(list, value);
        if (!next) return false;
        list = next;
        return true;
    }
};

template<class Buffer>
struct ResponseBuffer {
    Buffer &body;
    size_t limit;
    const char *error = nullptr;

    static size_t write(char *ptr, size_t size, size_t count, void *userdata) noexcept {
        auto &response = *static_cast<ResponseBuffer *>(userdata);
        const size_t remaining = response.limit - response.body.size();
        if (size && count > remaining / size) {
            response.error = "响应超过大小限制";
            return 0;
        }
        const size_t bytes = size * count;
        try {
            response.body.insert(response.body.end(), ptr, ptr + bytes);
        } catch (const std::bad_alloc &) {
            response.error = "接收响应时内存不足";
            return 0;
        }
        return bytes;
    }
};

bool validCookiePart(const std::string &value) {
    return value.find_first_of(";\r\n") == std::string::npos &&
           value.find('\0') == std::string::npos;
}

} // namespace

HttpClient::~HttpClient() { shutdown(); }

bool HttpClient::init() {
    if (curl_) return true;
    init_error_.clear();
    FILE *ca = fopen(kCaPath, "rb");
    if (!ca) {
        init_error_ = "TLS CA 证书缺失或不可读 (romfs:/cacert.pem)";
        return false;
    }
    bool readable = fgetc(ca) != EOF;
    fclose(ca);
    if (!readable) {
        init_error_ = "TLS CA 证书为空或读取失败 (romfs:/cacert.pem)";
        return false;
    }
    curl_ = curl_easy_init();
    if (!curl_) init_error_ = "无法初始化 HTTP 客户端";
    return curl_ != nullptr;
}

void HttpClient::shutdown() {
    if (curl_) curl_easy_cleanup(curl_);
    curl_ = nullptr;
}

std::string HttpClient::prepare(const std::string &url, bool media) {
    if (!init()) return init_error_;
    curl_easy_reset(curl_);
    CURLcode result = CURLE_OK;
    auto option = [&](CURLoption key, auto value) {
        if (result == CURLE_OK) result = curl_easy_setopt(curl_, key, value);
    };
    option(CURLOPT_URL, url.c_str());
    option(CURLOPT_USERAGENT, kUserAgent);
    option(CURLOPT_REFERER, "https://music.163.com/");
#if LIBCURL_VERSION_NUM >= 0x075500
    option(CURLOPT_PROTOCOLS_STR, media ? "http,https" : "https");
    option(CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
    option(CURLOPT_PROTOCOLS, media ? CURLPROTO_HTTP | CURLPROTO_HTTPS : CURLPROTO_HTTPS);
    option(CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
#endif
    option(CURLOPT_FOLLOWLOCATION, media ? 1L : 0L);
    option(CURLOPT_MAXREDIRS, 5L);
    option(CURLOPT_CONNECTTIMEOUT, 10L);
    option(CURLOPT_TIMEOUT, media ? 120L : 30L);
    option(CURLOPT_NOSIGNAL, 1L);
    option(CURLOPT_ACCEPT_ENCODING, "");
    option(CURLOPT_CAINFO, kCaPath);
    option(CURLOPT_SSL_VERIFYPEER, 1L);
    option(CURLOPT_SSL_VERIFYHOST, 2L);
    return result == CURLE_OK ? std::string() : curl_easy_strerror(result);
}

size_t HttpClient::headerCallback(char *buffer, size_t size, size_t count, void *userdata) {
    const size_t bytes = size * count;
    try {
        static_cast<HttpClient *>(userdata)->onHeaderLine(std::string(buffer, bytes));
    } catch (const std::bad_alloc &) {
        return 0;
    }
    return bytes;
}

void HttpClient::onHeaderLine(const std::string &line) {
    if (line.size() < 11) return;
    std::string prefix = line.substr(0, 11);
    for (char &ch : prefix) {
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    }
    if (prefix != "set-cookie:") return;
    const auto start = line.find_first_not_of(" \t", 11);
    const auto end = line.find_first_of(";\r\n", 11);
    if (start == std::string::npos || start >= end) return;
    auto cookie = line.substr(start, end - start);
    const auto eq = cookie.find('=');
    if (eq == std::string::npos || eq == 0 || !validCookiePart(cookie)) return;
    if (cookie.compare(0, eq, "MUSIC_U") == 0) setCookie("MUSIC_U", cookie.substr(eq + 1));
}

HttpResult HttpClient::postFormWithCookie(const std::string &url, const std::string &body,
                                          const std::string &cookie, const std::atomic<bool> *cancel) {
    HttpResult result;
    if (cancel && cancel->load()) {
        result.error = "请求已取消";
        return result;
    }
    result.error = prepare(url, false);
    if (!result.error.empty()) return result;
    if (url.rfind("https://interface3.music.163.com/", 0) != 0 ||
        cookie.find_first_of("\r\n") != std::string::npos || cookie.find('\0') != std::string::npos) {
        result.error = "认证请求地址或 Cookie 无效";
        return result;
    }
    FormHeaders headers;
    if (!headers.append("Content-Type: application/x-www-form-urlencoded") ||
        (!cookie.empty() && !headers.append(("Cookie: " + cookie).c_str()))) {
        result.error = "构造请求头时内存不足";
        return result;
    }

    ResponseBuffer<std::string> response{result.body, kApiLimit};
    curl_easy_setopt(curl_, CURLOPT_POST, 1L);
    curl_easy_setopt(curl_, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl_, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
    curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, &decltype(response)::write);
    curl_easy_setopt(curl_, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl_, CURLOPT_HEADERFUNCTION, &HttpClient::headerCallback);
    curl_easy_setopt(curl_, CURLOPT_HEADERDATA, this);
    curl_easy_setopt(curl_, CURLOPT_HTTPHEADER, headers.list);
    configureCancellation(cancel);
    CURLcode code = curl_easy_perform(curl_);
    curl_easy_getinfo(curl_, CURLINFO_RESPONSE_CODE, &result.status);
    curl_easy_reset(curl_);
    if (code != CURLE_OK) {
        result.error = response.error ? response.error : curl_easy_strerror(code);
        result.body.clear();
    }
    return result;
}

void HttpClient::configureCancellation(const std::atomic<bool> *cancel) {
    if (!cancel) return;
    curl_easy_setopt(curl_, CURLOPT_XFERINFODATA, cancel);
    curl_easy_setopt(curl_, CURLOPT_XFERINFOFUNCTION, &HttpClient::progressCallback);
    curl_easy_setopt(curl_, CURLOPT_NOPROGRESS, 0L);
}

int HttpClient::progressCallback(void *userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return static_cast<const std::atomic<bool> *>(userdata)->load() ? 1 : 0;
}

bool HttpClient::download(const std::string &url, Media media, std::vector<unsigned char> &out,
                          const std::atomic<bool> *cancel, std::string *error) {
    out.clear();
    std::string failure;
    if (cancel && cancel->load()) failure = "下载已取消";
    else failure = prepare(url, true);
    if (failure.empty()) {
        ResponseBuffer<std::vector<unsigned char>> response{
            out, media == Media::Image ? ImageLimit : kAudioLimit};
        curl_easy_setopt(curl_, CURLOPT_HTTPGET, 1L);
        curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, &decltype(response)::write);
        curl_easy_setopt(curl_, CURLOPT_WRITEDATA, &response);
        configureCancellation(cancel);
        CURLcode code = curl_easy_perform(curl_);
        long status = 0;
        curl_easy_getinfo(curl_, CURLINFO_RESPONSE_CODE, &status);
        curl_easy_reset(curl_);
        if (code != CURLE_OK) failure = response.error ? response.error : curl_easy_strerror(code);
        else if (status < 200 || status >= 300) failure = "HTTP " + std::to_string(status);
        else if (media == Media::Audio && status != 200) failure = "音频响应不完整";
        else if (out.empty()) failure = "响应为空";
    }
    if (!failure.empty()) {
        out.clear();
        if (!cancel || !cancel->load()) logf("[http] download failed: %s", failure.c_str());
    }
    if (error) *error = failure;
    return failure.empty();
}

std::string HttpClient::cookie(const std::string &name) const {
    auto it = cookies_.find(name);
    return it == cookies_.end() ? std::string() : it->second;
}

void HttpClient::setCookie(const std::string &name, const std::string &value) {
    if (value.empty()) cookies_.erase(name);
    else if (validCookiePart(name) && validCookiePart(value)) cookies_[name] = value;
}

void HttpClient::loadCookieText(const std::string &path) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return;
    char buf[8193];
    const size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (n == sizeof(buf)) return;
    std::string data(buf, n);
    for (size_t start = 0; start < data.size();) {
        size_t end = data.find_first_of(";\r\n", start);
        if (end == std::string::npos) end = data.size();
        auto part = data.substr(start, end - start);
        start = end + 1;
        auto first = part.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        part = part.substr(first, part.find_last_not_of(" \t") - first + 1);
        auto eq = part.find('=');
        if (eq != std::string::npos && eq > 0) setCookie(part.substr(0, eq), part.substr(eq + 1));
    }
}

} // namespace ntv
