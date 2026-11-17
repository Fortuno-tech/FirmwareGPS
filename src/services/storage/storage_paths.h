#pragma once

#include <cstddef>
#include <cstring>

#include "interfaces/isd_driver.h"

namespace fortico {
namespace storage {

static constexpr const char* kRootDir = "/fortico";

static constexpr const char* kLogDir = "/fortico/log";
static constexpr const char* kTextLogPath = "/fortico/log/fortico.log";
static constexpr const char* kJsonlLogPath = "/fortico/log/fortico.jsonl";

static constexpr const char* kSystemDir = "/fortico/system";
static constexpr const char* kSystemLogPath = "/fortico/system/system.log";
static constexpr const char* kMqttDir = "/fortico/mqtt";
static constexpr const char* kMqttLogPath = "/fortico/mqtt/mqtt.log";
static constexpr const char* kNetworkDir = "/fortico/network";
static constexpr const char* kNetworkLogPath = "/fortico/network/network.log";
static constexpr const char* kRfidDir = "/fortico/rfid";
static constexpr const char* kRfidLogPath = "/fortico/rfid/rfid.log";
static constexpr const char* kGpsDir = "/fortico/gps";
static constexpr const char* kGpsLogPath = "/fortico/gps/gps.log";
static constexpr const char* kSecurityDir = "/fortico/security";
static constexpr const char* kSecurityLogPath = "/fortico/security/security.log";
static constexpr const char* kStorageDir = "/fortico/storage";
static constexpr const char* kStorageLogPath = "/fortico/storage/storage.log";
static constexpr const char* kTelemetryDir = "/fortico/telemetry";
static constexpr const char* kTelemetryLogPath = "/fortico/telemetry/telemetry.log";
static constexpr const char* kFuelDir = "/fortico/fuel";
static constexpr const char* kFuelLogPath = "/fortico/fuel/fuel.log";
static constexpr const char* kBatteryDir = "/fortico/battery";
static constexpr const char* kBatteryLogPath = "/fortico/battery/battery.log";
static constexpr const char* kButtonDir = "/fortico/button";
static constexpr const char* kButtonLogPath = "/fortico/button/button.log";
static constexpr const char* kLedDir = "/fortico/led";
static constexpr const char* kLedLogPath = "/fortico/led/led.log";

struct TextLogDestination {
    const char* directory;
    const char* path;
};

inline bool logTagEquals(const char* tag, std::size_t tagLength,
                         const char* expected)
{
    return std::strlen(expected) == tagLength &&
           std::strncmp(tag, expected, tagLength) == 0;
}

inline TextLogDestination textLogDestinationForLine(const char* line)
{
    if (line == nullptr) return {kLogDir, kTextLogPath};

    const char* levelEnd = std::strchr(line, ']');
    if (levelEnd == nullptr) return {kLogDir, kTextLogPath};
    const char* levelStart = std::strchr(levelEnd + 1, '[');
    if (levelStart == nullptr) return {kLogDir, kTextLogPath};
    const char* levelClose = std::strchr(levelStart + 1, ']');
    if (levelClose == nullptr) return {kLogDir, kTextLogPath};
    const char* tagStart = std::strchr(levelClose + 1, '[');
    if (tagStart == nullptr) return {kLogDir, kTextLogPath};
    ++tagStart;
    const char* tagEnd = std::strchr(tagStart, ']');
    if (tagEnd == nullptr) return {kLogDir, kTextLogPath};
    const std::size_t tagLength = static_cast<std::size_t>(tagEnd - tagStart);

    if (logTagEquals(tagStart, tagLength, "MQTT")) {
        return {kMqttDir, kMqttLogPath};
    }
    if (logTagEquals(tagStart, tagLength, "GPS") ||
        logTagEquals(tagStart, tagLength, "TRACKING")) {
        return {kGpsDir, kGpsLogPath};
    }
    if (logTagEquals(tagStart, tagLength, "NETWORK") ||
        logTagEquals(tagStart, tagLength, "SIM7600")) {
        return {kNetworkDir, kNetworkLogPath};
    }
    if (logTagEquals(tagStart, tagLength, "RFID")) {
        return {kRfidDir, kRfidLogPath};
    }
    if (logTagEquals(tagStart, tagLength, "AUTH") ||
        logTagEquals(tagStart, tagLength, "SECURITY") ||
        logTagEquals(tagStart, tagLength, "JWTAUTH")) {
        return {kSecurityDir, kSecurityLogPath};
    }
    if (logTagEquals(tagStart, tagLength, "STORAGE")) {
        return {kStorageDir, kStorageLogPath};
    }
    if (logTagEquals(tagStart, tagLength, "TELEMETRY")) {
        return {kTelemetryDir, kTelemetryLogPath};
    }
    if (logTagEquals(tagStart, tagLength, "FUEL")) {
        return {kFuelDir, kFuelLogPath};
    }
    if (logTagEquals(tagStart, tagLength, "POWER") ||
        logTagEquals(tagStart, tagLength, "BATTERY")) {
        return {kBatteryDir, kBatteryLogPath};
    }
    if (logTagEquals(tagStart, tagLength, "BUTTON")) {
        return {kButtonDir, kButtonLogPath};
    }
    if (logTagEquals(tagStart, tagLength, "LED")) {
        return {kLedDir, kLedLogPath};
    }
    return {kSystemDir, kSystemLogPath};
}

inline bool ensureDirectory(interfaces::ISdDriver& driver,
                            const char* directory)
{
    if (!driver.exists(kRootDir) && !driver.createDirectory(kRootDir)) {
        return false;
    }
    if (directory == nullptr || std::strcmp(directory, kRootDir) == 0) {
        return directory != nullptr;
    }
    return driver.exists(directory) || driver.createDirectory(directory);
}

inline bool ensureLogDirectories(interfaces::ISdDriver& driver) {
    return ensureDirectory(driver, kLogDir);
}

inline bool ensureTextLogDirectory(
    interfaces::ISdDriver& driver, const TextLogDestination& destination)
{
    return ensureDirectory(driver, destination.directory);
}

inline bool ensureTextLogDirectoryForDestination(
    interfaces::ISdDriver& driver, const TextLogDestination& destination,
    const char*& currentDirectory)
{
    if (currentDirectory != nullptr &&
        std::strcmp(currentDirectory, destination.directory) == 0) {
        return true;
    }
    if (!ensureTextLogDirectory(driver, destination)) {
        currentDirectory = nullptr;
        return false;
    }
    currentDirectory = destination.directory;
    return true;
}

}  // namespace storage
}  // namespace fortico
