#pragma once

#include <cstddef>

namespace fortico {
namespace interfaces {

class ICertificateProvisioner {
public:
    virtual ~ICertificateProvisioner() = default;

    virtual bool hasModemCertificate(const char* certificateName) = 0;
    virtual bool installModemCertificate(
        const char* certificateName, std::size_t expectedSize,
        const char* base64Data) = 0;
};

}  // namespace interfaces
}  // namespace fortico
