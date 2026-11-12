#pragma once

#include <cstddef>

namespace fortico {
namespace services {

struct MqttPublishMessage {
    char topic[96];
    char payload[1024];
    std::size_t length;
};

}  // namespace services
}  // namespace fortico
