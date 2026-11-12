#include "hal/sd/sd_filesystem_lock.h"

#ifdef ESP32_TARGET
#include <cstring>

#include <esp_timer.h>
#include <freertos/portmacro.h>
#include <freertos/task.h>

namespace {
SemaphoreHandle_t g_sdFilesystemMutex = xSemaphoreCreateRecursiveMutex();
portMUX_TYPE g_sdMetricsMux = portMUX_INITIALIZER_UNLOCKED;
fortico::hal::SdFilesystemLock::CallerMetrics
    g_sdCallerMetrics[fortico::hal::SdFilesystemLock::kMaxMetricCallers]{};
char g_sdLockOwner[fortico::hal::SdFilesystemLock::kTaskNameLength]{};
uint64_t g_sdLockOwnerSinceUs = 0U;
uint32_t g_sdLockOwnerDepth = 0U;

void recordLockMetrics(const char* taskName, uint64_t waitUs,
                       uint64_t holdUs, bool acquired,
                       bool recordAttempt, bool nonBlockingAttempt = false)
{
    portENTER_CRITICAL(&g_sdMetricsMux);
    std::size_t slot = fortico::hal::SdFilesystemLock::kMaxMetricCallers;
    for (std::size_t index = 0U;
         index < fortico::hal::SdFilesystemLock::kMaxMetricCallers; ++index) {
        if (std::strncmp(g_sdCallerMetrics[index].taskName, taskName,
                         fortico::hal::SdFilesystemLock::kTaskNameLength) == 0) {
            slot = index;
            break;
        }
        if (slot == fortico::hal::SdFilesystemLock::kMaxMetricCallers &&
            g_sdCallerMetrics[index].taskName[0] == '\0') {
            slot = index;
        }
    }
    if (slot < fortico::hal::SdFilesystemLock::kMaxMetricCallers) {
        auto& metrics = g_sdCallerMetrics[slot];
        if (metrics.taskName[0] == '\0') {
            std::strncpy(metrics.taskName, taskName,
                         sizeof(metrics.taskName) - 1U);
        }
        if (waitUs > metrics.maxWaitUs) metrics.maxWaitUs = waitUs;
        if (holdUs > metrics.maxHoldUs) metrics.maxHoldUs = holdUs;
        metrics.totalHoldUs += holdUs;
        if (recordAttempt) {
            metrics.totalWaitUs += waitUs;
            if (acquired) {
                ++metrics.acquisitions;
            } else if (nonBlockingAttempt) {
                ++metrics.deferred;
            } else {
                ++metrics.timeouts;
                std::strncpy(metrics.lastTimeoutOwner, g_sdLockOwner,
                             sizeof(metrics.lastTimeoutOwner) - 1U);
            }
        }
    }
    if (recordAttempt && acquired) {
        if (g_sdLockOwnerDepth == 0U) {
            std::strncpy(g_sdLockOwner, taskName, sizeof(g_sdLockOwner) - 1U);
            g_sdLockOwnerSinceUs =
                static_cast<uint64_t>(esp_timer_get_time());
        }
        ++g_sdLockOwnerDepth;
    } else if (!recordAttempt && g_sdLockOwnerDepth > 0U) {
        --g_sdLockOwnerDepth;
        if (g_sdLockOwnerDepth == 0U) {
            g_sdLockOwner[0] = '\0';
            g_sdLockOwnerSinceUs = 0U;
        }
    }
    portEXIT_CRITICAL(&g_sdMetricsMux);
}
}
#endif

namespace fortico {
namespace hal {

SdFilesystemLock::SdFilesystemLock(uint32_t timeoutMs)
    : _locked(false)
{
#ifdef ESP32_TARGET
    const uint64_t waitStartUs = static_cast<uint64_t>(esp_timer_get_time());
    const char* currentTaskName = pcTaskGetName(xTaskGetCurrentTaskHandle());
    if (currentTaskName != nullptr) {
        std::strncpy(_taskName, currentTaskName, sizeof(_taskName) - 1U);
    } else {
        std::strncpy(_taskName, "unknown", sizeof(_taskName) - 1U);
    }
    if (g_sdFilesystemMutex == nullptr) {
        recordLockMetrics(_taskName, 0U, 0U, false, true);
        return;
    }
    const bool nonBlockingAttempt = timeoutMs == 0U;
    TickType_t ticks = pdMS_TO_TICKS(timeoutMs);
    if (!nonBlockingAttempt && ticks == 0U) {
        ticks = 1U;
    }
    _locked = xSemaphoreTakeRecursive(g_sdFilesystemMutex, ticks) == pdTRUE;
    const uint64_t acquiredAtUs =
        static_cast<uint64_t>(esp_timer_get_time());
    recordLockMetrics(_taskName, acquiredAtUs - waitStartUs, 0U, _locked,
                      true, nonBlockingAttempt);
    if (_locked) {
        _acquiredAtUs = acquiredAtUs;
    }
#else
    (void)timeoutMs;
    _locked = true;
#endif
}

SdFilesystemLock::~SdFilesystemLock()
{
#ifdef ESP32_TARGET
    if (_locked) {
        const uint64_t nowUs = static_cast<uint64_t>(esp_timer_get_time());
        recordLockMetrics(_taskName, 0U, nowUs - _acquiredAtUs, true, false);
        (void)xSemaphoreGiveRecursive(g_sdFilesystemMutex);
    }
#endif
}

std::size_t SdFilesystemLock::snapshotMetrics(CallerMetrics* output,
                                               std::size_t capacity)
{
#ifdef ESP32_TARGET
    if (output == nullptr || capacity == 0U) return 0U;
    portENTER_CRITICAL(&g_sdMetricsMux);
    std::size_t copied = 0U;
    for (const CallerMetrics& metrics : g_sdCallerMetrics) {
        if (metrics.taskName[0] == '\0' || copied == capacity) continue;
        output[copied++] = metrics;
    }
    for (std::size_t index = 0U; index < copied; ++index) {
        std::strncpy(output[index].currentOwner, g_sdLockOwner,
                     sizeof(output[index].currentOwner) - 1U);
        if (g_sdLockOwnerDepth > 0U) {
            output[index].currentOwnerHoldUs =
                static_cast<uint64_t>(esp_timer_get_time()) -
                g_sdLockOwnerSinceUs;
        }
    }
    portEXIT_CRITICAL(&g_sdMetricsMux);
    return copied;
#else
    (void)output;
    (void)capacity;
    return 0U;
#endif
}

}  // namespace hal
}  // namespace fortico
