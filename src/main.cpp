#include <Arduino.h>
#include <SD.h>

#include <cctype>

#include "app/application/application.h"
#include "core/event_bus/event_bus.h"
#include "core/diagnostics/diagnostics.h"
#include "core/error_handler/error_handler.h"
#include "core/logger/logger.h"
#include "core/watchdog/watchdog.h"
#include "core/logger/composite_log_sink.h"
#include "core/memory/memory_monitor.h"
#include "core/power/power_monitor.h"
#include "drivers/battery/battery_driver.h"
#include "drivers/nvs/nvs_driver.h"
#include "drivers/buzzer/buzzer_driver.h"
#include "drivers/button/button_driver.h"
#include "drivers/led/led_driver.h"
#include "drivers/relay/relay_driver.h"
#include "drivers/fuel/fuel_driver.h"
#include "drivers/rtc/rtc_driver.h"
#include "drivers/sd/sd_driver.h"
#include "drivers/rfid/rfid_driver.h"
#include "drivers/sim7600/sim7600_driver.h"
#include "drivers/sim7600/sim7600_power_driver.h"
#include "drivers/gps/sim7600_gnss_driver.h"
#include "middleware/mqtt_client/cellular_mqtt_client.h"
#include "hal/gpio/gpio_hal.h"
#include "hal/delay/delay_hal.h"
#include "hal/i2c/i2c_hal.h"
#include "hal/uart/uart_hal.h"
#include "hal/nvs/nvs_hal.h"
#include "hal/spi/spi_hal.h"
#include "hal/serial/serial_log_sink.h"
#include "managers/alert_manager/alert_manager.hpp"
#include "managers/relay_manager/relay_manager.h"
#include "managers/fuel_manager/fuel_manager.h"
#include "managers/authentication_manager/authentication_manager.hpp"
#include "managers/diagnostics_manager/diagnostics_manager.hpp"
#include "managers/telemetry_manager/telemetry_manager.h"
#include "services/authentication/authentication_service.h"
#include "services/diagnostics/diagnostics_service.h"
#include "services/security/security_service.h"
#include "services/storage/storage_service.h"
#include "services/storage/sd_log_sink.h"
#include "services/telemetry/telemetry_service.h"
#include "services/telemetry/telemetry_outbox.h"
#include "services/telemetry/sd_outbox_storage.h"
#include "services/mqtt/mqtt_telemetry_sink.h"
#include "services/mqtt/mqtt_identity.h"
#include "services/temperature/temperature_sensor.h"
#include "services/mqtt/mqtt_publish_task.h"
#include "services/mqtt/mqtt_command_handler.h"
#include "managers/power_manager/power_manager.h"
#include "managers/ota_manager/ota_manager.h"
#include "services/rfid/rfid_service.h"
#include "services/sim7600/sim7600_service.h"
#include "services/gps/gps_service.h"
#include "services/security/provisioning_service.h"
#include "services/security/ota_key_store.h"
#include "config/pin_config.h"
#include "config/hardware_config.h"
#include "config/project_config.h"
#include "config/security_config.h"
#include <esp_mac.h>

