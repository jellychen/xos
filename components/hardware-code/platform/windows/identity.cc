/**
 * @file identity.cc
 * @brief Reads Windows firmware and registry identifiers.
 */

#include "../../identity.h"

#include <memory>
#include <new>

#include <windows.h>

namespace XOS::HardwareCode {
/**
 * @brief Requires both native identifiers and never substitutes a shared fallback.
 * @param product Permanent product namespace.
 * @param hash Synchronous SHA-256 provider.
 * @return Owned code or no value when host integration is required.
 */
std::optional<Code> Read(std::string_view product, Hash& hash) noexcept {
    /*
     * Read the same registry view in 32-bit and 64-bit applications.
     */
    char  guid[38]{};
    DWORD bytes = sizeof(guid);
    if (RegGetValueA(
            HKEY_LOCAL_MACHINE,
            "SOFTWARE\\Microsoft\\Cryptography",
            "MachineGuid",
            RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
            nullptr,
            guid,
            &bytes) != ERROR_SUCCESS ||
        bytes == 0) {
        return {};
    }

    /*
     * RSMB excludes WMI startup. Bound the allocation and reject racing size changes.
     */
    constexpr DWORD kProvider = 0x52534d42;
    const auto      size      = GetSystemFirmwareTable(kProvider, 0, nullptr, 0);
    if (size < 8 || size > 16 * 1024 * 1024) {
        return {};
    }

    /*
     * Release the firmware buffer on all paths after the second query.
     */
    std::unique_ptr<std::uint8_t[]> raw(new (std::nothrow) std::uint8_t[size]);
    if (!raw || GetSystemFirmwareTable(kProvider, 0, raw.get(), size) != size) {
        return {};
    }

    /*
     * Use the OS installation and platform UUID independently.
     */
    const auto installation = Detail::ParseId({guid, bytes - 1});
    const auto device       = Detail::ParseFirmware({raw.get(), size});
    if (!device || !installation) {
        return {};
    }
    return Derive(product, *device, *installation, hash);
}
}
