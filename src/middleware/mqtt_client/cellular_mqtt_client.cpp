#include "middleware/mqtt_client/cellular_mqtt_client.h"

#include <cstdio>
#include <cstring>

#include "config/sim7600_mqtt_config.h"
#include "config/hardware_config.h"
#include "config/logging_config.h"
#include "services/mqtt/mqtt_identity.h"
#include "services/mqtt/mqtt_topics.h"
#include "utils/timer_utils.h"

namespace {

bool isAtSafeString(const char* value)
{
    return value != nullptr && value[0] != '\0' &&
           std::strchr(value, '"') == nullptr &&
           std::strchr(value, '\r') == nullptr &&
           std::strchr(value, '\n') == nullptr;
}

class ModemTransactionGuard final {
public:
    explicit ModemTransactionGuard(fortico::drivers::Sim7600Driver& modem,
                                   uint32_t timeoutMs =
                                       fortico::hardware::SIM7600_UART_MUTEX_TIMEOUT_MS)
        : _modem(modem), _locked(_modem.lockTransaction(timeoutMs)) {}

    ~ModemTransactionGuard() { if (_locked) _modem.unlockTransaction(); }

    bool locked() const { return _locked; }
    void unlock()
    {
        if (_locked) {
            _modem.unlockTransaction();
            _locked = false;
        }
    }

private:
    fortico::drivers::Sim7600Driver& _modem;
    bool _locked;
};

}  // namespace

