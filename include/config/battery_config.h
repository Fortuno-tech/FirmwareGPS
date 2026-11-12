#pragma once

#include <cstdint>

namespace fortico {
namespace hardware {

constexpr float BATTERY_3S_FULL_VOLTAGE = 12.6F;
constexpr float BATTERY_3S_EMPTY_ESTIMATE_VOLTAGE = 10.5F;
constexpr float BATTERY_3S_LOW_VOLTAGE = 11.4F;
constexpr float BATTERY_3S_LOW_RECOVERY_VOLTAGE = 11.7F;
constexpr float BATTERY_3S_CRITICAL_VOLTAGE = 10.5F;
constexpr float BATTERY_3S_CRITICAL_RECOVERY_VOLTAGE = 10.8F;
constexpr float BATTERY_3S_MIN_VALID_VOLTAGE = 8.0F;
constexpr float BATTERY_3S_MAX_VALID_VOLTAGE = 13.2F;
constexpr uint32_t BATTERY_SAMPLE_INTERVAL_MS = 1000U;
constexpr uint8_t BATTERY_LOW_CONFIRM_SAMPLES = 3U;
constexpr uint8_t BATTERY_CRITICAL_CONFIRM_SAMPLES = 2U;
constexpr uint8_t BATTERY_RECOVERY_CONFIRM_SAMPLES = 3U;

}  // namespace hardware
}  // namespace fortico
