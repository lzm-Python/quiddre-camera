// 热点：借 NetworkManager 开，失败不致命
#pragma once

#include <cstdlib>
#include <string>

#include "core/config.h"

namespace qc {

inline bool wifi_ap_start(const Config& c) {
    const std::string cmd = "nmcli device wifi hotspot ifname wlan0 ssid '" + c.ap_ssid +
                            "' password '" + c.ap_pass + "' >/dev/null 2>&1";
    return std::system(cmd.c_str()) == 0;
}

inline void wifi_ap_stop() { std::system("nmcli connection down Hotspot >/dev/null 2>&1"); }

}  // namespace qc
