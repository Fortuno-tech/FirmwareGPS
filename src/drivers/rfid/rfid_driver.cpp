#include "drivers/rfid/rfid_driver.h"

#include <Arduino.h>
#include <Wire.h>
#include <cstdio>
#include <cstring>

#include "config/hardware_config.h"
#include "config/logging_config.h"
#include "config/pin_config.h"

namespace fortico {
namespace drivers {
namespace {
constexpr uint8_t kPn532Preamble = 0x00U;
constexpr uint8_t kPn532StartCode1 = 0x00U;
constexpr uint8_t kPn532StartCode2 = 0xFFU;
constexpr uint8_t kPn532HostToPn532 = 0xD4U;
constexpr uint8_t kPn532ResponseFromPn532 = 0xD5U;
constexpr uint8_t kPn532Ready = 0x01U;
constexpr uint8_t kPn532CommandGetFirmwareVersion = 0x02U;
constexpr uint8_t kPn532CommandSamConfiguration = 0x14U;
constexpr uint8_t kPn532CommandInListPassiveTarget = 0x4AU;
constexpr uint8_t kPn532ResponseInListPassiveTarget = 0x4BU;
constexpr uint8_t kPn532ResponseSamConfiguration = 0x15U;
constexpr uint8_t kPn532Ack[] = {0x00U, 0x00U, 0xFFU, 0x00U, 0xFFU, 0x00U};
constexpr std::size_t kPn532MaxCommandLength = 8U;
constexpr std::size_t kPn532MaxReadLength = 25U;
constexpr uint32_t kPn532ReadyPollIntervalMs = 2U;
}

/* ============================================================
 * CONSTRUCTEUR
 * ============================================================ */

RfidDriver::RfidDriver(hal::I2cHal& i2cHal, core::Logger& logger)
    : _i2cHal(i2cHal), _logger(logger)
#ifdef ESP32_TARGET
    , _irqSemaphore(nullptr)
#endif
    , _initialized(false)
    , _healthy(false)
    , _active(false)
{
}

/* ============================================================
 * GESTIONNAIRE D'INTERRUPTION (ISR)
 * ============================================================ */

void IRAM_ATTR RfidDriver::irqHandler(void* context)
{
    RfidDriver* const driver = static_cast<RfidDriver*>(context);
    if (driver != nullptr && driver->_irqSemaphore != nullptr) {
        BaseType_t higherPriorityTaskWoken = pdFALSE;
        xSemaphoreGiveFromISR(driver->_irqSemaphore, &higherPriorityTaskWoken);
        if (higherPriorityTaskWoken == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    }
}

bool RfidDriver::waitForPn532Availability(uint32_t timeoutMs, uint32_t pollIntervalMs)
{
    const uint32_t startTimeMs = millis();
    TwoWire& wire = _i2cHal.native();

    uint32_t acquiredAtUs = 0U;
    uint32_t waitUs = 0U;
    while ((millis() - startTimeMs) < timeoutMs) {
        if (!lockI2c("availability-probe", acquiredAtUs, waitUs)) {
            return false;
        }
        wire.setTimeOut(PN532_I2C_TRANSACTION_TIMEOUT_MS);
        wire.beginTransmission(RFID_PN532_I2C_ADDRESS);
        const bool available = wire.endTransmission() == 0U;
        unlockI2c("availability-probe", acquiredAtUs, waitUs);
        if (available) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(pollIntervalMs));
    }
    return false;
}

void RfidDriver::configurePins()
{
    pinMode(pins::PN532_RESET, OUTPUT);
    digitalWrite(pins::PN532_RESET, HIGH);
    pinMode(pins::PN532_IRQ, INPUT_PULLUP);
}

void RfidDriver::performHardwareReset()
{
    configurePins();
    digitalWrite(pins::PN532_RESET, LOW);
    vTaskDelay(pdMS_TO_TICKS(PN532_RESET_ASSERT_MS));
    digitalWrite(pins::PN532_RESET, HIGH);
    vTaskDelay(pdMS_TO_TICKS(PN532_RESET_HIGH_MS));
}

bool RfidDriver::lockI2c(
    const char* operation, uint32_t& acquiredAtUs, uint32_t& waitUs)
{
    const uint32_t waitStartUs = micros();
    if (!_i2cHal.lock(hardware::I2C_MUTEX_TIMEOUT_MS)) {
        waitUs = micros() - waitStartUs;
        _logger.warn(logging::TAG_RFID,
                     "I2C %s: mutex indisponible apres %lu us",
                     operation, static_cast<unsigned long>(waitUs));
        return false;
    }
    acquiredAtUs = micros();
    waitUs = acquiredAtUs - waitStartUs;
    return true;
}

void RfidDriver::unlockI2c(
    const char* operation, uint32_t acquiredAtUs, uint32_t waitUs)
{
    const uint32_t holdUs = micros() - acquiredAtUs;
    _i2cHal.unlock();
    if (waitUs >= PN532_SLOW_I2C_ACCESS_US ||
        holdUs >= PN532_SLOW_I2C_ACCESS_US) {
        _logger.warn(logging::TAG_RFID,
                     "I2C lent (%s): attente=%lu us detention=%lu us",
                     operation, static_cast<unsigned long>(waitUs),
                     static_cast<unsigned long>(holdUs));
    }
}

bool RfidDriver::writePn532Data(
    const uint8_t* data, std::size_t length, const char* operation)
{
    if (data == nullptr || length == 0U) return false;
    uint32_t acquiredAtUs = 0U;
    uint32_t waitUs = 0U;
    if (!lockI2c(operation, acquiredAtUs, waitUs)) return false;

    TwoWire& wire = _i2cHal.native();
    wire.setTimeOut(PN532_I2C_TRANSACTION_TIMEOUT_MS);
    wire.beginTransmission(RFID_PN532_I2C_ADDRESS);
    const bool buffered = wire.write(data, length) == length;
    const bool written = wire.endTransmission() == 0U;
    unlockI2c(operation, acquiredAtUs, waitUs);
    return buffered && written;
}

bool RfidDriver::readPn532Data(
    uint8_t* data, std::size_t length, const char* operation)
{
    if (data == nullptr || length == 0U || length > kPn532MaxReadLength) {
        return false;
    }
    uint32_t acquiredAtUs = 0U;
    uint32_t waitUs = 0U;
    if (!lockI2c(operation, acquiredAtUs, waitUs)) return false;

    TwoWire& wire = _i2cHal.native();
    wire.setTimeOut(PN532_I2C_TRANSACTION_TIMEOUT_MS);
    const size_t requested = length + 1U;
    const size_t received = wire.requestFrom(
        static_cast<int>(RFID_PN532_I2C_ADDRESS),
        static_cast<int>(requested));
    bool read = received == requested;
    if (read) {
        const uint8_t ready = static_cast<uint8_t>(wire.read());
        read = ready == kPn532Ready;
        for (std::size_t index = 0U; read && index < length; ++index) {
            if (wire.available() == 0) {
                read = false;
                break;
            }
            data[index] = static_cast<uint8_t>(wire.read());
        }
    }
    unlockI2c(operation, acquiredAtUs, waitUs);
    return read;
}

bool RfidDriver::waitPn532Ready(uint32_t timeoutMs)
{
    const uint32_t startTimeMs = millis();
    bool recoveryUsed = false;
    do {
        bool ready = false;
        if (!readPn532Ready(ready)) {
            if (recoveryUsed) {
                _logger.error(logging::TAG_RFID,
                              "poll READY I2C toujours en echec apres recuperation");
                return false;
            }
            recoveryUsed = true;
            if (!_i2cHal.recover()) {
                _logger.error(logging::TAG_RFID,
                              "recuperation du bus I2C echouee apres timeout READY");
                return false;
            }
            _logger.warn(logging::TAG_RFID,
                         "bus I2C recupere apres erreur READY; nouvel essai unique");
            if (!readPn532Ready(ready)) {
                _logger.error(logging::TAG_RFID,
                              "poll READY I2C echoue apres nouvel essai");
                return false;
            }
        }
        if (ready) return true;
        vTaskDelay(pdMS_TO_TICKS(kPn532ReadyPollIntervalMs));
    } while ((millis() - startTimeMs) < timeoutMs);
    return false;
}

bool RfidDriver::readPn532Ready(bool& ready)
{
    ready = false;
    uint8_t status = 0U;
    const uint32_t startUs = micros();
    const bool transactionSucceeded = _i2cHal.readBounded(
        RFID_PN532_I2C_ADDRESS, &status, sizeof(status),
        PN532_READY_POLL_TIMEOUT_MS);
    const uint32_t durationUs = micros() - startUs;
    if (transactionSucceeded) {
        ready = status == kPn532Ready;
    }
    if (durationUs >= PN532_SLOW_I2C_ACCESS_US) {
        _logger.warn(logging::TAG_RFID,
                     "I2C lent (ready-poll): duree=%lu us resultat=%s",
                     static_cast<unsigned long>(durationUs),
                     transactionSucceeded ? "succes" : "echec");
    }
    return transactionSucceeded;
}

bool RfidDriver::executePn532Command(
    const uint8_t* command, std::size_t commandLength,
    uint8_t* response, std::size_t responseLength,
    uint32_t timeoutMs, bool waitForResponse)
{
    if (command == nullptr || commandLength == 0U ||
        commandLength > kPn532MaxCommandLength ||
        (waitForResponse &&
         (response == nullptr || responseLength == 0U ||
          responseLength > kPn532MaxReadLength))) {
        return false;
    }

    uint8_t packet[kPn532MaxCommandLength + 8U]{};
    const uint8_t frameLength = static_cast<uint8_t>(commandLength + 1U);
    packet[0] = kPn532Preamble;
    packet[1] = kPn532StartCode1;
    packet[2] = kPn532StartCode2;
    packet[3] = frameLength;
    packet[4] = static_cast<uint8_t>(~frameLength + 1U);
    packet[5] = kPn532HostToPn532;
    uint8_t checksum = kPn532HostToPn532;
    for (std::size_t index = 0U; index < commandLength; ++index) {
        packet[6U + index] = command[index];
        checksum = static_cast<uint8_t>(checksum + command[index]);
    }
    packet[6U + commandLength] = static_cast<uint8_t>(~checksum + 1U);
    packet[7U + commandLength] = 0x00U;
    const std::size_t packetLength = commandLength + 8U;

    if (!writePn532Data(packet, packetLength, "command-write")) return false;
    vTaskDelay(pdMS_TO_TICKS(1U));
    if (!waitPn532Ready(timeoutMs)) return false;

    uint8_t acknowledgement[sizeof(kPn532Ack)]{};
    if (!readPn532Data(
            acknowledgement, sizeof(acknowledgement), "ack-read") ||
        std::memcmp(acknowledgement, kPn532Ack,
                    sizeof(kPn532Ack)) != 0) {
        return false;
    }
    if (!waitForResponse) return true;

    vTaskDelay(pdMS_TO_TICKS(1U));
    return waitPn532Ready(timeoutMs) &&
        readPn532Data(response, responseLength, "response-read");
}

bool RfidDriver::validatePn532Frame(
    const uint8_t* frame, std::size_t frameSize,
    uint8_t responseCommand) const
{
    if (frame == nullptr || frameSize < 9U ||
        frame[0] != kPn532Preamble ||
        frame[1] != kPn532StartCode1 ||
        frame[2] != kPn532StartCode2 ||
        frame[5] != kPn532ResponseFromPn532 ||
        frame[6] != responseCommand) {
        return false;
    }

    const std::size_t payloadLength = frame[3];
    if (payloadLength < 2U || payloadLength + 7U > frameSize ||
        static_cast<uint8_t>(frame[3] + frame[4]) != 0U ||
        frame[6U + payloadLength] != 0U) {
        return false;
    }

    uint8_t checksum = 0U;
    for (std::size_t index = 5U; index <= 5U + payloadLength; ++index) {
        checksum = static_cast<uint8_t>(checksum + frame[index]);
    }
    return checksum == 0U;
}

bool RfidDriver::configurePn532()
{
    const uint8_t firmwareCommand[] = {kPn532CommandGetFirmwareVersion};
    uint8_t firmwareResponse[13]{};
    if (!executePn532Command(
            firmwareCommand, sizeof(firmwareCommand), firmwareResponse,
            sizeof(firmwareResponse), PN532_DETECTION_TIMEOUT_MS, true) ||
        !validatePn532Frame(firmwareResponse, sizeof(firmwareResponse), 0x03U)) {
        _logger.error(logging::TAG_RFID, "Firmware PN532 non detecte");
        return false;
    }

    const uint32_t firmwareVersion =
        (static_cast<uint32_t>(firmwareResponse[7]) << 24U) |
        (static_cast<uint32_t>(firmwareResponse[8]) << 16U) |
        (static_cast<uint32_t>(firmwareResponse[9]) << 8U) |
        static_cast<uint32_t>(firmwareResponse[10]);
    _logger.info(logging::TAG_RFID, "PN532 firmware: 0x%08lX",
                 static_cast<unsigned long>(firmwareVersion));

    const uint8_t samCommand[] = {
        kPn532CommandSamConfiguration, 0x01U, 0x14U, 0x01U};
    uint8_t samResponse[9]{};
    if (!executePn532Command(
            samCommand, sizeof(samCommand), samResponse,
            sizeof(samResponse), PN532_DETECTION_TIMEOUT_MS, true) ||
        !validatePn532Frame(
            samResponse, sizeof(samResponse),
            kPn532ResponseSamConfiguration)) {
        _logger.error(logging::TAG_RFID, "SAMConfig() a echoue");
        return false;
    }

    const uint8_t detectCommand[] = {
        kPn532CommandInListPassiveTarget, 0x01U, 0x00U};
    if (!executePn532Command(
            detectCommand, sizeof(detectCommand), nullptr, 0U,
            PN532_DETECTION_TIMEOUT_MS, false)) {
        _logger.error(logging::TAG_RFID,
                      "demarrage detection passive PN532 echoue");
        return false;
    }

    _logger.info(logging::TAG_RFID, "PN532 configure et en ecoute passive");
    return true;
}

constants::ErrorCode RfidDriver::init()
{
    if (_initialized) return constants::ErrorCode::OK;

#ifdef ESP32_TARGET
    _logger.info(logging::TAG_RFID, "Initialisation I2C...");

    if (!_i2cHal.init(pins::I2C_SDA, pins::I2C_SCL, hardware::I2C_FREQUENCY_HZ)) {
        _logger.error(logging::TAG_RFID, "Initialisation I2C echouee");
        return constants::ErrorCode::I2C_BUS_TIMEOUT;
    }

    configurePins();

    if (_irqSemaphore == nullptr) {
        _irqSemaphore = xSemaphoreCreateBinary();
        if (_irqSemaphore == nullptr) {
            _logger.error(logging::TAG_RFID,
                          "creation semaphore IRQ PN532 echouee");
            return constants::ErrorCode::RFID_FAILURE;
        }
    }

    attachInterruptArg(pins::PN532_IRQ, &RfidDriver::irqHandler, this, FALLING);

    performHardwareReset();
    if (!waitForPn532Availability(PN532_DETECTION_TIMEOUT_MS, PN532_DETECTION_POLL_MS)) {
        _logger.error(logging::TAG_RFID, "PN532 absent sur le bus I2C");
        return constants::ErrorCode::RFID_FAILURE;
    }

    _logger.info(logging::TAG_RFID, "PN532 detecte a l'adresse I2C 0x24");

    if (!configurePn532()) {
        return constants::ErrorCode::RFID_FAILURE;
    }
#else
    return constants::ErrorCode::RFID_FAILURE;
#endif

    _initialized = true;
    _healthy = true;
    _active = true;
    return constants::ErrorCode::OK;
}

constants::ErrorCode RfidDriver::poll()
{
    if (!_initialized) return constants::ErrorCode::NOT_INITIALIZED;
    if (!_healthy) return constants::ErrorCode::RFID_FAILURE;
    return constants::ErrorCode::OK;
}

bool RfidDriver::start() { _active = true; return true; }
bool RfidDriver::stop() { _active = false; return true; }
bool RfidDriver::isHealthy() const { return _initialized && _healthy; }
bool RfidDriver::isInitialized() const { return _initialized; }

void RfidDriver::reset()
{
    _active = false;
    _healthy = false;
#ifdef ESP32_TARGET
    performHardwareReset();
    if (configurePn532()) {
        _healthy = true;
        _active = true;
        _logger.info(logging::TAG_RFID, "PN532 réinitialisé avec succès");
    } else {
        _logger.error(logging::TAG_RFID, "Echec de la réinitialisation du PN532");
    }
#endif
}

bool RfidDriver::readUid(uint8_t* uid, uint8_t& uidLength, uint32_t timeoutMs)
{
    uidLength = 0U;
    if (!_initialized || !_active || !_healthy || uid == nullptr || _irqSemaphore == nullptr) {
        return false;
    }

#ifdef ESP32_TARGET
    const uint32_t waitStartedMs = millis();
    bool responseReady = false;
    while ((millis() - waitStartedMs) < timeoutMs) {
        const uint32_t elapsedMs = millis() - waitStartedMs;
        const uint32_t remainingMs = timeoutMs - elapsedMs;
        if (xSemaphoreTake(
                _irqSemaphore, pdMS_TO_TICKS(remainingMs)) != pdTRUE) {
            return false;
        }
        const uint32_t readyWaitMs =
            remainingMs < PN532_DETECTION_TIMEOUT_MS
                ? remainingMs : PN532_DETECTION_TIMEOUT_MS;
        if (waitPn532Ready(readyWaitMs)) {
            responseReady = true;
            break;
        }
    }
    if (!responseReady) return false;

    uint8_t response[kPn532MaxReadLength]{};
    const bool readSuccess = readPn532Data(
        response, sizeof(response), "target-response-read");
    bool detected = readSuccess &&
        validatePn532Frame(response, sizeof(response),
                           kPn532ResponseInListPassiveTarget) &&
        response[7] == 1U;
    if (detected) {
        const uint8_t detectedLength = response[12];
        if (detectedLength == 0U || detectedLength > 10U ||
            static_cast<std::size_t>(detectedLength) + 14U > sizeof(response)) {
            detected = false;
        } else {
            std::memcpy(uid, response + 13U, detectedLength);
            uidLength = detectedLength;
        }
    }

    const uint8_t detectCommand[] = {
        kPn532CommandInListPassiveTarget, 0x01U, 0x00U};
    const bool restarted = executePn532Command(
        detectCommand, sizeof(detectCommand), nullptr, 0U,
        PN532_DETECTION_TIMEOUT_MS, false);
    if (!restarted) {
        _logger.warn(logging::TAG_RFID,
                     "redemarrage detection passive PN532 echoue");
    }
    return detected && (uidLength > 0U);
#else
    (void)timeoutMs;
    return false;
#endif
}

}  // namespace drivers
}  // namespace fortico