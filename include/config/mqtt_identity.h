#pragma once

#include <cstddef>

namespace fortico {
namespace mqtt_identity {

// Default vehicle assignment and ESP32 identity format used during provisioning.
constexpr const char* VEHICLE_ID = "vehicle";
constexpr std::size_t VEHICLE_ID_MAX_LENGTH = 31U;
constexpr const char* DEVICE_ID_PREFIX = "ESP32_";

}  // namespace mqtt_identity
}  // namespace fortico