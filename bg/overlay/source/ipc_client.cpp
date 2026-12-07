#include "ipc_client.hpp"

#include "ams_service.hpp"
#include "boot_diag.hpp"

#include <cstdio>
#include <cstring>

namespace ntv::bg {
namespace {

constexpr Result kUnavailable = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
constexpr Result kAlreadyStarted = MAKERESULT(15, 2);
constexpr Result kPathNotFound = MAKERESULT(2, 1);
constexpr Result kPathAlreadyExists = MAKERESULT(2, 2);
constexpr char kPackage[] = "/atmosphere/contents/420000000007E5A1/exefs.nsp";
constexpr char kFlags[] = "/atmosphere/contents/420000000007E5A1/flags";
constexpr char kBoot2Flag[] = "/atmosphere/contents/420000000007E5A1/flags/boot2.flag";

} // namespace

void IpcClient::show() {
    retry_at_ = 0;
    visible_ = true;
    setState(stopped_ ? State::Stopping : State::Connecting, kUnavailable);
}

void IpcClient::hide() {
    visible_ = false;
    close();
}

void IpcClient::close() {
    // Horizon drops the server session when this handle closes. No synchronous close IPC is needed.
    if (serviceIsActive(&service_) && service_.own_handle) svcCloseHandle(service_.session);
    service_ = {};
}

Result IpcClient::connect() {
    if (serviceIsActive(&service_)) return 0;
    const uint64_t now = armGetSystemTick();
    if (!visible_) return kUnavailable;
    if (now < retry_at_) return connection_rc_;
    retry_at_ = now + armNsToTicks(stopped_ || now < launch_until_ ? 250'000'000 : 1'000'000'000);

    // Atmosphère defers GetService on an unregistered name, so check before opening.
    const auto probe = probeAtmosphereService(kServiceName);
    if (R_FAILED(probe.rc)) return setState(State::ProbeFailed, probe.rc);
    if (!probe.present) {
        stopped_ = false;
        return setState(now < launch_until_ ? State::Connecting : State::Missing, kUnavailable);
    }
    if (stopped_) return setState(State::Stopping, kUnavailable);
    const Result open_rc = smGetService(&service_, kServiceName);
    if (R_FAILED(open_rc)) return setState(State::OpenFailed, open_rc);
    ++connection_;
    return 0;
}

Result IpcClient::setState(State state, Result rc) {
    state_ = state;
    connection_rc_ = rc;
    return rc;
}

Result IpcClient::checked(Result rc) {
    if (rc == result(Error::VersionMismatch)) {
        close();
        return setState(State::VersionMismatch, rc);
    }
    if (R_FAILED(rc) && R_MODULE(rc) != kResultModule) {
        close();
        return setState(State::OpenFailed, rc);
    }
    return rc;
}

Result IpcClient::status(BgStatus& out) {
    Result rc = connect();
    if (R_FAILED(rc)) return rc;
    const Request request{kProtocolVersion, 0, 0};
    rc = serviceDispatchInOut(&service_, static_cast<u32>(Command::GetStatus), request, out);
    if (rc == result(Error::VersionMismatch)) return checked(rc);
    if (R_SUCCEEDED(rc)) {
        if (!compatible(out.version)) return checked(result(Error::VersionMismatch));
        if (out.queue_count > kMaxTracks || out.volume_pct > 100 ||
            (out.queue_index != kNoTrack && out.queue_index >= out.queue_count)) rc = result(Error::BadRequest);
    }
    if (R_FAILED(rc)) {
        close();
        return setState(State::OpenFailed, rc);
    }
    out.error[sizeof(out.error) - 1] = '\0';
    launch_until_ = 0;
    return setState(State::Connected, 0);
}

Result IpcClient::track(uint32_t index, uint32_t revision, BgTrackInfo& out) {
    if (!connected()) return kUnavailable;
    const Request request{kProtocolVersion, index, revision};
    const Result rc = serviceDispatchInOut(&service_, static_cast<u32>(Command::GetTrackInfo), request, out);
    if (R_SUCCEEDED(rc)) {
        if (out.index != index || out.queue_revision != revision) return result(Error::StaleQueue);
        out.title[sizeof(out.title) - 1] = '\0';
        out.artist[sizeof(out.artist) - 1] = '\0';
    }
    return checked(rc);
}

Result IpcClient::control(Command command, uint32_t value, uint32_t revision) {
    if (!connected()) return R_FAILED(connection_rc_) ? connection_rc_ : kUnavailable;
    const Request request{kProtocolVersion, value, revision};
    const Result rc = checked(serviceDispatchIn(&service_, static_cast<u32>(command), request));
    if (command == Command::Shutdown && R_SUCCEEDED(rc)) {
        stopped_ = true;
        retry_at_ = 0;
        setState(State::Stopping, kUnavailable);
        close();
    }
    return rc;
}

LaunchOutcome IpcClient::launchSysmodule(Result& out_rc) {
    auto* sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd) {
        out_rc = kUnavailable;
        return LaunchOutcome::Failed;
    }
    FsDirEntryType type{};
    out_rc = fsFsGetEntryType(sd, kPackage, &type);
    if (R_VALUE(out_rc) == kPathNotFound) return LaunchOutcome::MissingPackage;
    if (R_FAILED(out_rc)) return LaunchOutcome::Failed;
    if (type != FsDirEntryType_File) {
        out_rc = kPathNotFound;
        return LaunchOutcome::MissingPackage;
    }
    out_rc = pmshellInitialize();
    if (R_FAILED(out_rc)) return LaunchOutcome::Failed;
    constexpr NcmProgramLocation location{0x420000000007E5A1, NcmStorageId_None, {}};
    u64 pid = 0;
    out_rc = pmshellLaunchProgram(0, &location, &pid);
    pmshellExit();
    if (R_FAILED(out_rc) && R_VALUE(out_rc) != kAlreadyStarted) return LaunchOutcome::Failed;

    retry_at_ = 0;
    launch_until_ = armGetSystemTick() + armNsToTicks(3'000'000'000);
    setState(State::Connecting, kUnavailable);
    return R_SUCCEEDED(out_rc) ? LaunchOutcome::Started : LaunchOutcome::AlreadyStarted;
}

bool IpcClient::boot2Enabled() {
    auto* sd = fsdevGetDeviceFileSystem("sdmc");
    FsDirEntryType type{};
    return sd && R_SUCCEEDED(fsFsGetEntryType(sd, kBoot2Flag, &type)) && type == FsDirEntryType_File;
}

Result IpcClient::setBoot2Enabled(bool enabled) {
    auto* sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd) return kUnavailable;
    if (!enabled) {
        const Result rc = fsFsDeleteFile(sd, kBoot2Flag);
        return R_VALUE(rc) == kPathNotFound ? 0 : rc;
    }
    Result rc = fsFsCreateDirectory(sd, kFlags);
    if (R_FAILED(rc) && R_VALUE(rc) != kPathAlreadyExists) return rc;
    rc = fsFsCreateFile(sd, kBoot2Flag, 0, 0);
    return R_VALUE(rc) == kPathAlreadyExists && boot2Enabled() ? 0 : rc;
}

std::string IpcClient::readLastBootDiag() {
    auto* file = std::fopen(kBootDiagPath, "rb");
    if (!file) return {};
    char line[48]{};
    const bool read = std::fgets(line, sizeof(line), file) != nullptr;
    std::fclose(file);
    if (!read) return {};

    // Display only the fixed stage names and Result written by the sysmodule.
    char stage[24], hex[9];
    int end = 0;
    if (std::sscanf(line, "stage=%23[a-z_] rc=0x%8[0-9a-fA-F]%n", stage, hex, &end) != 2 ||
        line[end] != '\n' || line[end + 1] != '\0') return {};
    for (const char* name : kBootStageNames) {
        if (std::strcmp(stage, name) == 0) return std::string(line, end);
    }
    return {};
}

std::string IpcClient::connectionText() const {
    switch (state_) {
        case State::Missing: return "后台服务未启动";
        case State::Connecting: return "正在连接后台服务…";
        case State::Stopping: return "正在关闭后台服务…";
        case State::VersionMismatch: return "协议版本不符";
        case State::Connected: return {};
        case State::ProbeFailed:
        case State::OpenFailed:
            char text[64];
            std::snprintf(text, sizeof(text), "%s (0x%08X)",
                          state_ == State::ProbeFailed ? "SM 探测失败" : "连接失败", connection_rc_);
            return text;
    }
    return {};
}

const char* IpcClient::errorText(Result rc) const {
    if (rc == result(Error::VersionMismatch)) return "协议版本不符";
    if (rc == result(Error::EmptyQueue)) return "当前来源没有 MP3";
    if (rc == result(Error::Busy)) return "正在加载队列";
    if (rc == result(Error::NoHandoff)) return "没有有效的交接队列，请从主程序发送";
    if (rc == result(Error::HandoffIo)) return "无法读取交接队列，请在发送完成后重试";
    if (rc == result(Error::LocalQueueIo)) return "无法读取音乐目录";
    if (rc == result(Error::Asleep)) return "主机正在休眠";
    if (rc == result(Error::StaleQueue) || rc == result(Error::OutOfRange)) return "队列已更新";
    if (rc == result(Error::MissingCa)) return "缺少 TLS 证书，请先打开主程序";
    if (rc == result(Error::TlsFailure)) return "TLS 证书校验或连接失败";
    if (rc == result(Error::NetworkUnavailable)) return "网络服务尚未就绪";
    if (rc == result(Error::NetworkIo)) return "在线音频连接中断";
    if (rc == result(Error::TrialOnly)) return "该歌曲仅提供试听";
    if (rc == result(Error::SongUnavailable)) return "没有可用的 MP3 音源";
    if (rc == result(Error::InvalidResponse)) return "在线接口返回无效数据";
    if (rc == result(Error::HttpFailure)) return "在线服务器拒绝了请求";
    if (rc == result(Error::Cancelled)) return "已取消在线请求";
    if (R_MODULE(rc) == kResultModule) return "后台请求失败";
    return "后台连接已断开";
}

} // namespace ntv::bg