namespace fortico {
namespace middleware {

CellularMqttClient::CellularMqttClient(drivers::Sim7600Driver& modem,
                                       core::Logger& logger)
    : _modem(modem), _logger(logger), _credentials{}, _credentialsSet(false),
            _connected(false), _serviceStarted(false), _clientAcquired(false),
            _subscribed(false) {}

bool CellularMqttClient::setCredentials(
    const types::MqttCredentials& credentials)
{
    ModemTransactionGuard transaction(_modem);
    if (!transaction.locked()) return false;
    if (!isAtSafeString(credentials.clientId) ||
        !isAtSafeString(credentials.username) ||
        !isAtSafeString(credentials.password)) return false;
    _credentials = credentials;
    _credentialsSet = true;
    return true;
}

bool CellularMqttClient::connect(const char* host, uint16_t port)
{
    ModemTransactionGuard transaction(_modem);
    if (!transaction.locked()) return false;
    if (!_credentialsSet || !isAtSafeString(host) || !_modem.isHealthy()) return false;
    if (std::strlen(host) > 96U || std::strlen(_credentials.clientId) > 63U ||
        std::strlen(_credentials.username) > 63U ||
        std::strlen(_credentials.password) > 95U) return false;

    _connected.store(false, std::memory_order_release);
    _subscribed = false;

    char response[512]{};
    char command[384]{};

    // Reinitialiser proprement la pile MQTT SIM7600 au cas ou un redemarrage a chaud a eu lieu
    resetModemMqttStack();

    _logger.info(logging::TAG_MQTT, "verification certificat CA SIM7600");
    if (!_modem.hasCertificate(modem_mqtt::Commands::MQTT_CA_CERTIFICATE_FILE)) {
        _logger.error(logging::TAG_MQTT,
                      "certificat CA absent du SIM7600: %s",
                      modem_mqtt::Commands::MQTT_CA_CERTIFICATE_FILE);
        return false;
    }

    _logger.info(logging::TAG_MQTT, "configuration TLS 1.2 et validation CA");
    const int caCommandLength = std::snprintf(
        command, sizeof(command), modem_mqtt::Commands::CONFIGURE_TLS_CA,
        modem_mqtt::Commands::MQTT_CA_CERTIFICATE_FILE);
    if (caCommandLength < 0 ||
        static_cast<std::size_t>(caCommandLength) >= sizeof(command)) {
        _logger.error(logging::TAG_MQTT, "commande CSSLCFG cacert trop longue");
        return false;
    }
    if (!_modem.sendCommand(modem_mqtt::Commands::CONFIGURE_TLS_VERSION,
                            response, sizeof(response), 3000U)) {
        _logger.error(logging::TAG_MQTT, "CSSLCFG sslversion echoue");
        return false;
    }
    if (!_modem.sendCommand(modem_mqtt::Commands::CONFIGURE_TLS_AUTH_MODE,
                            response, sizeof(response), 3000U)) {
        _logger.error(logging::TAG_MQTT, "CSSLCFG authmode echoue");
        return false;
    }
    if (!_modem.sendCommand(modem_mqtt::Commands::CONFIGURE_TLS_IGNORE_LOCAL_TIME,
                            response, sizeof(response), 3000U)) {
        _logger.error(logging::TAG_MQTT, "CSSLCFG ignorelocaltime echoue");
        return false;
    }
    if (!_modem.sendCommand(modem_mqtt::Commands::CONFIGURE_TLS_SNI,
                            response, sizeof(response), 3000U)) {
        _logger.error(logging::TAG_MQTT, "CSSLCFG enableSNI echoue");
        return false;
    }
    if (!_modem.sendCommand(command, response, sizeof(response), 3000U)) {
        _logger.error(logging::TAG_MQTT, "CSSLCFG cacert echoue");
        return false;
    }

    for (uint8_t attempt = 0U; attempt < 2U; ++attempt) {
        _logger.info(logging::TAG_MQTT, "demarrage service MQTT");
        if (!_modem.sendMqttCommand(modem_mqtt::Commands::START, "+CMQTTSTART: 0",
                                    response, sizeof(response), 15000U)) {
            // Le code 23 signifie que le service MQTT est deja actif sur le SIM7600
            if (std::strstr(response, "+CMQTTSTART: 23") != nullptr) {
                _logger.info(logging::TAG_MQTT, "service MQTT deja actif (+CMQTTSTART: 23)");
                _serviceStarted = true;
            } else {
                logMqttFailure("CMQTTSTART", response, "+CMQTTSTART:");
                return false;
            }
        } else {
            _serviceStarted = true;
        }

        _logger.info(logging::TAG_MQTT, "acquisition client MQTT/TLS");
        const int acquireCommandLength = std::snprintf(
            command, sizeof(command), modem_mqtt::Commands::ACQUIRE_CLIENT,
            _credentials.clientId);
        if (acquireCommandLength < 0 ||
            static_cast<std::size_t>(acquireCommandLength) >= sizeof(command)) {
            _logger.error(logging::TAG_MQTT, "commande CMQTTACCQ trop longue");
            releaseResources();
            return false;
        }
        if (!_modem.sendCommand(command, response, sizeof(response), 5000U)) {
            // Si le client est deja alloue (+CMQTTACCQ: 0,19), il est deja disponible
            if (std::strstr(response, "+CMQTTACCQ: 0,19") != nullptr) {
                _logger.info(logging::TAG_MQTT, "client MQTT deja alloue (+CMQTTACCQ: 0,19)");
                _clientAcquired = true;
            } else {
                _logger.error(logging::TAG_MQTT, "CMQTTACCQ echoue: %s", response);
                releaseResources();
                return false;
            }
        } else {
            _clientAcquired = true;
        }

        _logger.info(logging::TAG_MQTT, "association contexte TLS MQTT");
        if (!_modem.sendCommand(modem_mqtt::Commands::ASSIGN_TLS_CONTEXT, response,
                                sizeof(response), 5000U)) {
            _logger.error(logging::TAG_MQTT, "CMQTTSSLCFG echoue");
            releaseResources();
            return false;
        }

        _logger.info(logging::TAG_MQTT, "connexion broker MQTT/TLS: %s:%u", host,
                     static_cast<unsigned int>(port));
        const int connectCommandLength = std::snprintf(
            command, sizeof(command), modem_mqtt::Commands::CONNECT, host,
            static_cast<unsigned int>(port), modem_mqtt::Commands::KEEPALIVE_SECONDS,
            _credentials.username, _credentials.password);
        if (connectCommandLength < 0 ||
            static_cast<std::size_t>(connectCommandLength) >= sizeof(command)) {
            _logger.error(logging::TAG_MQTT, "commande CMQTTCONNECT trop longue");
            releaseResources();
            return false;
        }
        const bool connected = _modem.sendMqttCommand(
            command, "+CMQTTCONNECT: 0,0", response, sizeof(response), 60000U);
        if (connected) {
            break;
        }
        logMqttFailure("CMQTTCONNECT", response, "+CMQTTCONNECT:");
        if (attempt == 0U &&
            std::strstr(response, "+CMQTTCONNECT: 0,13") != nullptr) {
            _logger.warn(logging::TAG_MQTT,
                         "session MQTT residuelle (+CMQTTCONNECT: 0,13); reset pile MQTT SIM7600 et nouvelle tentative");
            resetModemMqttStack();
            _connected.store(false, std::memory_order_release);
            _subscribed = false;
            _clientAcquired = false;
            _serviceStarted = false;
            continue;
        }
        releaseResources();
        return false;
    }
    _logger.info(logging::TAG_MQTT, "connexion MQTT/TLS etablie");
    if (!subscribeCommands()) {
        _logger.error(logging::TAG_MQTT, "[MQTT][SUB] subscribe failed");
        _connected.store(false, std::memory_order_release);
        return false;
    }
    transaction.unlock();
    _connected.store(true, std::memory_order_release);
    return _connected.load(std::memory_order_acquire);
}

bool CellularMqttClient::subscribeCommands()
{
    ModemTransactionGuard transaction(_modem);
    if (!transaction.locked()) return false;
    char topic[96]{};
    char command[96]{};
    char response[256]{};
    if (!services::MqttTopics::build(services::MqttIdentity::deviceId(),
                                            services::MqttTopics::CMD, topic, sizeof(topic))) return false;
    const std::size_t length = std::strlen(topic);
    const unsigned int qos = 1U;
    std::snprintf(command, sizeof(command), modem_mqtt::Commands::SET_SUBSCRIBE_TOPIC,
                  static_cast<unsigned int>(length));
    _logger.info(logging::TAG_MQTT,
                 "[MQTT][SUB] topic='%s' len=%u qos=%u",
                 topic, static_cast<unsigned int>(length), qos);
    _logger.info(logging::TAG_MQTT,
                 "[MQTT][SUB] CMQTTSUBTOPIC command=%s",
                 command);
    response[0] = '\0';
    if (!_modem.beginMqttInput(command, response, sizeof(response), 2000U)) {
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][SUB] CMQTTSUBTOPIC prompt failed response=%s",
                      response);
        return false;
    }
    _logger.info(logging::TAG_MQTT, "[MQTT][SUB] prompt received");
    if (!_modem.writeRaw(reinterpret_cast<const uint8_t*>(topic), length,
                         response, sizeof(response), 2000U)) {
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][SUB] topic write failed response=%s",
                      response);
        return false;
    }
    _logger.info(logging::TAG_MQTT,
                 "[MQTT][SUB] topic accepted len=%u",
                 static_cast<unsigned int>(length));
    std::snprintf(command, sizeof(command), modem_mqtt::Commands::SUBSCRIBE);
    _logger.info(logging::TAG_MQTT,
                 "[MQTT][SUB] CMQTTSUB command=%s",
                 command);
    const bool success = _modem.sendMqttCommand(command, "+CMQTTSUB: 0,0",
                                                response, sizeof(response), 10000U);
    if (!success) {
        const char* cmqttsub = std::strstr(response, "+CMQTTSUB:");
        if (cmqttsub != nullptr) {
            unsigned int client = 0U;
            unsigned int err = 0U;
            if (std::sscanf(cmqttsub, "+CMQTTSUB: %u,%u", &client, &err) == 2) {
                _logger.error(logging::TAG_MQTT,
                              "[MQTT][SUB] CMQTTSUB failed client=%u err=%u",
                              client, err);
            }
        }
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][SUB] CMQTTSUB failed response=%s",
                      response);
        return false;
    }
    const char* cmqttsub = std::strstr(response, "+CMQTTSUB:");
    if (cmqttsub != nullptr) {
        unsigned int client = 0U;
        unsigned int err = 0U;
        if (std::sscanf(cmqttsub, "+CMQTTSUB: %u,%u", &client, &err) == 2) {
            _logger.info(logging::TAG_MQTT,
                         "[MQTT][SUB] CMQTTSUB result client=%u err=%u",
                         client, err);
            if (err != 0U) {
                return false;
            }
        }
    }
    _subscribed = true;
    _logger.info(logging::TAG_MQTT, "[MQTT][SUB] success");
    return true;
}

