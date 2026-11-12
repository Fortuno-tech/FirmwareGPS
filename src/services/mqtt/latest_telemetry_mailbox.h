#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "services/mqtt/mqtt_publish_message.h"

namespace fortico {
namespace services {

class LatestTelemetryMailbox final {
public:
    bool store(const char* topic, const void* payload, std::size_t length)
    {
        const int index = slotIndex(topic);
        if (index < 0 || payload == nullptr || topic[0] == '\0' ||
            std::strlen(topic) >= sizeof(MqttPublishMessage::topic) ||
            length == 0U || length > sizeof(MqttPublishMessage::payload)) {
            return false;
        }

        Slot& slot = _slots[index];
        MqttPublishMessage message{};
        std::strncpy(message.topic, topic, sizeof(message.topic) - 1U);
        std::memcpy(message.payload, payload, length);
        message.length = length;
        slot.message = message;
        ++slot.generation;
        if (slot.generation == 0U) ++slot.generation;
        slot.valid = true;
        return true;
    }

    bool peek(MqttPublishMessage& message, uint32_t& generation)
    {
        for (std::size_t offset = 0U; offset < 2U; ++offset) {
            const std::size_t index = (_nextSlot + offset) % 2U;
            const Slot& slot = _slots[index];
            if (!slot.valid) continue;
            message = slot.message;
            generation = slot.generation;
            _nextSlot = (index + 1U) % 2U;
            return true;
        }
        return false;
    }

    bool acknowledge(const char* topic, uint32_t generation)
    {
        const int index = slotIndex(topic);
        if (index < 0) return false;

        Slot& slot = _slots[index];
        const bool acknowledged =
            slot.valid && slot.generation == generation &&
            std::strcmp(slot.message.topic, topic) == 0;
        if (acknowledged) {
            slot.valid = false;
            slot.message = MqttPublishMessage{};
        }
        return acknowledged;
    }

    bool hasPending(const char* topic) const
    {
        const int index = slotIndex(topic);
        return index >= 0 && _slots[index].valid;
    }

private:
    struct Slot {
        MqttPublishMessage message{};
        uint32_t generation = 0U;
        bool valid = false;
    };

    static int slotIndex(const char* topic)
    {
        if (topic == nullptr) return -1;
        const std::size_t topicLength = std::strlen(topic);
        constexpr char fuelSuffix[] = "/fuel";
        constexpr char batterySuffix[] = "/battery";
        constexpr std::size_t fuelSuffixLength = sizeof(fuelSuffix) - 1U;
        constexpr std::size_t batterySuffixLength = sizeof(batterySuffix) - 1U;

        if (topicLength >= fuelSuffixLength &&
            std::strcmp(topic + topicLength - fuelSuffixLength,
                        fuelSuffix) == 0) {
            return 0;
        }
        if (topicLength >= batterySuffixLength &&
            std::strcmp(topic + topicLength - batterySuffixLength,
                        batterySuffix) == 0) {
            return 1;
        }
        return -1;
    }

    Slot _slots[2]{};
    std::size_t _nextSlot = 0U;
};

}  // namespace services
}  // namespace fortico
