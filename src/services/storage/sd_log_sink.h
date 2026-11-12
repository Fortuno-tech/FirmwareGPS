#pragma once

#include <cstdint>

#include "core/logger/logger.h"
#include "interfaces/isd_driver.h"
#include "services/storage/storage_paths.h"

namespace fortico {
namespace services {

/// Persiste les lignes du Logger dans un fichier texte à la racine de la SD.
class SdLogSink final : public core::ILogSink {
public:
    explicit SdLogSink(interfaces::ISdDriver& driver) : _driver(driver) {}
    void write(const char* line) override;

private:
    interfaces::ISdDriver& _driver;
    bool _directoriesReady = false;
    bool _hasLoggedStorageError = false;
    uint32_t _lastStorageErrorMs = 0U;
};

}  // namespace services
}  // namespace fortico