bool CellularMqttClient::pollIncoming(drivers::MqttIncomingMessage& message)
{
    if (!_connected.load(std::memory_order_acquire)) return false;
    ModemTransactionGuard transaction(_modem, 0U);
    if (!transaction.locked()) return false;
    if (_modem.takeMqttConnectionLost()) {
        _connected.store(false, std::memory_order_release);
        _subscribed = false;
        _logger.warn(logging::TAG_MQTT,
                     "[MQTT][SUB] subscription invalidated by modem disconnect");
    }
    return _connected.load(std::memory_order_acquire) && _subscribed &&
           _modem.pollMqttIncoming(message);
}

bool CellularMqttClient::publish(const char* topic, const void* payload,
                                 std::size_t length)
{
    const uint64_t publishStartMs = utils::Timer::millis();
    if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
        _logger.debug(logging::TAG_MQTT, "[PERF][MQTT_MODEM] publish START t=%llu",
                      static_cast<unsigned long long>(publishStartMs));
    }
    if (topic == nullptr || payload == nullptr || length == 0U) {
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][ERROR] publish failed step=VALIDATION connected=%s",
                      _connected.load(std::memory_order_acquire) ? "true" : "false");
        return false;
    }
    if (!_connected.load(std::memory_order_acquire)) {
        _logger.debug(logging::TAG_MQTT,
                      "[MQTT][PUBLISH] deferred until MQTT connection and subscription are ready");
        return false;
    }
    ModemTransactionGuard transaction(_modem);
    if (!transaction.locked()) {
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][ERROR] publish failed step=MUTEX response=lock timeout");
        return false;
    }
    if (!_connected.load(std::memory_order_acquire) || !_subscribed ||
        !_modem.isHealthy()) {
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][ERROR] publish failed step=VALIDATION ready=%s modemHealthy=%s",
                      _connected.load(std::memory_order_acquire) ? "true" : "false",
                      _modem.isHealthy() ? "true" : "false");
        return false;
    }
    const std::size_t topicLength = std::strlen(topic);
    if (topicLength == 0U || topicLength > 1024U || length > 10240U) {
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][ERROR] publish failed step=VALIDATION topicLength=%u payloadLength=%u",
                      static_cast<unsigned int>(topicLength),
                      static_cast<unsigned int>(length));
        return false;
    }
    char response[128]{};
    char command[64]{};
    std::snprintf(command, sizeof(command),
                  modem_mqtt::Commands::SET_TOPIC_LENGTH,
                  static_cast<unsigned int>(topicLength));
    if (logging::ENABLE_MQTT_AT_TRACE_LOGS) {
        _logger.debug(logging::TAG_MQTT, "[MQTT][AT] CMQTTTOPIC START");
    }
    if (!_modem.beginMqttInput(command, response, sizeof(response), 2000U)) {
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][ERROR] publish failed step=CMQTTTOPIC response=%s", response);
        invalidateConnection("CMQTTTOPIC");
        return false;
    }
    if (logging::ENABLE_MQTT_AT_TRACE_LOGS) {
        _logger.debug(logging::TAG_MQTT, "[MQTT][AT] CMQTTTOPIC complete");
        _logger.debug(logging::TAG_MQTT, "[MQTT][AT] topic write length=%u",
                      static_cast<unsigned int>(topicLength));
    }
    if (!_modem.writeRaw(reinterpret_cast<const uint8_t*>(topic),
                         topicLength, response, sizeof(response), 2000U)) {
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][ERROR] publish failed step=TOPIC_WRITE response=%s", response);
        invalidateConnection("TOPIC_WRITE");
        return false;
    }
    if (logging::ENABLE_MQTT_AT_TRACE_LOGS) {
        _logger.debug(logging::TAG_MQTT, "[MQTT][AT] topic write complete");
    }
    std::snprintf(command, sizeof(command),
                  modem_mqtt::Commands::SET_PAYLOAD_LENGTH,
                  static_cast<unsigned int>(length));
    if (logging::ENABLE_MQTT_AT_TRACE_LOGS) {
        _logger.debug(logging::TAG_MQTT, "[MQTT][AT] CMQTTPAYLOAD START");
    }
    if (!_modem.beginMqttInput(command, response, sizeof(response), 2000U)) {
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][ERROR] publish failed step=CMQTTPAYLOAD response=%s", response);
        invalidateConnection("CMQTTPAYLOAD");
        return false;
    }
    if (logging::ENABLE_MQTT_AT_TRACE_LOGS) {
        _logger.debug(logging::TAG_MQTT, "[MQTT][AT] CMQTTPAYLOAD prompt received");
    }
    if (!_modem.writeRaw(static_cast<const uint8_t*>(payload), length,
                         response, sizeof(response), 5000U)) {
        _logger.error(logging::TAG_MQTT,
                      "[MQTT][ERROR] publish failed step=PAYLOAD_WRITE length=%u",
                      static_cast<unsigned int>(length));
        invalidateConnection("PAYLOAD_WRITE");
        return false;
    }
    if (logging::ENABLE_MQTT_AT_TRACE_LOGS) {
        _logger.debug(logging::TAG_MQTT, "[MQTT][AT] payload write complete length=%u",
                      static_cast<unsigned int>(length));
    }
    std::snprintf(command, sizeof(command), modem_mqtt::Commands::PUBLISH,
                  modem_mqtt::Commands::PUBLISH_QOS,
                  modem_mqtt::Commands::PUBLISH_TIMEOUT_SECONDS);
    if (logging::ENABLE_MQTT_AT_TRACE_LOGS) {
        _logger.debug(logging::TAG_MQTT, "[MQTT][AT] CMQTTPUB START");
    }
    const bool published = _modem.sendMqttCommand(command, "+CMQTTPUB: 0,0",
                                                   response, sizeof(response),
                                                   60000U);
    if (logging::ENABLE_MQTT_AT_TRACE_LOGS) {
        _logger.debug(logging::TAG_MQTT, "[MQTT][AT] CMQTTPUB result=%s",
                      published ? "success" : "failure");
    }
    if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
        _logger.debug(logging::TAG_MQTT,
                      "[PERF][MQTT_MODEM] publish END duration=%llu result=%s",
                      static_cast<unsigned long long>(
                          utils::Timer::millis() - publishStartMs),
                      published ? "true" : "false");
    }
    if (!published) {
        logMqttFailure("CMQTTPUB", response, "+CMQTTPUB:");
        invalidateConnection("CMQTTPUB");
    }
    return published;
}

