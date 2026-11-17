#pragma once

#include <cstddef>

namespace fortico {
namespace topics {

constexpr const char* TELEMETRY = "fleet/%s/telemetry";
constexpr const char* AUTH = "fleet/%s/rfid";
constexpr const char* ALERT = "fleet/%s/alarm";
constexpr const char* STATUS = "fleet/%s/status";
constexpr const char* CMD = "fleet/%s/cmd";
constexpr const char* OTA = "fleet/%s/ota";
constexpr const char* LWT = "fleet/%s/lwt";
constexpr const char* GPS = "fleet/%s/gps";
constexpr const char* FUEL = "fleet/%s/fuel";
constexpr const char* BATTERY = "fleet/%s/battery";
constexpr const char* ENGINE = "fleet/%s/engine";
constexpr const char* BLACKBOX = "fleet/%s/blackbox";
constexpr const char* CMD_ACK = "fleet/%s/cmd/ack";

}  // namespace topics
}  // namespace fortico

namespace fortico {
namespace services {

class MqttTopics final {
public:
    static bool build(const char* vehicleId, const char* channel,
                      char* output, std::size_t outputSize);

    static constexpr const char* TELEMETRY = "telemetry";
    static constexpr const char* GPS = "gps";
    static constexpr const char* FUEL = "fuel";
    static constexpr const char* BATTERY = "battery";
    static constexpr const char* RFID = "rfid";
    static constexpr const char* ENGINE = "engine";
    static constexpr const char* ALARM = "alarm";
    static constexpr const char* STATUS = "status";
    static constexpr const char* BLACKBOX = "blackbox";
    static constexpr const char* CMD = "cmd";
    static constexpr const char* CMD_ACK = "cmd/ack";
    static constexpr const char* LWT = "lwt";
};

}  // namespace services
}  // namespace fortico
