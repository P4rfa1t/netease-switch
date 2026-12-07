#pragma once

#include <switch.h>
#include <string>

#include "ipc_protocol.hpp"

namespace ntv::bg {

enum class LaunchOutcome { Started, AlreadyStarted, MissingPackage, Failed };

class IpcClient {
public:
    IpcClient() = default;
    ~IpcClient() { close(); }
    IpcClient(const IpcClient&) = delete;
    IpcClient& operator=(const IpcClient&) = delete;

    void show();
    void hide();
    Result status(BgStatus& out);
    Result track(uint32_t index, uint32_t revision, BgTrackInfo& out);
    Result control(Command command, uint32_t value = 0, uint32_t revision = 0);
    LaunchOutcome launchSysmodule(Result& out_rc);
    static bool boot2Enabled();
    static Result setBoot2Enabled(bool enabled);
    static std::string readLastBootDiag();
    std::string connectionText() const;
    const char* errorText(Result rc) const;
    bool connected() const { return visible_ && state_ == State::Connected; }
    bool stopping() const { return stopped_; }
    uint64_t connection() const { return connection_; }

private:
    enum class State { Connecting, Missing, ProbeFailed, OpenFailed, VersionMismatch, Stopping, Connected };
    void close();
    Result connect();
    Result checked(Result rc);
    Result setState(State state, Result rc);

    Service service_{};
    uint64_t retry_at_ = 0;
    uint64_t launch_until_ = 0;
    uint64_t connection_ = 0;
    State state_ = State::Connecting;
    Result connection_rc_ = 0;
    bool visible_ = false;
    bool stopped_ = false;
};

} // namespace ntv::bg