void CellularMqttClient::disconnect()
{
    ModemTransactionGuard transaction(_modem);
    if (!transaction.locked()) return;
    char response[128]{};
    char command[64]{};
    if (_connected.load(std::memory_order_acquire)) {
        std::snprintf(command, sizeof(command), modem_mqtt::Commands::DISCONNECT,
                      modem_mqtt::Commands::PUBLISH_TIMEOUT_SECONDS);
        _modem.sendMqttCommand(command, "+CMQTTDISC: 0,0", response,
                               sizeof(response), 60000U);
    }
    releaseResources();
}

bool CellularMqttClient::connected() const
{
    return _connected.load(std::memory_order_acquire);
}

void CellularMqttClient::invalidateConnection(const char* step)
{
    _connected.store(false, std::memory_order_release);
    _subscribed = false;
    _logger.warn(logging::TAG_MQTT,
                 "[MQTT][STATE] session invalidated after publish step=%s; reconnect scheduled",
                 step != nullptr ? step : "unknown");
}

void CellularMqttClient::logMqttFailure(const char* step, const char* response,
                                        const char* urcPrefix) const
{
    if (response != nullptr && urcPrefix != nullptr) {
        const char* urc = std::strstr(response, urcPrefix);
        if (urc != nullptr) {
            char result[48]{};
            std::size_t length = 0U;
            while (urc[length] != '\0' && urc[length] != '\r' &&
                   urc[length] != '\n' && length + 1U < sizeof(result)) {
                result[length] = urc[length];
                ++length;
            }
            _logger.error(logging::TAG_MQTT, "[MQTT][ERROR] publish failed step=%s", step);
            _logger.error(logging::TAG_MQTT, "[MQTT][ERROR] modem response=%s", result);
            return;
        }
    }
    _logger.error(logging::TAG_MQTT, "[MQTT][ERROR] publish failed step=%s",
                  step != nullptr ? step : "MQTT");
    _logger.error(logging::TAG_MQTT, "[MQTT][ERROR] modem response=%s",
                  response != nullptr ? response : "<null>");
}