namespace {

fortico::hal::GpioHal g_gpioHal;
fortico::hal::DelayHal g_delayHal;
fortico::hal::I2cHal g_i2cHal;
fortico::hal::UartHal g_uartHal;
fortico::hal::AdcHal g_adcHal;
fortico::hal::NvsHal g_nvsHal;
fortico::hal::SpiHal g_spiHal;

fortico::drivers::BatteryDriver g_battery(g_i2cHal);
fortico::drivers::NvsDriver g_nvsDriver(g_nvsHal);
fortico::drivers::BuzzerDriver g_buzzer(g_gpioHal);
fortico::drivers::ButtonDriver g_button(g_gpioHal);
fortico::drivers::LedDriver g_led(g_gpioHal);
fortico::drivers::RelayDriver g_relayDriver(g_gpioHal);
fortico::drivers::FuelDriver g_fuelDriver(g_adcHal);
fortico::drivers::RtcDriver g_rtcDriver(g_i2cHal);
fortico::drivers::SdDriver g_sdDriver(g_spiHal);
fortico::hal::SerialLogSink g_serialLogSink;
fortico::services::SdLogSink g_sdLogSink(g_sdDriver);
fortico::core::CompositeLogSink g_logSink(g_serialLogSink, g_sdLogSink);
fortico::core::Logger g_logger;
fortico::drivers::RfidDriver g_rfidDriver(g_i2cHal, g_logger);
fortico::drivers::Sim7600Driver g_sim7600(g_uartHal, g_delayHal);
fortico::drivers::Sim7600PowerDriver g_sim7600PowerDriver(g_gpioHal, g_delayHal);
fortico::services::Sim7600Service g_sim7600Service(g_sim7600);
fortico::drivers::Sim7600GnssDriver g_gpsDriver(g_sim7600, g_logger);
fortico::services::GpsService g_gpsService(g_gpsDriver);

fortico::core::EventBus g_eventBus;
fortico::core::Watchdog g_watchdog;
fortico::core::EspTaskWdtBackend g_watchdogBackend;
fortico::core::MemoryMonitor g_memoryMonitor;
fortico::core::Diagnostics g_diagnostics(g_memoryMonitor);
fortico::core::PowerMonitor g_powerMonitor(g_battery, &g_eventBus, &g_logger);
fortico::interfaces::IDriver* g_powerDrivers[] = {&g_battery};
fortico::managers::PowerManager g_powerManager(
    g_powerMonitor, g_powerDrivers,
    sizeof(g_powerDrivers) / sizeof(g_powerDrivers[0]));
fortico::managers::EspOtaBackend g_otaBackend;
fortico::managers::Ed25519OtaVerifier g_otaVerifier(nullptr);
fortico::managers::OtaManager g_otaManager(g_otaBackend, g_otaVerifier);
fortico::managers::RelayManager g_relayManager(g_relayDriver);
fortico::managers::FuelManager g_fuelManager(g_fuelDriver);
fortico::core::ErrorHandler g_errorHandler(&g_eventBus);
fortico::middleware::CellularMqttClient g_mqttClient(g_sim7600, g_logger);
fortico::services::MqttPublishQueue g_mqttPublishQueue(g_logger);
fortico::services::SdOutboxStorage g_sdOutboxStorage(SD);
fortico::services::TelemetryOutbox g_telemetryOutbox(
    g_sdOutboxStorage, "/telemetry_outbox");
fortico::services::UnavailableTemperatureSensor g_temperatureSensor;
fortico::services::SecurityService g_securityService(g_nvsDriver);
fortico::services::StorageService g_storageService(
    g_nvsDriver, g_securityService, &g_sdDriver);
fortico::managers::AuthenticationManager g_authenticationManager(&g_eventBus);
fortico::services::AuthenticationService g_authenticationService(
    g_authenticationManager);
fortico::services::MqttCommandSecurity g_mqttCommandSecurity(
    g_nvsDriver, g_securityService);
fortico::app::ConnectivityTask g_connectivityTask(
    g_sim7600PowerDriver, g_sim7600, g_sim7600Service, g_gpsService,
    g_securityService, g_rtcDriver, g_mqttClient, g_logger);
fortico::managers::AlertManager g_alertManager(g_button, g_buzzer, g_led, &g_logger);
fortico::services::RfidService g_rfidService(
    g_rfidDriver, g_authenticationService, g_eventBus, g_logger);
fortico::interfaces::IDriver* g_diagnosticDrivers[] = {
    &g_rfidDriver, &g_sim7600PowerDriver, &g_sim7600, &g_relayDriver,
    &g_fuelDriver, &g_rtcDriver, &g_sdDriver};
fortico::managers::DiagnosticsManager g_diagnosticsManager(
    g_diagnosticDrivers, sizeof(g_diagnosticDrivers) / sizeof(g_diagnosticDrivers[0]));
fortico::services::DiagnosticsService g_diagnosticsService(
    g_diagnosticsManager, g_diagnostics, &g_eventBus);
fortico::managers::TelemetryManager g_telemetryManager(g_battery, &g_eventBus);
fortico::services::MqttTelemetrySink g_telemetrySink(
     g_mqttPublishQueue, fortico::services::MqttIdentity::vehicleId());
fortico::services::TelemetryService g_telemetryService(
     g_telemetryManager, &g_telemetrySink, &g_gpsService, &g_rtcDriver,
     &g_temperatureSensor, &g_logger);
fortico::services::MqttCommandHandler g_mqttCommandHandler(
    g_mqttPublishQueue, g_relayManager, g_telemetryService, g_gpsService,
    g_sim7600Service, g_sdDriver, g_mqttClient, g_rtcDriver,
    g_securityService, g_mqttCommandSecurity, g_storageService,
    g_authenticationService, g_logger, &g_eventBus);
fortico::services::MqttPublishTask g_mqttPublishTask(
    g_mqttPublishQueue, g_telemetryOutbox, g_mqttClient, g_logger,
    g_mqttCommandHandler, g_telemetrySink);
fortico::app::Application g_application(
    g_eventBus,
    g_logger,
    g_alertManager,
    g_authenticationService,
    g_rfidService,
    g_sim7600PowerDriver,
    g_sim7600Service,
    g_gpsService,
    g_diagnosticsService,
    g_powerMonitor,
    g_errorHandler,
    g_securityService,
    g_storageService,
    g_telemetryService,
    g_powerManager,
    g_otaManager,
    g_relayDriver,
    g_relayManager,
    g_fuelDriver,
    g_fuelManager,
    g_rtcDriver,
    g_sdDriver,
    g_mqttClient,
    g_connectivityTask,
    g_mqttPublishTask);

bool g_started = false;

bool isValidRfidUid(const String& uid)
{
    // PN532 ISO14443-A UIDs have 4, 7, or 10 bytes and use XX:XX:... notation.
    const size_t length = uid.length();
    const size_t byteCount = (length + 1U) / 3U;
    if ((byteCount != 4U && byteCount != 7U && byteCount != 10U) ||
        length != byteCount * 3U - 1U) {
        return false;
    }

    for (size_t index = 0U; index < length; ++index) {
        if ((index + 1U) % 3U == 0U) {
            if (uid[index] != ':') return false;
        } else if (!isxdigit(static_cast<unsigned char>(uid[index]))) {
            return false;
        }
    }
    return true;
}

constexpr size_t kMaxSerialLineLength = 4096U;
constexpr size_t kMaxProvisioningLineLength =
    5U + 64U + 1U + 64U + 1U + 63U + 1U + 63U + 1U +
    63U + 1U + 63U + 1U + 95U;

bool isValidProvisioningText(const String& value, size_t maxLength)
{
    if (value.length() == 0U || value.length() > maxLength) {
        return false;
    }

    for (size_t index = 0U; index < value.length(); ++index) {
        const unsigned char character =
            static_cast<unsigned char>(value[index]);
        if (character < 0x20U || character > 0x7EU || character == '"') {
            return false;
        }
    }
    return true;
}

void printEsp32MacAddresses()
{
    struct MacInterface {
        const char* name;
        esp_mac_type_t type;
    };
    const MacInterface interfaces[] = {
        {"WIFI_STA", ESP_MAC_WIFI_STA},
        {"WIFI_AP", ESP_MAC_WIFI_SOFTAP},
        {"BLUETOOTH", ESP_MAC_BT},
        {"ETHERNET", ESP_MAC_ETH},
    };
    for (const MacInterface& interface : interfaces) {
        uint8_t mac[6]{};
        if (esp_read_mac(mac, interface.type) == ESP_OK) {
            Serial.printf("PROV:MAC:%s:%02X:%02X:%02X:%02X:%02X:%02X\n",
                          interface.name, mac[0], mac[1], mac[2], mac[3],
                          mac[4], mac[5]);
        } else {
            Serial.printf("PROV:MAC:%s:UNAVAILABLE\n", interface.name);
        }
    }
}

}  // namespace

