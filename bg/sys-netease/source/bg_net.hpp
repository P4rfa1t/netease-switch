#pragma once

#include "json_lite.hpp"
#include "stream_ring.hpp"
#include <mbedtls/ssl.h>
#include <switch.h>

namespace ntv::bg {

using MediaRing = StreamingByteRing<192 * 1024>;
const char* networkErrorText(Result error);

// Owned by the network worker. Only session invalidation and cancellation cross threads.
class BgNet {
public:
    ~BgNet();
    Result postEapi(std::string_view path, std::string_view body_json, std::string_view query_string,
                    std::string& out_body, const std::atomic<bool>& cancel);
    bool resolveMp3Url(uint64_t song_id, bool high_quality, std::string& out_url,
                       uint32_t& out_duration_ms, uint64_t& out_size, Result& out_error, const std::atomic<bool>& cancel);
    Result fetchHeartbeat(uint64_t seed_song_id, uint64_t playlist_id, const std::vector<uint64_t>& exclude_ids,
                          std::vector<HeartbeatTrack>& out_tracks, const std::atomic<bool>& cancel);
    Result streamHttpToRing(std::string_view url, MediaRing& ring, const std::atomic<bool>& cancel,
                            int& out_http_status, uint64_t expected_bytes = 0);
    void markSessionDirty() { session_dirty_.store(true); }
    void interruptDns();

private:
    Result init(bool tls);
    bool reloadSession();
    friend class HttpConnection;

    std::atomic<bool> session_dirty_{true};
    Mutex dns_mutex_{};
    u32 dns_handle_ = 0;
    bool dns_active_ = false;
    bool socket_ready_ = false;
    bool time_ready_ = false;
    bool rng_ready_ = false;
    bool tls_ready_ = false;
    bool session_valid_ = false;
    uint32_t request_sequence_ = 0;
    std::string session_;
    std::string device_;
    mbedtls_x509_crt ca_{};
    mbedtls_ssl_config tls_{};
};

} // namespace ntv::bg
