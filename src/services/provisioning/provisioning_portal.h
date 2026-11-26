#pragma once

#include <cstddef>
#include <cstdint>

#include <WebServer.h>
#include <WebSocketsServer.h>
#include <ArduinoJson.h>

#include "services/security/provisioning_service.h"

namespace fortico {
namespace services {

class ProvisioningPortal {
public:
    explicit ProvisioningPortal(ProvisioningService& provisioningService);

    bool begin();
    void loop();
    void stop();
    bool completed() const;

private:
    void handleWebSocketEvent(uint8_t clientId, WStype_t type,
                              uint8_t* payload, std::size_t length);
    void handleMessage(uint8_t clientId, uint8_t* payload,
                       std::size_t length);
    void sendAuthenticatedGreeting(uint8_t clientId);
    bool saveConfiguration(JsonDocument& document, char* outResponse,
                           std::size_t outResponseSize);
    void sendResult(uint8_t clientId, const char* response);

    ProvisioningService& _provisioningService;
    WebServer _httpServer;
    WebSocketsServer _webSocketServer;
    uint8_t _activeClient;
    bool _started;
    bool _completed;
};

}  // namespace services
}  // namespace fortico