void handleSerialProvisioning(
    fortico::services::ProvisioningService& provisioningService,
    fortico::services::StorageService& storageService)
{
    const bool alreadyProvisioned = provisioningService.isProvisioned();
    const uint32_t timeoutMs = alreadyProvisioned ? 15000U : 30000U;

    if (!alreadyProvisioned) {
        Serial.println(F("[PROV] Device unprovisioned. Waiting 30s for PROV payload on Serial..."));
    } else {
        Serial.println(F("[PROV] Device provisioned. Waiting 15s for serial commands..."));
    }
    Serial.println(F("PROV:READY"));
    printEsp32MacAddresses();

    String line = "";
    line.reserve(kMaxSerialLineLength);
    bool lineOverflow = false;

    uint32_t lastActivityMs = millis();
    while (millis() - lastActivityMs < timeoutMs) {
        while (Serial.available() > 0) {
            const char c = static_cast<char>(Serial.read());
            if (c == '\n' || c == '\r') {
                if (lineOverflow) {
                    Serial.println(F("PROV:FAIL"));
                    line = "";
                    lineOverflow = false;
                    lastActivityMs = millis();
                    continue;
                }
                const String rawLine = line;
                line.trim();
                if (line.length() > 0) {
                    lastActivityMs = millis();

                    if (line.startsWith("PROV:RFID:")) {
                        // Most serial monitors do not echo transmitted text.
                        // Echo RFID administration commands only; never echo
                        // provisioning credentials or certificate payloads.
                        Serial.print(F("PROV:RFID:COMMAND "));
                        Serial.println(line);
                        // Physical UART administration is deliberately limited
                        // to this short provisioning window on an already
                        // provisioned device.
                        const bool add = line.startsWith("PROV:RFID:ADD:");
                        const bool remove = line.startsWith("PROV:RFID:REMOVE:");
                        const int uidStart = add ? 14 : (remove ? 17 : -1);
                        String uid = uidStart >= 0 ? line.substring(uidStart) : "";
                        uid.toUpperCase();

                        if (!alreadyProvisioned || !storageService.isRunning() ||
                            !isValidRfidUid(uid)) {
                            Serial.println(F("PROV:RFID:FAIL"));
                        } else if (add) {
                            if (storageService.isBadgeAuthorized(uid.c_str())) {
                                Serial.println(F("PROV:RFID:ALREADY_PRESENT"));
                            } else if (storageService.addBadge(uid.c_str())) {
                                Serial.println(F("PROV:RFID:ADDED"));
                            } else {
                                Serial.println(F("PROV:RFID:FAIL"));
                            }
                        } else if (remove && storageService.removeBadge(uid.c_str())) {
                            Serial.println(F("PROV:RFID:REMOVED"));
                        } else {
                            Serial.println(F("PROV:RFID:FAIL"));
                        }
                    } else if (line == "PROV:CERT:CHECK") {
                        if (g_connectivityTask.hasModemCertificate("hivemq-ca.pem")) {
                            Serial.println(F("PROV:CERT:PRESENT"));
                        } else {
                            Serial.println(F("PROV:CERT:ABSENT"));
                        }
                    } else if (line.startsWith("PROV:CERT:")) {
                        // Format: PROV:CERT:<expectedSize>:<base64Data>
                        int sepIdx = line.indexOf(':', 10);
                        if (sepIdx > 10) {
                            String sizeStr = line.substring(10, sepIdx);
                            String base64Str = line.substring(sepIdx + 1);
                            size_t expectedSize = static_cast<size_t>(sizeStr.toInt());
                            Serial.printf("[PROV] Received CERT: expSize=%u, b64Len=%u\n",
                                          static_cast<unsigned int>(expectedSize),
                                          static_cast<unsigned int>(base64Str.length()));
                            if (g_connectivityTask.installModemCertificate(
                                    "hivemq-ca.pem", expectedSize,
                                    base64Str.c_str())) {
                                Serial.println(F("PROV:CERT:OK"));
                            } else {
                                Serial.println(F("PROV:CERT:FAIL"));
                            }
                        } else {
                            Serial.println(F("PROV:CERT:FAIL"));
                        }
                    } else if (line.startsWith("PROV:")) {
                        String fields[7];
                        size_t fieldStart = 5U;
                        bool validFields =
                            rawLine.startsWith("PROV:") &&
                            rawLine.length() <= kMaxProvisioningLineLength;
                        for (size_t field = 0U; validFields && field < 6U; ++field) {
                            const int separator = rawLine.indexOf(':', fieldStart);
                            if (separator <= static_cast<int>(fieldStart)) {
                                validFields = false;
                                break;
                            }
                            fields[field] =
                                rawLine.substring(fieldStart, static_cast<size_t>(separator));
                            fieldStart = static_cast<size_t>(separator) + 1U;
                        }
                        if (validFields &&
                            (fieldStart >= rawLine.length() ||
                             rawLine.indexOf(':', fieldStart) >= 0)) {
                            validFields = false;
                        }
                        if (validFields) {
                            fields[6] = rawLine.substring(fieldStart);
                            validFields =
                                fields[0].length() == 64U &&
                                fields[1].length() == 64U &&
                                isValidProvisioningText(fields[2], 63U) &&
                                isValidProvisioningText(fields[3], 63U) &&
                                isValidProvisioningText(fields[4], 63U) &&
                                isValidProvisioningText(fields[5], 63U) &&
                                isValidProvisioningText(fields[6], 95U);
                        }

                        if (validFields) {
                            uint8_t rootKey[32] = {};
                            uint8_t otaPubKey[32] = {};

                            if (fortico::services::ProvisioningService::hexToBytes(
                                    fields[0].c_str(), rootKey, sizeof(rootKey)) &&
                                fortico::services::ProvisioningService::hexToBytes(
                                    fields[1].c_str(), otaPubKey, sizeof(otaPubKey))) {
                                fortico::types::MqttCredentials creds{};
                                strncpy(creds.clientId, fields[4].c_str(),
                                        sizeof(creds.clientId) - 1U);
                                strncpy(creds.username, fields[5].c_str(),
                                        sizeof(creds.username) - 1U);
                                strncpy(creds.password, fields[6].c_str(),
                                        sizeof(creds.password) - 1U);

                                char factoryDeviceId[
                                    fortico::services::MqttIdentity::DeviceIdCapacity]{};
                                const char* deviceId = fields[2].c_str();
                                if (fields[2] == "AUTO") {
                                    if (!fortico::services::MqttIdentity::factoryDeviceId(
                                            factoryDeviceId,
                                            sizeof(factoryDeviceId))) {
                                        Serial.println(F("PROV:FAIL:DEVICE_ID"));
                                        line = "";
                                        continue;
                                    }
                                    deviceId = factoryDeviceId;
                                }
                                if (provisioningService.provisionDevice(
                                    rootKey, 32, otaPubKey, 32, creds,
                                    deviceId, fields[3].c_str())) {
                                    Serial.printf("PROV:DEVICE_ID:%s\n",
                                                  deviceId);
                                    Serial.println(F("PROV:OK"));
                                    return;
                                }
                            }
                        }
                        Serial.println(F("PROV:FAIL"));
                    }
                }
                line = "";
            } else {
                if (line.length() < kMaxSerialLineLength) {
                    line += c;
                } else {
                    lineOverflow = true;
                }
            }
        }
        g_delayHal.waitMs(10U);
    }
    Serial.println(F("[PROV] Provisioning timeout reached. Starting with current state."));
}

