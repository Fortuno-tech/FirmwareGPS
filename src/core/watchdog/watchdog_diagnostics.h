#pragma once

#include <cstdint>

namespace fortico {
namespace core {
namespace watchdog_diagnostics {

enum LoggerStep : uint32_t {
	LOGGER_IDLE = 0U,
	LOGGER_FORMATTING = 1U,
	LOGGER_SERIAL_WRITE = 2U,
	LOGGER_SD_WRITE = 3U,
};

enum ConnectivityStep : uint32_t {
	CONNECTIVITY_IDLE = 0U,
	CONNECTIVITY_MODEM_START = 1U,
	CONNECTIVITY_DIAGNOSTICS = 2U,
	CONNECTIVITY_GNSS = 3U,
	CONNECTIVITY_NETWORK = 4U,
	CONNECTIVITY_MQTT = 5U,
	CONNECTIVITY_RTC_SYNC = 6U,
};

enum MqttPublishStep : uint32_t {
	MQTT_PUBLISH_IDLE = 0U,
	MQTT_POLL_INCOMING = 1U,
	MQTT_OUTBOX_BEGIN = 2U,
	MQTT_OUTBOX_ENQUEUE = 3U,
	MQTT_OUTBOX_REPLAY = 4U,
	MQTT_PUBLISH_GENERAL = 5U,
};

enum SchedulerStep : uint32_t {
	SCHEDULER_IDLE = 0U,
	SCHEDULER_CALLBACK = 1U,
};

}  // namespace watchdog_diagnostics
}  // namespace core
}  // namespace fortico

extern "C" {
extern volatile uint32_t forticoLoggerBreadcrumb;
extern volatile uint32_t forticoConnectivityBreadcrumb;
extern volatile uint32_t forticoMqttPublishBreadcrumb;
extern volatile uint32_t forticoSchedulerBreadcrumb;
}
