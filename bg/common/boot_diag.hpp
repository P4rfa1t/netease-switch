#pragma once

namespace ntv::bg {

inline constexpr char kBootDiagPath[] = "sdmc:/switch/netease-switch/bg/last_boot.txt";
enum class BootStage { AppInit, PlayerStart, SmRegister, PowerMonitor, Ready, ServeExit };
inline constexpr const char* kBootStageNames[] = {
    "app_init", "player_start", "sm_register", "power_monitor", "ready", "serve_exit",
};

} // namespace ntv::bg
