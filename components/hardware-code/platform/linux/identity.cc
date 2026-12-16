/**
 * @file identity.cc
 * @brief Reads the Linux DMI and installation identifiers.
 */

#include "../../identity.h"

#include "../../device-key.h"

#include <fcntl.h>
#include <unistd.h>

namespace XOS::HardwareCode {
namespace {
/**
 * @brief Reads a single bounded kernel or OS identifier.
 * @param path Trusted absolute file name.
 * @return Parsed identifier or no value on access or format failure.
 */
[[nodiscard]] std::optional<Identifier> ReadFileId(const char* path) noexcept {
    /*
     * One extra byte detects overlong records. Never inherit the descriptor across exec.
     */
    char      buffer[38];
    const int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        return {};
    }

    /*
     * Both supported files contain one short ASCII line.
     */
    const auto count = read(descriptor, buffer, sizeof(buffer));
    close(descriptor);
    if (count <= 0) {
        return {};
    }
    return Detail::ParseId({buffer, static_cast<std::size_t>(count - (buffer[count - 1] == '\n'))});
}
}

/**
 * @brief Requires both native identifiers and never substitutes a shared fallback.
 * @param product Permanent product namespace.
 * @param hash Synchronous SHA-256 provider.
 * @return Owned code or no value when host integration is required.
 */
std::optional<Code> Read(std::string_view product, Hash& hash) noexcept {
    /*
     * Some distributions restrict DMI access. Leave enrollment to the host in that case.
     */
    const auto installation = ReadFileId("/etc/machine-id");
    const auto device       = ReadFileId("/sys/class/dmi/id/product_uuid");
    if (!device || !installation) {
        return {};
    }
    return Derive(product, *device, *installation, hash);
}

#if defined(XOS_HARDWARE_CODE_LINUX_TPM)
/**
 * @brief Obtains the installation half of the TPM-bound request without elevated access.
 * @param product Permanent product namespace.
 * @return Product-specific installation digest or no value on read failure.
 */
std::optional<Code> Detail::ReadLinuxInstallation(std::string_view product) noexcept {
    /*
     * The separate TPM proof provides hardware identity even on systems without DMI.
     */
    const auto id = ReadFileId("/etc/machine-id");
    if (!id) {
        return {};
    }
    return FromInstallation(product, *id, ComputeSha256);
}
#endif
}
