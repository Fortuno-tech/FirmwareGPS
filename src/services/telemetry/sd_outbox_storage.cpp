#include "services/telemetry/sd_outbox_storage.h"

#if defined(ESP32_TARGET)

#include <cstdio>
#include <cstring>
#include <limits>

#include <esp_timer.h>

#include "hal/sd/sd_filesystem_lock.h"

namespace fortico {
namespace services {
namespace {

uint64_t elapsedUs(int64_t startUs)
{
    return static_cast<uint64_t>(esp_timer_get_time() - startUs);
}

}  // namespace

void SdOutboxStorage::setCooperativeCallback(CooperativeCallback callback,
                                             void* context)
{
    _cooperativeCallback = callback;
    _cooperativeContext = context;
}

void SdOutboxStorage::resetTimingMetrics()
{
    _timingMetrics = TimingMetrics{};
    _lockMetricCountAtReset = hal::SdFilesystemLock::snapshotMetrics(
        _lockMetricsAtReset, hal::SdFilesystemLock::kMaxMetricCallers);
}

void SdOutboxStorage::logTimingMetrics() const
{
    Serial.printf("[OUTBOX][SD_PHASE] dir_check_us=%llu path_check_us=%llu open_us=%llu read_us=%llu write_us=%llu flush_us=%llu close_us=%llu rename_us=%llu remove_us=%llu free_space_us=%llu\n",
                  static_cast<unsigned long long>(_timingMetrics.directoryCheckUs),
                  static_cast<unsigned long long>(_timingMetrics.pathCheckUs),
                  static_cast<unsigned long long>(_timingMetrics.openUs),
                  static_cast<unsigned long long>(_timingMetrics.readUs),
                  static_cast<unsigned long long>(_timingMetrics.writeUs),
                  static_cast<unsigned long long>(_timingMetrics.flushUs),
                  static_cast<unsigned long long>(_timingMetrics.closeUs),
                  static_cast<unsigned long long>(_timingMetrics.renameUs),
                  static_cast<unsigned long long>(_timingMetrics.removeUs),
                  static_cast<unsigned long long>(_timingMetrics.freeSpaceCheckUs));

    hal::SdFilesystemLock::CallerMetrics callers[
        hal::SdFilesystemLock::kMaxMetricCallers]{};
    const std::size_t callerCount = hal::SdFilesystemLock::snapshotMetrics(
        callers, hal::SdFilesystemLock::kMaxMetricCallers);
    for (std::size_t index = 0U; index < callerCount; ++index) {
        const auto& current = callers[index];
        uint64_t waitDuringEnqueueUs = current.totalWaitUs;
        uint64_t holdDuringEnqueueUs = current.totalHoldUs;
        for (std::size_t baselineIndex = 0U;
             baselineIndex < _lockMetricCountAtReset; ++baselineIndex) {
            const auto& baseline = _lockMetricsAtReset[baselineIndex];
            if (std::strncmp(current.taskName, baseline.taskName,
                             sizeof(current.taskName)) == 0) {
                waitDuringEnqueueUs -= baseline.totalWaitUs;
                holdDuringEnqueueUs -= baseline.totalHoldUs;
                break;
            }
        }
        Serial.printf("[SD_LOCK][MAX] task=%s wait_us=%llu hold_us=%llu acquisitions=%lu timeouts=%lu deferred=%lu last_timeout_owner=%s\n",
                      current.taskName,
                      static_cast<unsigned long long>(current.maxWaitUs),
                      static_cast<unsigned long long>(current.maxHoldUs),
                      static_cast<unsigned long>(current.acquisitions),
                      static_cast<unsigned long>(current.timeouts),
                      static_cast<unsigned long>(current.deferred),
                      current.lastTimeoutOwner[0] == '\0'
                          ? "unknown" : current.lastTimeoutOwner);
        Serial.printf("[SD_LOCK][ENQUEUE] task=%s wait_total_us=%llu hold_total_us=%llu\n",
                      current.taskName,
                      static_cast<unsigned long long>(waitDuringEnqueueUs),
                      static_cast<unsigned long long>(holdDuringEnqueueUs));
    }
    if (callerCount > 0U && callers[0].currentOwner[0] != '\0') {
        Serial.printf("[SD_LOCK][OWNER] task=%s hold_us=%llu\n",
                      callers[0].currentOwner,
                      static_cast<unsigned long long>(
                          callers[0].currentOwnerHoldUs));
    }
}

bool SdOutboxStorage::createDirectory(const char* path)
{
    hal::SdFilesystemLock lock;
    if (!lock.locked()) {
        return false;
    }
    int64_t startUs = esp_timer_get_time();
    const bool exists = _filesystem.exists(path);
    _timingMetrics.directoryCheckUs += elapsedUs(startUs);
    if (exists) {
        startUs = esp_timer_get_time();
        File existing = _filesystem.open(path, FILE_READ);
        _timingMetrics.openUs += elapsedUs(startUs);
        const bool directory = existing && existing.isDirectory();
        startUs = esp_timer_get_time();
        existing.close();
        _timingMetrics.closeUs += elapsedUs(startUs);
        return directory;
    }
    startUs = esp_timer_get_time();
    const bool created = _filesystem.mkdir(path);
    _timingMetrics.directoryCheckUs += elapsedUs(startUs);
    return created;
}

bool SdOutboxStorage::listFiles(const char* path,
                                std::vector<std::string>& names)
{
    names.clear();
    File directory;
    {
        hal::SdFilesystemLock lock;
        if (!lock.locked()) {
            return false;
        }
        const int64_t startUs = esp_timer_get_time();
        directory = _filesystem.open(path, FILE_READ);
        _timingMetrics.openUs += elapsedUs(startUs);
        if (!directory || !directory.isDirectory()) {
            const int64_t closeStartUs = esp_timer_get_time();
            directory.close();
            _timingMetrics.closeUs += elapsedUs(closeStartUs);
            return false;
        }
    }

    for (;;) {
        {
            hal::SdFilesystemLock lock;
            if (!lock.locked()) {
                return false;
            }
            const int64_t openStartUs = esp_timer_get_time();
            File entry = directory.openNextFile();
            _timingMetrics.openUs += elapsedUs(openStartUs);
            if (!entry) {
                const int64_t closeStartUs = esp_timer_get_time();
                directory.close();
                _timingMetrics.closeUs += elapsedUs(closeStartUs);
                return true;
            }
            if (!entry.isDirectory()) {
                const char* name = entry.name();
                if (name != nullptr) {
                    const char* basename = std::strrchr(name, '/');
                    names.emplace_back(basename == nullptr ? name : basename + 1);
                }
            }
            const int64_t closeStartUs = esp_timer_get_time();
            entry.close();
            _timingMetrics.closeUs += elapsedUs(closeStartUs);
        }
        if (_cooperativeCallback != nullptr) {
            _cooperativeCallback(_cooperativeContext);
        }
    }
}

bool SdOutboxStorage::exists(const char* path)
{
    hal::SdFilesystemLock lock;
    if (!lock.locked()) {
        return false;
    }
    const int64_t startUs = esp_timer_get_time();
    const bool exists = _filesystem.exists(path);
    _timingMetrics.pathCheckUs += elapsedUs(startUs);
    return exists;
}

bool SdOutboxStorage::readFile(const char* path,
                               std::vector<uint8_t>& contents)
{
    hal::SdFilesystemLock lock;
    if (!lock.locked()) {
        return false;
    }
    int64_t startUs = esp_timer_get_time();
    File file = _filesystem.open(path, FILE_READ);
    _timingMetrics.openUs += elapsedUs(startUs);
    if (!file || file.isDirectory()) {
        startUs = esp_timer_get_time();
        file.close();
        _timingMetrics.closeUs += elapsedUs(startUs);
        return false;
    }
    const size_t fileSize = file.size();
    contents.resize(fileSize);
    startUs = esp_timer_get_time();
    const size_t readLength = file.read(contents.data(), fileSize);
    _timingMetrics.readUs += elapsedUs(startUs);
    startUs = esp_timer_get_time();
    file.close();
    _timingMetrics.closeUs += elapsedUs(startUs);
    return readLength == fileSize;
}

bool SdOutboxStorage::writeFile(const char* path, const uint8_t* contents,
                                size_t length)
{
    hal::SdFilesystemLock lock;
    if (!lock.locked()) {
        return false;
    }
    // FILE_WRITE is "w" in Arduino FS and truncates an existing file.
    // Avoid a redundant exists/remove pair before opening temporary files.
    int64_t startUs = esp_timer_get_time();
    File file = _filesystem.open(path, FILE_WRITE);
    _timingMetrics.openUs += elapsedUs(startUs);
    if (!file) {
        return false;
    }
    startUs = esp_timer_get_time();
    const size_t written = file.write(contents, length);
    _timingMetrics.writeUs += elapsedUs(startUs);
    startUs = esp_timer_get_time();
    file.flush();
    _timingMetrics.flushUs += elapsedUs(startUs);
    const bool success = written == length;
    startUs = esp_timer_get_time();
    file.close();
    _timingMetrics.closeUs += elapsedUs(startUs);
    return success;
}

bool SdOutboxStorage::renameFile(const char* from, const char* to)
{
    hal::SdFilesystemLock lock;
    if (!lock.locked()) {
        return false;
    }
    const int64_t startUs = esp_timer_get_time();
    const bool renamed = _filesystem.rename(from, to);
    _timingMetrics.renameUs += elapsedUs(startUs);
    return renamed;
}

bool SdOutboxStorage::removeFile(const char* path)
{
    hal::SdFilesystemLock lock;
    if (!lock.locked()) {
        return false;
    }
    int64_t startUs = esp_timer_get_time();
    const bool exists = _filesystem.exists(path);
    _timingMetrics.pathCheckUs += elapsedUs(startUs);
    if (!exists) return true;
    startUs = esp_timer_get_time();
    const bool removed = _filesystem.remove(path);
    _timingMetrics.removeUs += elapsedUs(startUs);
    return removed;
}

bool SdOutboxStorage::availableBytes(size_t& bytes) const
{
    hal::SdFilesystemLock lock;
    if (!lock.locked()) {
        return false;
    }
    const int64_t startUs = esp_timer_get_time();
    const uint64_t total = _filesystem.totalBytes();
    const uint64_t used = _filesystem.usedBytes();
    _timingMetrics.freeSpaceCheckUs += elapsedUs(startUs);
    if (total == 0U || used > total) {
        return false;
    }
    const uint64_t available = total - used;
    bytes = available > std::numeric_limits<size_t>::max()
                ? std::numeric_limits<size_t>::max()
                : static_cast<size_t>(available);
    return true;
}

}  // namespace services
}  // namespace fortico

#endif
