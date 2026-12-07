#include "bg_player.hpp"
#include "ams_service.hpp"
#include "boot_diag.hpp"
#include "handoff_format.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <switch.h>
#include <sys/stat.h>

namespace {
using namespace ntv::bg;

constexpr std::size_t kHeapSize = 0x180000;
constexpr s32 kMaxSessions = 4;
alignas(0x1000) unsigned char inner_heap[kHeapSize];
BgPlayer player{};
Result init_result;
bool sm_ready;
bool fs_ready;
bool sd_mounted;

void writeBootDiag(BootStage stage, Result rc) {
    if (!sd_mounted) return;
    char line[48];
    const int size = std::snprintf(line, sizeof(line), "stage=%s rc=0x%X\n",
                                   kBootStageNames[static_cast<unsigned>(stage)], rc);
    if (size <= 0 || static_cast<std::size_t>(size) >= sizeof(line)) return;
    if (auto* file = std::fopen(kBootDiagPath, "wb")) {
        std::setvbuf(file, nullptr, _IONBF, 0);
        std::fwrite(line, 1, size, file);
        std::fclose(file);
    }
}

Result initialize() {
    Result rc = smInitialize();
    if (R_FAILED(rc)) return rc;
    sm_ready = true;

    // SD mounting is firmware-independent, so a later firmware-query error can be recorded.
    rc = fsInitialize();
    if (R_FAILED(rc)) return rc;
    fs_ready = true;
    rc = fsdevMountSdmc();
    if (R_FAILED(rc)) return rc;
    sd_mounted = true;
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/netease-switch", 0777);
    mkdir(kBgDirectory, 0777);

    rc = setsysInitialize();
    if (R_FAILED(rc)) return rc;
    SetSysFirmwareVersion firmware{};
    rc = setsysGetFirmwareVersion(&firmware);
    setsysExit();
    if (R_SUCCEEDED(rc)) hosversionSet(MAKEHOSVERSION(firmware.major, firmware.minor, firmware.micro));
    return rc;
}

static_assert(sizeof(CmifInHeader) == sizeof(cmif::Header));
static_assert(sizeof(CmifOutHeader) == sizeof(cmif::Header));
static_assert(sizeof(HipcHeader) == cmif::kHipcHeaderSize);
static_assert(CMIF_IN_HEADER_MAGIC == cmif::kInMagic && CMIF_OUT_HEADER_MAGIC == cmif::kOutMagic);

enum class Disposition { Reply, Close, Shutdown };

void reply(void* tls, Result rc, const void* payload = nullptr, std::size_t size = 0) {
    if (R_FAILED(rc)) size = 0;
    std::memset(tls, 0, cmif::kTlsSize);
    HipcMetadata meta{};
    meta.num_data_words = cmif::dataWords(size);
    const HipcRequest response = hipcMakeRequest(tls, meta);
    cmif::encodeReply(cmifGetAlignedDataStart(response.data_words, tls), rc, payload, size);
}

Disposition dispatch(void* tls) {
    const auto hipc = hipcParseRequest(tls);
    const auto& meta = hipc.meta;
    for (u32 i = 0; i < meta.num_copy_handles; ++i) svcCloseHandle(hipc.data.copy_handles[i]);
    for (u32 i = 0; i < meta.num_move_handles; ++i) svcCloseHandle(hipc.data.move_handles[i]);
    if (meta.type == CmifCommandType_Close) return Disposition::Close;
    if (meta.num_copy_handles || meta.num_move_handles || meta.send_pid || meta.num_send_statics ||
        meta.num_send_buffers || meta.num_recv_buffers || meta.num_exch_buffers || meta.num_recv_statics ||
        meta.num_data_words > (cmif::kTlsSize - cmif::kHipcHeaderSize) / 4) {
        return Disposition::Close;
    }

    const void* data = cmifGetAlignedDataStart(hipc.data.data_words, tls);
    if (meta.type == CmifCommandType_Control && meta.num_data_words == cmif::dataWords(0)) {
        // serviceCreate() probes CMIF control command 3 during smGetService().
        cmif::Header header{};
        std::memcpy(&header, data, sizeof(header));
        if (header.magic == cmif::kInMagic && header.version == 0 && header.token == 0 &&
            header.command_or_result == 3) {
            constexpr u16 pointer_buffer_size = 0;
            reply(tls, 0, &pointer_buffer_size, sizeof(pointer_buffer_size));
            return Disposition::Reply;
        }
    }
    if (meta.type != CmifCommandType_Request) {
        reply(tls, result(Error::Unsupported));
        return Disposition::Reply;
    }

    Command command{};
    Request request{};
    const Result rc = cmif::decodeRequest(data, meta.num_data_words, command, request);
    if (R_FAILED(rc)) {
        reply(tls, rc);
        return Disposition::Reply;
    }
    switch (command) {
        case Command::GetStatus: {
            const auto status = player.status();
            reply(tls, 0, &status, sizeof(status));
            return Disposition::Reply;
        }
        case Command::GetTrackInfo: {
            BgTrackInfo track{};
            const Result track_rc = player.trackInfo(request, track);
            reply(tls, track_rc, &track, sizeof(track));
            return Disposition::Reply;
        }
        case Command::Shutdown:
            reply(tls, 0);
            return Disposition::Shutdown;
        default:
            reply(tls, player.control(command, request));
            return Disposition::Reply;
    }
}

class PowerMonitor {
public:
    Result start() {
        // Avoid SM's deferred service lookup on early boot.
        const auto probe = probeAtmosphereService("psc:m");
        if (R_FAILED(probe.rc)) return probe.rc;
        if (!probe.present) return MAKERESULT(21, 7); // SM NotRegistered.
        Result rc = pscmInitialize();
        if (R_FAILED(rc)) return rc;
        rc = registerModule();
        if (R_FAILED(rc)) {
            serviceClose(&module_.srv);
            pscmExit();
        }
        return rc;
    }

