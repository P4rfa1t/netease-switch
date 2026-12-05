#pragma once

#include <atomic>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include <curl/curl.h>

namespace ntv {

struct HttpResult {
    long status = 0;
    std::string body;
    std::string error;
    bool ok() const { return error.empty() && status >= 200 && status < 300; }
};

class HttpClient {
public:
    enum class Media { Image, Audio };
    static constexpr size_t ImageLimit = 8 * 1024 * 1024;

    HttpClient() = default;
    ~HttpClient();
    HttpClient(const HttpClient &) = delete;
    HttpClient &operator=(const HttpClient &) = delete;

    bool init();
    void shutdown();
    const std::string &initError() const { return init_error_; }
    HttpResult postFormWithCookie(const std::string &url, const std::string &body,
                                  const std::string &cookie, const std::atomic<bool> *cancel = nullptr);
    bool download(const std::string &url, Media media, std::vector<unsigned char> &out,
                  const std::atomic<bool> *cancel = nullptr, std::string *error = nullptr);

    std::string cookie(const std::string &name) const;
    void setCookie(const std::string &name, const std::string &value);
    void clearCookies() { cookies_.clear(); }
    void loadCookieText(const std::string &path);

private:
    std::string prepare(const std::string &url, bool media);
    void onHeaderLine(const std::string &line);
    static size_t headerCallback(char *buffer, size_t size, size_t nitems, void *userdata);
    void configureCancellation(const std::atomic<bool> *cancel);
    static int progressCallback(void *userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t);

    CURL *curl_ = nullptr;
    std::map<std::string, std::string> cookies_;
    std::string init_error_;
};

} // namespace ntv
