#include "services/mqtt/mqtt_identity.h"

#include <Arduino.h>
#include <cstdio>

#include "config/project_config.h"
#include <esp_mac.h>

namespace fortico {
namespace services {

bool MqttIdentity::deviceId(char* output, std::size_t outputSize)
{
    if (output == nullptr || outputSize == 0U) return false;
    DeviceIdStorage& storage = deviceIdStorage();
    if (storage.configured) {
        const std::size_t length = std::strlen(storage.value);
        if (length + 1U > outputSize) return false;
        std::memcpy(output, storage.value, length + 1U);
        return true;
    }
    return factoryDeviceId(output, outputSize);
}

bool MqttIdentity::factoryDeviceId(char* output, std::size_t outputSize)
{
    if (output == nullptr || outputSize < 19U) return false;
    uint8_t mac[6]{};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) return false;
    const int written = std::snprintf(
        output, outputSize, "ESP32_%02X%02X%02X%02X%02X%02X",
        mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return written > 0 && static_cast<std::size_t>(written) < outputSize;
}

const char* MqttIdentity::firmwareVersion()
{
    return project::FIRMWARE_VERSION;
}

}  // namespace services
}  // namespace fortico
