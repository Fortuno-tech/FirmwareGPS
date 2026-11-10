#pragma once

#include <cstdint>

#ifdef ESP32_TARGET
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

namespace fortico {
namespace hal {

class SdFilesystemLock {
public:
    explicit SdFilesystemLock(uint32_t timeoutMs = 500U);
    ~SdFilesystemLock();

    SdFilesystemLock(const SdFilesystemLock&) = delete;
    SdFilesystemLock& operator=(const SdFilesystemLock&) = delete;

    bool locked() const { return _locked; }

private:
    bool _locked;
};

}  // namespace hal
}  // namespace fortico
