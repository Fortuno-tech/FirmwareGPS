#include "services/mqtt/mqtt_publish_queue.h"

#include <cstring>

#include "services/mqtt/mqtt_identity.h"
#include "services/mqtt/mqtt_topics.h"

namespace fortico {
namespace services {

MqttPublishQueue::MqttPublishQueue(core::Logger& logger)
    : _logger(logger)
#ifdef ESP32_TARGET
      , _highPriorityQueue(xQueueCreate(HighPriorityLength,
                                         sizeof(MqttPublishMessage)))
      , _normalPriorityQueue(xQueueCreate(NormalPriorityLength,
                                           sizeof(MqttPublishMessage)))
      , _telemetryQueue(xQueueCreate(TelemetryHandoffLength,
                                      sizeof(MqttPublishMessage)))
      , _latestMutex(xSemaphoreCreateMutex())
      , _latestMailbox{}
#endif
{
#ifdef ESP32_TARGET
    if (_latestMutex == nullptr) {
        _logger.error(logging::TAG_MQTT,
                      "[TELEMETRY][LATEST] mailbox mutex allocation failed");
    }
#endif
}

bool MqttPublishQueue::enqueue(const char* topic, const void* payload,
                               std::size_t length, bool highPriority)
{
    if (topic == nullptr || payload == nullptr || topic[0] == '\0' ||
        length == 0U || std::strlen(topic) >= 96U || length > 1024U) {
        _logger.warn(logging::TAG_MQTT,
                     "[PERF][MQTT_QUEUE] DROP invalid message length=%u",
                     static_cast<unsigned int>(length));
        return false;
    }

#ifdef ESP32_TARGET
    MqttPublishMessage message{};
    std::strncpy(message.topic, topic, sizeof(message.topic) - 1U);
    std::memcpy(message.payload, payload, length);
    message.length = length;
    QueueHandle_t queue = highPriority ? _highPriorityQueue : _normalPriorityQueue;
    if (queue == nullptr || xQueueSend(queue, &message, 0U) != pdTRUE) {
        _logger.warn(logging::TAG_MQTT,
                     "[PERF][MQTT_QUEUE] DROP priority=%s",
                     highPriority ? "HIGH" : "NORMAL");
        return false;
    }
    _logger.info(logging::TAG_MQTT,
                 "[PERF][MQTT_QUEUE] enqueue priority=%s length=%u",
                 highPriority ? "HIGH" : "NORMAL",
                 static_cast<unsigned int>(length));
    return true;
#else
    (void)highPriority;
    return false;
#endif
}

bool MqttPublishQueue::receive(MqttPublishMessage& message)
{
#ifdef ESP32_TARGET
    if (_highPriorityQueue != nullptr &&
        xQueueReceive(_highPriorityQueue, &message, 0U) == pdTRUE) {
        return true;
    }
    if (_normalPriorityQueue != nullptr &&
        xQueueReceive(_normalPriorityQueue, &message, 0U) == pdTRUE) {
        return true;
    }
    return false;
#else
    (void)message;
    return false;
#endif
}

bool MqttPublishQueue::enqueueTelemetry(const char* topic, const void* payload,
                                        std::size_t length)
{
    if (topic == nullptr || payload == nullptr || topic[0] == '\0' ||
        std::strlen(topic) >= 96U || length == 0U || length > 1024U) {
        _logger.warn(logging::TAG_MQTT,
                     "[TELEMETRY][HANDOFF] reject invalid message length=%u",
                     static_cast<unsigned int>(length));
        return false;
    }

#ifdef ESP32_TARGET
    MqttPublishMessage message{};
    std::memcpy(message.topic, topic, std::strlen(topic) + 1U);
    std::memcpy(message.payload, payload, length);
    message.length = length;
    if (_telemetryQueue == nullptr ||
        xQueueSend(_telemetryQueue, &message, 0U) != pdTRUE) {
        _logger.warn(logging::TAG_MQTT,
                     "[TELEMETRY][HANDOFF] rejected full queue topic=%s",
                     topic);
        return false;
    }
    return true;
#else
    _logger.warn(logging::TAG_MQTT,
                 "[TELEMETRY][HANDOFF] unavailable outside ESP32 target");
    return false;
#endif
}

bool MqttPublishQueue::receiveTelemetry(MqttPublishMessage& message)
{
#ifdef ESP32_TARGET
    return _telemetryQueue != nullptr &&
           xQueueReceive(_telemetryQueue, &message, 0U) == pdTRUE;
#else
    (void)message;
    return false;
#endif
}

bool MqttPublishQueue::enqueueLatestTelemetry(const char* topic,
                                              const void* payload,
                                              std::size_t length)
{
#ifdef ESP32_TARGET
    if (_latestMutex == nullptr ||
        xSemaphoreTake(_latestMutex, portMAX_DELAY) != pdTRUE) {
        _logger.error(logging::TAG_MQTT,
                      "[TELEMETRY][LATEST] mailbox lock failed topic=%s",
                      topic);
        return false;
    }

    const bool stored = _latestMailbox.store(topic, payload, length);
    (void)xSemaphoreGive(_latestMutex);
    if (!stored) {
        _logger.warn(logging::TAG_MQTT,
                     "[TELEMETRY][LATEST] reject invalid or unsupported message");
    }
    return stored;
#else
    (void)topic;
    (void)payload;
    (void)length;
    _logger.warn(logging::TAG_MQTT,
                 "[TELEMETRY][LATEST] unavailable outside ESP32 target");
    return false;
#endif
}

bool MqttPublishQueue::peekLatestTelemetry(MqttPublishMessage& message,
                                           uint32_t& generation)
{
#ifdef ESP32_TARGET
    if (_latestMutex == nullptr ||
        xSemaphoreTake(_latestMutex, portMAX_DELAY) != pdTRUE) {
        _logger.error(logging::TAG_MQTT,
                      "[TELEMETRY][LATEST] mailbox lock failed while reading");
        return false;
    }

    const bool found = _latestMailbox.peek(message, generation);
    (void)xSemaphoreGive(_latestMutex);
    return found;
#else
    (void)message;
    (void)generation;
    return false;
#endif
}

bool MqttPublishQueue::acknowledgeLatestTelemetry(const char* topic,
                                                   uint32_t generation)
{
#ifdef ESP32_TARGET
    if (_latestMutex == nullptr ||
        xSemaphoreTake(_latestMutex, portMAX_DELAY) != pdTRUE) {
        _logger.error(logging::TAG_MQTT,
                      "[TELEMETRY][LATEST] mailbox lock failed while acknowledging topic=%s",
                      topic == nullptr ? "(null)" : topic);
        return false;
    }

    const bool acknowledged = _latestMailbox.acknowledge(topic, generation);
    (void)xSemaphoreGive(_latestMutex);
    return acknowledged;
#else
    (void)topic;
    (void)generation;
    return false;
#endif
}

bool MqttPublishQueue::hasLatestTelemetry(const char* channel)
{
#ifdef ESP32_TARGET
    if (_latestMutex == nullptr ||
        xSemaphoreTake(_latestMutex, portMAX_DELAY) != pdTRUE) {
        _logger.error(logging::TAG_MQTT,
                      "[TELEMETRY][LATEST] mailbox lock failed while checking channel=%s",
                      channel == nullptr ? "(null)" : channel);
        return true;
    }

    char topic[96]{};
    const bool validTopic = MqttTopics::build(
        MqttIdentity::vehicleId(), channel, topic, sizeof(topic));
    const bool pending = validTopic && _latestMailbox.hasPending(topic);
    (void)xSemaphoreGive(_latestMutex);
    return pending;
#else
    (void)channel;
    return false;
#endif
}

}  // namespace services
}  // namespace fortico
