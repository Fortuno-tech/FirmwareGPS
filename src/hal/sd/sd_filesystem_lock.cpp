#include "hal/sd/sd_filesystem_lock.h"

#ifdef ESP32_TARGET
namespace {
SemaphoreHandle_t g_sdFilesystemMutex = xSemaphoreCreateRecursiveMutex();
}
#endif

namespace fortico {
namespace hal {

SdFilesystemLock::SdFilesystemLock(uint32_t timeoutMs)
    : _locked(false)
{
#ifdef ESP32_TARGET
    if (g_sdFilesystemMutex == nullptr) {
        return;
    }
    TickType_t ticks = pdMS_TO_TICKS(timeoutMs);
    if (ticks == 0U) {
        ticks = 1U;
    }
    _locked = xSemaphoreTakeRecursive(g_sdFilesystemMutex, ticks) == pdTRUE;
#else
    (void)timeoutMs;
    _locked = true;
#endif
}

SdFilesystemLock::~SdFilesystemLock()
{
#ifdef ESP32_TARGET
    if (_locked) {
        (void)xSemaphoreGiveRecursive(g_sdFilesystemMutex);
    }
#endif
}

}  // namespace hal
}  // namespace fortico
