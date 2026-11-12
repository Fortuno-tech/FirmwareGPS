#pragma once

#include <cstddef>
#include <cstdint>

#include "core/logger/logger.h"
#include "services/mqtt/latest_telemetry_mailbox.h"
#include "services/mqtt/mqtt_publish_message.h"
#include "services/mqtt/telemetry_handoff.h"

#ifdef ESP32_TARGET
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#endif

namespace fortico {
namespace services {

class MqttPublishQueue final : public ITelemetryHandoff {
public:
    static constexpr std::size_t HighPriorityLength = 4U;
    static constexpr std::size_t NormalPriorityLength = 4U;
    static constexpr std::size_t TelemetryHandoffLength = 4U;

    explicit MqttPublishQueue(core::Logger& logger);

    bool enqueue(const char* topic, const void* payload, std::size_t length,
                 bool highPriority);
    bool receive(MqttPublishMessage& message);
    bool enqueueTelemetry(const char* topic, const void* payload,
                          std::size_t length) override;
    bool receiveTelemetry(MqttPublishMessage& message);
    bool enqueueLatestTelemetry(const char* topic, const void* payload,
                                std::size_t length) override;
    bool peekLatestTelemetry(MqttPublishMessage& message,
                             uint32_t& generation);
    bool acknowledgeLatestTelemetry(const char* topic, uint32_t generation);
    bool hasLatestTelemetry(const char* channel);

private:
    struct LatestTelemetrySlot {
        MqttPublishMessage message;
        uint32_t generation;
        bool valid;
    };

    core::Logger& _logger;
#ifdef ESP32_TARGET
    QueueHandle_t _highPriorityQueue;
    QueueHandle_t _normalPriorityQueue;
    QueueHandle_t _telemetryQueue;
    SemaphoreHandle_t _latestMutex;
    LatestTelemetryMailbox _latestMailbox;
#endif
};

}  // namespace services
}  // namespace fortico
