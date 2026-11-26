#pragma once

#include <cstddef>
#include <cstring>

#if defined(__has_include)
#if __has_include("config/provisioning_secrets.h")
#include "config/provisioning_secrets.h"
#endif
#endif

#ifndef FORTICO_PROVISIONING_AP_SSID
#define FORTICO_PROVISIONING_AP_SSID ""
#endif

#ifndef FORTICO_PROVISIONING_AP_PASSWORD
#define FORTICO_PROVISIONING_AP_PASSWORD ""
#endif

#ifndef FORTICO_PROVISIONING_ROOT_KEY_HEX
#define FORTICO_PROVISIONING_ROOT_KEY_HEX ""
#endif

#ifndef FORTICO_PROVISIONING_OTA_PUBKEY_HEX
#define FORTICO_PROVISIONING_OTA_PUBKEY_HEX ""
#endif

namespace fortico {
namespace provisioning {

constexpr const char* SETUP_AP_SSID = FORTICO_PROVISIONING_AP_SSID;
constexpr const char* SETUP_AP_PASSWORD = FORTICO_PROVISIONING_AP_PASSWORD;
constexpr const char* DEFAULT_ROOT_KEY_HEX = FORTICO_PROVISIONING_ROOT_KEY_HEX;
constexpr const char* DEFAULT_OTA_PUBKEY_HEX = FORTICO_PROVISIONING_OTA_PUBKEY_HEX;
constexpr std::size_t MAX_SETUP_AP_CLIENTS = 1U;

inline bool setupAccessPointConfigured()
{
    const std::size_t ssidLength = sizeof(FORTICO_PROVISIONING_AP_SSID) - 1U;
    const std::size_t passwordLength =
        sizeof(FORTICO_PROVISIONING_AP_PASSWORD) - 1U;
    return ssidLength > 0U && ssidLength <= 32U &&
        passwordLength >= 8U && passwordLength <= 63U &&
        std::strcmp(SETUP_AP_SSID, "REPLACE_WITH_PRIVATE_SSID") != 0 &&
        SETUP_AP_PASSWORD[0] != '\0' &&
        std::strcmp(SETUP_AP_PASSWORD,
                    "REPLACE_WITH_PRIVATE_PASSWORD") != 0;
}

}  // namespace provisioning
}  // namespace fortico