    ~PowerMonitor() {
        if (handle() == INVALID_HANDLE) return;
        pscPmModuleFinalize(&module_);
        eventClose(&module_.event);
        pscPmModuleClose(&module_);
        pscmExit();
    }

    Handle handle() const { return module_.event.revent; }

    bool update() {
        eventClear(&module_.event);
        PscPmState state{};
        u32 flags = 0;
        if (R_FAILED(pscPmModuleGetRequest(&module_, &state, &flags))) return true;
        switch (state) {
            case PscPmState_ReadySleep:
            case PscPmState_ReadySleepCritical:
            case PscPmState_ReadyShutdown:
                player.suspend(true);
                break;
            case PscPmState_ReadyAwaken:
            case PscPmState_ReadyAwakenCritical:
            case PscPmState_Awake:
                player.suspend(false);
                break;
            default:
                break;
        }
        pscPmModuleAcknowledge(&module_, state);
        return state != PscPmState_ReadyShutdown;
    }

private:
    Result registerModule() {
        SfDispatchParams create{};
        create.out_num_objects = 1;
        create.out_objects = &module_.srv;
        const Result rc = serviceDispatchImpl(pscmGetServiceSession(), 0, nullptr, 0, nullptr, 0, create);
        if (R_FAILED(rc)) return rc;

        // libnx's enum lists firmware IDs. Send the custom ID as a u32 to PSC.
        constexpr u32 id = 0x4E54;
        Handle event = INVALID_HANDLE;
        SfDispatchParams configure{};
        configure.buffer_attrs.attr0 = SfBufferAttr_In | SfBufferAttr_HipcMapAlias;
        configure.out_handle_attrs.attr0 = SfOutHandleAttr_HipcCopy;
        configure.out_handles = &event;
        const Result init = serviceDispatchImpl(&module_.srv, 0, &id, sizeof(id), nullptr, 0, configure);
        if (R_SUCCEEDED(init)) eventLoadRemote(&module_.event, event, false);
        return init;
    }

