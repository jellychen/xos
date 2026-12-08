/**
 * @file identity-bytes.cc
 * @brief Validates in-memory credentials and supports file-backed listener setup.
 */

#include "identity-bytes.h"

#include <fstream>

namespace XOS::Service::Detail {

std::string_view ReadIdentityBytes(
    const TlsOptions& options, std::size_t limit, std::string& storage, std::error_code& error) {
    if (!options.identity_bytes_.empty()) {
        if (!options.identity_.empty() || !options.windows_thumbprint_.empty() ||
            options.identity_bytes_.size() > limit) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        return options.identity_bytes_;
    }

    std::ifstream        file(options.identity_, std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size <= 0 || static_cast<std::uintmax_t>(size) > limit) {
        error = std::make_error_code(std::errc::io_error);
        return {};
    }
    storage.resize(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(storage.data(), static_cast<std::streamsize>(storage.size()))) {
        error = std::make_error_code(std::errc::io_error);
        return {};
    }
    return storage;
}

void ClearIdentityBytes(void* data, std::size_t size) noexcept {
    auto* bytes = static_cast<volatile unsigned char*>(data);
    for (std::size_t index = 0; index < size; ++index) {
        bytes[index] = 0;
    }
}

}  // namespace XOS::Service::Detail
