#include "hal/serial/serial_log_sink.h"

#ifdef ESP32_TARGET
#include <Arduino.h>
#endif

#include "core/watchdog/watchdog_diagnostics.h"

namespace fortico {
namespace hal {

void SerialLogSink::write(const char* line)
{
#ifdef ESP32_TARGET
    if (line != nullptr) {
        forticoLoggerBreadcrumb =
            core::watchdog_diagnostics::LOGGER_SERIAL_WRITE;
        Serial.println(line);
    }
#else
    (void)line;
#endif
}

}  // namespace hal
}  // namespace fortico
