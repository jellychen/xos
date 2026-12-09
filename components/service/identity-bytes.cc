/**
 * @file identity-bytes.cc
 * @brief Validates in-memory credentials and supports file-backed listener setup.
 */

#include "identity-bytes.h"

#include <fstream>

namespace XOS::Service::Detail {

/**
 * @brief Select and load a single bounded credential source.
 * @param options Identity configuration supplied when starting the listener.
 * @param limit Maximum number of bytes allowed for the credential.
 * @param storage Owns bytes loaded from a file.
 * @param error Receives the source or read error on failure.
 * @return A view of the credential in memory or an empty view on failure.
 */
std::string_view ReadIdentityBytes(
    const TlsOptions& options, std::size_t limit, std::string& storage, std::error_code& error) {
    if (!options.identity_bytes_.empty()) {
        if (!options.identity_.empty() || !options.windows_thumbprint_.empty()) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        if (options.identity_bytes_.size() > limit) {
            error = std::make_error_code(std::errc::file_too_large);
            return {};
        }
        return options.identity_bytes_;
    }

    if (!options.windows_thumbprint_.empty()) {
        error = std::make_error_code(options.identity_.empty()
                                        ? std::errc::operation_not_supported
                                        : std::errc::invalid_argument);
        return {};
    }
    const auto& path = options.identity_;
    const auto& native = path.native();
    if (native.empty() || native.find(std::filesystem::path::value_type{}) != native.npos) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    const auto status = std::filesystem::status(path, error);
    if (error) {
        return {};
    }
    if (!std::filesystem::exists(status)) {
        error = std::make_error_code(std::errc::no_such_file_or_directory);
        return {};
    }
    if (!std::filesystem::is_regular_file(status)) {
        error = std::make_error_code(std::filesystem::is_directory(status)
                                        ? std::errc::is_a_directory
                                        : std::errc::invalid_argument);
        return {};
    }
    std::ifstream        file(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size <= 0) {
        error = std::make_error_code(size == 0 ? std::errc::invalid_argument : std::errc::io_error);
        return {};
    }
    if (static_cast<std::uintmax_t>(size) > limit) {
        error = std::make_error_code(std::errc::file_too_large);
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
