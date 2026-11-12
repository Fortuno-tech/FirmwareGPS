#include "services/storage/sd_log_sink.h"

#include <cstring>

#ifdef ESP32_TARGET
#include <Arduino.h>
#endif

#include "config/logging_config.h"
#include "core/watchdog/watchdog_diagnostics.h"

namespace fortico {
namespace services {

void SdLogSink::write(const char* line)
{
    if (line == nullptr) return;
    const std::size_t length = std::strlen(line);
    if (length == 0U ||
        length + 1U > logging::LOG_LINE_MAX_LENGTH + 32U) return;
    forticoLoggerBreadcrumb =
        core::watchdog_diagnostics::LOGGER_SD_WRITE;
    const storage::TextLogDestination destination =
        storage::textLogDestinationForLine(line);
    if (!_directoriesReady) {
        _directoriesReady =
            storage::ensureTextLogDirectory(_driver, destination);
        if (!_directoriesReady) {
#ifdef ESP32_TARGET
            const uint32_t nowMs = millis();
            if (!_hasLoggedStorageError ||
                nowMs - _lastStorageErrorMs >= 5000U) {
                Serial.println(
                    "[LOGGER][SD][ERROR] log directory unavailable");
                _lastStorageErrorMs = nowMs;
                _hasLoggedStorageError = true;
            }
#endif
            return;
        }
    }

    char record[logging::LOG_LINE_MAX_LENGTH + 32U]{};
    std::memcpy(record, line, length);
    record[length] = '\n';
    if (!_driver.append(destination.path, record, length + 1U)) {
        _directoriesReady = false;
#ifdef ESP32_TARGET
        const uint32_t nowMs = millis();
        if (!_hasLoggedStorageError ||
            nowMs - _lastStorageErrorMs >= 5000U) {
            Serial.printf("[LOGGER][SD][ERROR] append failed path=%s\n",
                          destination.path);
            _lastStorageErrorMs = nowMs;
            _hasLoggedStorageError = true;
        }
#endif
        return;
    }
    _hasLoggedStorageError = false;
}

}  // namespace services
}  // namespace fortico