    PscPmModule module_{};
};

Result serve(Handle port, PowerMonitor& power) {
    std::array<Handle, kMaxSessions> sessions{};
    s32 count = 0;
    const auto drop = [&](s32 index) {
        svcCloseHandle(sessions[index]);
        sessions[index] = sessions[--count];
    };
    void* tls = armGetTls();
    Result exit_rc = 0;

    while (true) {
        std::array<Handle, kMaxSessions + 2> handles{};
        s32 used = 0;
        const s32 power_index = power.handle() == INVALID_HANDLE ? -1 : used++;
        if (power_index >= 0) handles[power_index] = power.handle();
        const s32 port_index = count < kMaxSessions ? used++ : -1;
        if (port_index >= 0) handles[port_index] = port;
        const s32 session_base = used;
        for (s32 i = 0; i < count; ++i) handles[used++] = sessions[i];

        s32 ready = -1;
        const Result wait_rc = svcWaitSynchronization(&ready, handles.data(), used, UINT64_MAX);
        if (R_VALUE(wait_rc) == KERNELRESULT(Cancelled)) continue;
        if (R_FAILED(wait_rc) || ready < 0 || ready >= used) {
            exit_rc = R_FAILED(wait_rc) ? wait_rc : result(Error::BadRequest);
            break;
        }
        if (ready == power_index) {
            if (!power.update()) break;
            continue;
        }
        if (ready == port_index) {
            Handle session = INVALID_HANDLE;
            if (R_SUCCEEDED(svcAcceptSession(&session, port))) sessions[count++] = session;
            continue;
        }

        const s32 index = ready - session_base;
        const Handle session = sessions[index];
        std::memset(tls, 0, cmif::kTlsSize);
        const Result receive_rc = svcReplyAndReceive(&ready, &session, 1, INVALID_HANDLE, 0);
        if (R_FAILED(receive_rc)) {
            if (R_VALUE(receive_rc) != KERNELRESULT(TimedOut) &&
                R_VALUE(receive_rc) != KERNELRESULT(Cancelled)) drop(index);
            continue;
        }

        const auto action = dispatch(tls);
        if (action == Disposition::Close) {
            drop(index);
            continue;
        }
        // A reply with no wait handles and a zero timeout normally returns TimedOut.
        const Result reply_rc = svcReplyAndReceive(&ready, nullptr, 0, session, 0);
        if (action == Disposition::Shutdown) {
            if (R_VALUE(reply_rc) != KERNELRESULT(TimedOut)) exit_rc = reply_rc;
            break;
        }
        if (R_FAILED(reply_rc) && R_VALUE(reply_rc) != KERNELRESULT(TimedOut)) drop(index);
    }
    while (count != 0) drop(count - 1);
    return exit_rc;
}

} // namespace

extern "C" {

u32 __nx_applet_type = AppletType_None;
u32 __nx_fs_num_sessions = 1;
std::size_t __nx_heap_size = kHeapSize;
extern char* fake_heap_start;
extern char* fake_heap_end;

// The kernel heap-size syscall uses 2 MiB granularity. NRO heap defaults do not apply here.
void __libnx_initheap() {
    fake_heap_start = reinterpret_cast<char*>(inner_heap);
    fake_heap_end = fake_heap_start + __nx_heap_size;
}

void __appInit() {
    init_result = initialize();
    writeBootDiag(BootStage::AppInit, init_result);
}

void __appExit() {
    if (sd_mounted) fsdevUnmountAll();
    if (fs_ready) fsExit();
    if (sm_ready) smExit();
}

} // extern "C"

int main() {
    if (R_FAILED(init_result)) return 1;
    const Result player_rc = player.start();
    writeBootDiag(BootStage::PlayerStart, player_rc);
    if (R_FAILED(player_rc)) return 1;

    PowerMonitor power;
    const Result power_rc = power.start();
    writeBootDiag(BootStage::PowerMonitor, power_rc);
    Handle port = INVALID_HANDLE;
    const auto name = smEncodeName(kServiceName);
    Result rc = smRegisterService(&port, name, false, kMaxSessions);
    writeBootDiag(BootStage::SmRegister, rc);
    if (R_SUCCEEDED(rc)) {
        if (R_SUCCEEDED(power_rc)) writeBootDiag(BootStage::Ready, 0);
        else writeBootDiag(BootStage::PowerMonitor, power_rc);
        rc = serve(port, power);
        const Result unregister_rc = smUnregisterService(name);
        svcCloseHandle(port);
        if (R_SUCCEEDED(rc)) rc = unregister_rc;
        writeBootDiag(BootStage::ServeExit, rc);
    }
    player.shutdown();
    return R_SUCCEEDED(rc) ? 0 : 1;
}
