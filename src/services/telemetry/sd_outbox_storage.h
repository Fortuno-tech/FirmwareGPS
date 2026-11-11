#pragma once

#include "services/telemetry/telemetry_outbox.h"

#if defined(ESP32_TARGET)
#include <SD.h>

#include "hal/sd/sd_filesystem_lock.h"

namespace fortico {
namespace services {

class SdOutboxStorage final : public OutboxStorage {
public:
    explicit SdOutboxStorage(fs::SDFS& filesystem) : _filesystem(filesystem) {}

    void setCooperativeCallback(CooperativeCallback callback,
                                void* context) override;
    void resetTimingMetrics() override;
    void logTimingMetrics() const override;
    bool createDirectory(const char* path) override;
    bool listFiles(const char* path,
                   std::vector<std::string>& names) override;
    bool exists(const char* path) override;
    bool readFile(const char* path,
                  std::vector<uint8_t>& contents) override;
    bool writeFile(const char* path, const uint8_t* contents,
                   size_t length) override;
    bool renameFile(const char* from, const char* to) override;
    bool removeFile(const char* path) override;
    bool availableBytes(size_t& bytes) const override;

private:
    fs::SDFS& _filesystem;
    CooperativeCallback _cooperativeCallback = nullptr;
    void* _cooperativeContext = nullptr;
    struct TimingMetrics {
        uint64_t directoryCheckUs = 0U;
        uint64_t pathCheckUs = 0U;
        uint64_t openUs = 0U;
        uint64_t readUs = 0U;
        uint64_t writeUs = 0U;
        uint64_t flushUs = 0U;
        uint64_t closeUs = 0U;
        uint64_t renameUs = 0U;
        uint64_t removeUs = 0U;
        uint64_t freeSpaceCheckUs = 0U;
    };
    mutable TimingMetrics _timingMetrics{};
    hal::SdFilesystemLock::CallerMetrics
        _lockMetricsAtReset[hal::SdFilesystemLock::kMaxMetricCallers]{};
    std::size_t _lockMetricCountAtReset = 0U;
};

}  // namespace services
}  // namespace fortico
#endif
