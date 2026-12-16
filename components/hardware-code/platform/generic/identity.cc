/**
 * @file identity.cc
 * @brief Reads a provisioned installation token on freestanding host integrations.
 */

#include "../../identity.h"

#include <cstdio>

namespace XOS::HardwareCode {

/**
 * @brief Requires a host-provisioned binary token when no OS entropy API is known.
 * @param product Permanent product namespace.
 * @param hash Borrowed synchronous digest provider.
 * @return Installation code or no value for missing or malformed provisioning.
 */
std::optional<Code> Read(std::string_view product, Hash& hash) noexcept {
    /*
     * The host provisions this file in its private working directory.
     */
    auto* file = std::fopen(".xos-install-v1", "rb");
    if (!file) {
        return {};
    }

    /*
     * Reject extra bytes and I/O errors, including a failed EOF check.
     */
    Identifier seed{};
    const bool valid = std::fread(seed.data(), 1, seed.size(), file) == seed.size() &&
                       std::fgetc(file) == EOF && std::feof(file);
    std::fclose(file);
    if (!valid) {
        return {};
    }
    return Detail::FromInstallation(product, seed, hash);
}
}
