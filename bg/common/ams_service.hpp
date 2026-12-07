#pragma once

#ifdef __SWITCH__
#include <switch.h>

namespace ntv::bg {

inline constexpr u32 kAtmosphereHasService = 65100;

struct ServiceProbe {
    Result rc;
    bool present;
};

inline ServiceProbe probeAtmosphereService(const char* service_name) {
    const auto name = smEncodeName(service_name);
    bool present = false;
    const Result rc = hosversionAtLeast(12, 0, 0)
        ? tipcDispatchInOut(smGetServiceSessionTipc(), kAtmosphereHasService, name, present)
        : serviceDispatchInOut(smGetServiceSession(), kAtmosphereHasService, name, present);
    return {rc, present};
}

} // namespace ntv::bg
#endif
