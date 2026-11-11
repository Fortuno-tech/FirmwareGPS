#include "services/mqtt/mqtt_context.h"

#include <cstring>
#include <Arduino.h>

#include "services/mqtt/mqtt_identity.h"
#include "services/mqtt/mqtt_timestamp.h"

namespace fortico {
namespace services {
namespace {
void warnUnavailableRtcTime(const drivers::RtcDriver& rtc)
{
    static uint32_t lastWarningMs = 0U;
    static drivers::RtcReadStatus lastWarningStatus =
        drivers::RtcReadStatus::NOT_READY;
    const drivers::RtcReadStatus status = rtc.lastReadStatus();
    const uint32_t nowMs = millis();
    if (status != lastWarningStatus || nowMs - lastWarningMs >= 30000U) {
		Serial.printf("[WARN][RTC] timestamp UTC indisponible: %s\n",
					  drivers::RtcDriver::readStatusName(status));
        lastWarningMs = nowMs;
        lastWarningStatus = status;
    }
}
}

bool MqttContext::build(MqttDeviceContext& context,
                        const drivers::RtcDriver& rtc)
{
    std::memset(&context, 0, sizeof(context));
    context.vehicleId = MqttIdentity::vehicleId();
    context.firmware = MqttIdentity::firmwareVersion();
    context.timestampValid = false;
    if (!MqttIdentity::deviceId(context.deviceId, sizeof(context.deviceId))) {
        return false;
    }
    if (!rtc.hasReliableTime()) {
        warnUnavailableRtcTime(rtc);
        return true;
    }
    drivers::RtcDateTime dateTime{};
    if (!rtc.getTrustedDateTime(dateTime)) {
        warnUnavailableRtcTime(rtc);
        return true;
    }
    context.timestampValid = MqttTimestamp::format(
        dateTime, context.timestamp, sizeof(context.timestamp));
    return true;
}

}  // namespace services
}  // namespace fortico
