#include "core/power/critical_sleep.h"

#include <cstdint>

#ifdef ESP32_TARGET
#include <esp_sleep.h>
#include <esp_attr.h>
#endif

namespace fortico {
namespace core {
namespace {

constexpr uint32_t kCriticalSleepMarker = 0xBA773A11U;

#ifdef ESP32_TARGET
constexpr uint64_t kCriticalSleepIntervalUs = 60ULL * 60ULL * 1000000ULL;
RTC_DATA_ATTR uint32_t g_criticalSleepMarker = 0U;
#endif

}  // namespace

bool CriticalSleep::armHourlyWake()
{
#ifdef ESP32_TARGET
	if (esp_sleep_enable_timer_wakeup(kCriticalSleepIntervalUs) != ESP_OK) {
		return false;
	}
	g_criticalSleepMarker = kCriticalSleepMarker;
	return true;
#else
	return false;
#endif
}

void CriticalSleep::enterDeepSleep()
{
#ifdef ESP32_TARGET
	esp_deep_sleep_start();
#endif
}

bool CriticalSleep::isHourlyWake()
{
#ifdef ESP32_TARGET
	return g_criticalSleepMarker == kCriticalSleepMarker &&
		esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
#else
	return false;
#endif
}

void CriticalSleep::clearHourlyWake()
{
#ifdef ESP32_TARGET
	g_criticalSleepMarker = 0U;
#endif
}

}  // namespace core
}  // namespace fortico
