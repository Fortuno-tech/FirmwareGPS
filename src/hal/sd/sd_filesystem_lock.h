#pragma once

#include <cstddef>
#include <cstdint>

#ifdef ESP32_TARGET
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

namespace fortico {
namespace hal {

class SdFilesystemLock {
public:
    static constexpr std::size_t kMaxMetricCallers = 8U;
    static constexpr std::size_t kTaskNameLength = 16U;

    struct CallerMetrics {
        char taskName[kTaskNameLength]{};
        uint64_t totalWaitUs = 0U;
        uint64_t totalHoldUs = 0U;
        uint64_t maxWaitUs = 0U;
        uint64_t maxHoldUs = 0U;
        uint32_t acquisitions = 0U;
        uint32_t timeouts = 0U;
        uint32_t deferred = 0U;
        char lastTimeoutOwner[kTaskNameLength]{};
        char currentOwner[kTaskNameLength]{};
        uint64_t currentOwnerHoldUs = 0U;
    };

    explicit SdFilesystemLock(uint32_t timeoutMs = 500U);
    ~SdFilesystemLock();

    static std::size_t snapshotMetrics(CallerMetrics* output,
                                       std::size_t capacity);

    SdFilesystemLock(const SdFilesystemLock&) = delete;
    SdFilesystemLock& operator=(const SdFilesystemLock&) = delete;

    bool locked() const { return _locked; }

private:
    bool _locked;
    char _taskName[kTaskNameLength]{};
    uint64_t _acquiredAtUs = 0U;
};

}  // namespace hal
}  // namespace fortico
