#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fortico {
namespace services {

class TelemetryStateCoalescer final {
public:
    static constexpr std::size_t kSignatureCapacity = 64U;

    bool shouldPublish(const char* signature, uint64_t nowMs,
                       uint64_t maxSilenceMs) const
    {
        return signature == nullptr || !_hasPublished ||
               std::strcmp(signature, _lastSignature) != 0 ||
               nowMs - _lastPublishedMs >= maxSilenceMs;
    }

    bool recordPublished(const char* signature, uint64_t nowMs)
    {
        if (signature == nullptr) return false;
        const std::size_t length = std::strlen(signature);
        if (length >= sizeof(_lastSignature)) return false;
        std::memcpy(_lastSignature, signature, length + 1U);
        _lastPublishedMs = nowMs;
        _hasPublished = true;
        return true;
    }

    void reset()
    {
        _lastSignature[0] = '\0';
        _lastPublishedMs = 0U;
        _hasPublished = false;
    }

private:
    char _lastSignature[kSignatureCapacity]{};
    uint64_t _lastPublishedMs = 0U;
    bool _hasPublished = false;
};

}  // namespace services
}  // namespace fortico