void setup()
{
    const bool relaySafe =
        g_relayDriver.init() == fortico::constants::ErrorCode::OK &&
        g_relayDriver.cut();

    Serial.setRxBufferSize(4096);
    Serial.begin(115200);
    if (!relaySafe) {
        Serial.println(F("[BOOT][ERROR] Initial relay cut failed"));
        return;
    }
    g_delayHal.waitMs(250U);

#ifdef FORTICO_PRODUCTION_BUILD
    constexpr fortico::logging::Level loggerMinLevel =
        fortico::logging::PRODUCTION_MIN_LEVEL;
#else
    constexpr fortico::logging::Level loggerMinLevel =
        fortico::logging::DEVELOPMENT_MIN_LEVEL;
#endif
    if (!g_logger.init(loggerMinLevel,
                       &g_logSink) || !g_logger.start()) {
        Serial.println(F("[BOOT][ERROR] Logger initialization failed"));
        return;
    }
    g_logger.setWatchdog(&g_watchdog);
    if (!g_watchdog.init(&g_watchdogBackend, fortico::hardware::WDT_TIMEOUT_S * 1000U)) {
        Serial.println(F("[BOOT][ERROR] Watchdog initialization failed"));
        return;
    }
    if (!g_watchdog.registerTask(g_logger.taskHandle(), "LoggerTask")) {
        Serial.println(F("[BOOT][ERROR] Logger watchdog registration failed"));
        return;
    }
    g_connectivityTask.setWatchdog(&g_watchdog);
    g_logger.info(fortico::logging::TAG_SYSTEM_CONTROLLER,
                  "console de diagnostic active");

#if defined(FORTICO_PRODUCTION_BUILD)
    const bool flashEncryptionActive =
        fortico::security::flashEncryptionEnabled();
    const bool secureBootActive = fortico::security::secureBootEnabled();
    if (!fortico::security::bootSecurityStateOk(
            flashEncryptionActive, secureBootActive)) {
        g_logger.error(
            fortico::logging::TAG_SYSTEM_CONTROLLER,
            "demarrage refuse: protections de securite materielle de production absentes (flash_encryption=%s secure_boot=%s)",
            flashEncryptionActive ? "active" : "inactive",
            secureBootActive ? "active" : "inactive");
        return;
    }
#endif

    uint8_t i2cScanAddrs[16] = {};
    size_t i2cScanCount = 0;
    if (g_i2cHal.init(fortico::pins::I2C_SDA, fortico::pins::I2C_SCL, fortico::hardware::I2C_FREQUENCY_HZ)) {
        if (g_i2cHal.scan(i2cScanAddrs, sizeof(i2cScanAddrs), &i2cScanCount)) {
            Serial.printf("[I2C] Scan bus (SDA=%d, SCL=%d) : %u peripherique(s) detecte(s)\n",
                          fortico::pins::I2C_SDA, fortico::pins::I2C_SCL, static_cast<unsigned int>(i2cScanCount));
            for (size_t i = 0; i < i2cScanCount; ++i) {
                if (i2cScanAddrs[i] == 0x68) {
                    Serial.println(F("[I2C]  -> 0x68 : RTC DS3231 [OK]"));
                } else if (i2cScanAddrs[i] == 0x24) {
                    Serial.println(F("[I2C]  -> 0x24 : RFID PN532 [OK]"));
                } else if (i2cScanAddrs[i] == 0x40) {
                    Serial.println(F("[I2C]  -> 0x40 : Moniteur batterie INA219 [OK]"));
                } else {
                    Serial.printf("[I2C]  -> 0x%02X : Peripherique detecte\n", i2cScanAddrs[i]);
                }
            }
            if (i2cScanCount == 0) {
                Serial.println(F("[I2C][WARN] Aucun composant detecte sur le bus I2C ! Verifiez le cablage et les pull-ups."));
            }
        }
    }

    if (g_nvsDriver.init() != fortico::constants::ErrorCode::OK) {
		g_logger.error(fortico::logging::TAG_SYSTEM_CONTROLLER,
					   "initialisation NVS impossible");
        return;
    }

    if (!g_connectivityTask.start(false)) {
        g_logger.error(fortico::logging::TAG_SYSTEM_CONTROLLER,
                       "demarrage du proprietaire SIM7600 impossible");
        return;
    }

    fortico::services::ProvisioningService provisioningService(
        g_securityService, g_nvsDriver);
    const bool alreadyProvisioned = provisioningService.isProvisioned();
    if (alreadyProvisioned && (!g_securityService.start() || !g_storageService.start())) {
        g_logger.error(fortico::logging::TAG_SYSTEM_CONTROLLER,
                       "initialisation stockage RFID impossible");
        return;
    }
    handleSerialProvisioning(provisioningService, g_storageService);

    if (!provisioningService.isProvisioned()) {
        g_logger.error(fortico::logging::TAG_SYSTEM_CONTROLLER,
                       "ETAT HALT : Boitier non provisionne (cles OTA/MQTT manquantes). Moteur coupe, LED rouge clignotante...");
        g_relayDriver.init();
        g_relayDriver.cut();
        g_alertManager.init();
        g_alertManager.setPattern(fortico::managers::AlertPattern::HALT);

        while (!provisioningService.isProvisioned()) {
            g_alertManager.update();
            handleSerialProvisioning(provisioningService, g_storageService);
            g_delayHal.waitMs(100U);
        }
        g_logger.info(fortico::logging::TAG_SYSTEM_CONTROLLER,
                      "Provisionnement effectue avec succes ! Poursuite du demarrage...");
        g_alertManager.clear();
    }

    if (!g_securityService.start()) {
        g_logger.error(fortico::logging::TAG_SYSTEM_CONTROLLER,
                       "chargement des donnees de securite impossible");
        return;
    }
    char provisionedVehicleId[
        fortico::services::MqttIdentity::VehicleIdCapacity]{};
    if (g_securityService.loadVehicleId(
            provisionedVehicleId, sizeof(provisionedVehicleId))) {
        if (!fortico::services::MqttIdentity::setVehicleId(
                provisionedVehicleId)) {
            g_logger.error(fortico::logging::TAG_SYSTEM_CONTROLLER,
                           "identifiant vehicule provisionne invalide");
            return;
        }
        g_logger.info(fortico::logging::TAG_SYSTEM_CONTROLLER,
                      "identifiant vehicule MQTT charge depuis NVS: %s",
                      provisionedVehicleId);
    } else {
        g_logger.warn(fortico::logging::TAG_SYSTEM_CONTROLLER,
                      "identifiant vehicule absent de NVS; compatibilite avec l'identifiant par defaut %s",
                      fortico::mqtt_identity::VEHICLE_ID);
    }
    char provisionedDeviceId[
        fortico::services::MqttIdentity::DeviceIdCapacity]{};
    if (g_securityService.loadDeviceId(
            provisionedDeviceId, sizeof(provisionedDeviceId))) {
        if (!fortico::services::MqttIdentity::setDeviceId(
                provisionedDeviceId)) {
            g_logger.error(fortico::logging::TAG_SYSTEM_CONTROLLER,
                           "identifiant appareil provisionne invalide");
            return;
        }
        g_logger.info(fortico::logging::TAG_SYSTEM_CONTROLLER,
                      "identifiant appareil MQTT charge depuis NVS: %s",
                      provisionedDeviceId);
    } else {
        char factoryDeviceId[
            fortico::services::MqttIdentity::DeviceIdCapacity]{};
        if (!fortico::services::MqttIdentity::factoryDeviceId(
                factoryDeviceId, sizeof(factoryDeviceId)) ||
            !fortico::services::MqttIdentity::setDeviceId(factoryDeviceId)) {
            g_logger.error(fortico::logging::TAG_SYSTEM_CONTROLLER,
                           "impossible de construire l'identifiant appareil depuis la MAC usine");
            return;
        }
        g_logger.warn(fortico::logging::TAG_SYSTEM_CONTROLLER,
                      "identifiant appareil NVS absent; MAC usine utilisee: %s",
                      factoryDeviceId);
    }

    uint8_t otaPubKey[32] = {};
    fortico::services::OtaKeyStore otaKeyStore(g_nvsDriver);
    if (otaKeyStore.loadPublicKey(otaPubKey)) {
        g_otaVerifier = fortico::managers::Ed25519OtaVerifier(otaPubKey);
    }

    g_authenticationManager.setCredentialStore(&g_storageService);

    if (!g_application.init()) {
		g_logger.error(fortico::logging::TAG_SYSTEM_CONTROLLER,
					   "initialisation application impossible");
        return;
    }
    g_application.setWatchdog(&g_watchdog);
    g_mqttPublishTask.setWatchdog(&g_watchdog);
    g_started = g_application.start();
	if (!g_started) {
		g_logger.error(fortico::logging::TAG_SYSTEM_CONTROLLER,
					   "demarrage application impossible");
    } else if (!g_mqttPublishTask.start()) {
        g_logger.error(fortico::logging::TAG_MQTT,
                       "demarrage MqttPublishTask impossible");
	}

    g_eventBus.setWatchdog(&g_watchdog);
    if (g_eventBus.taskHandle() != nullptr) {
        g_watchdog.registerTask(g_eventBus.taskHandle(), "EventBusTask");
    }
}

void loop()
{
    (void)g_started;
    g_delayHal.waitMs(10U);
}