void CellularMqttClient::releaseResources()
{
    char response[128]{};
    if (_clientAcquired) {
        _modem.sendCommand(modem_mqtt::Commands::RELEASE_CLIENT, response,
                           sizeof(response), 5000U);
    }
    if (_serviceStarted) {
        _modem.sendMqttCommand(modem_mqtt::Commands::STOP, "+CMQTTSTOP: 0",
                               response, sizeof(response), 15000U);
    }
    _connected.store(false, std::memory_order_release);
	_subscribed = false;
    _clientAcquired = false;
    _serviceStarted = false;
}

void CellularMqttClient::resetModemMqttStack()
{
    char response[128]{};
    char command[64]{};

    // 1. Deconnecter le client index 0 s'il etait connecte (timeout valide SIM7600: 60..180s)
    std::snprintf(command, sizeof(command), modem_mqtt::Commands::DISCONNECT,
                  modem_mqtt::Commands::PUBLISH_TIMEOUT_SECONDS);
    _modem.sendCommand(command, response, sizeof(response), 3000U);

    // 2. Liberer le client index 0
    _modem.sendCommand(modem_mqtt::Commands::RELEASE_CLIENT, response, sizeof(response), 2000U);

    // 3. Arreter le service MQTT
    _modem.sendCommand(modem_mqtt::Commands::STOP, response, sizeof(response), 3000U);
}

}  // namespace middleware
}  // namespace fortico
