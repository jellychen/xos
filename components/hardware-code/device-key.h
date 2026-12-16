/**
 * @file device-key.h
 * @brief Internal contract for non-exportable platform signing keys.
 */

#ifndef XOS_HARDWARE_CODE_DEVICE_KEY_H
#define XOS_HARDWARE_CODE_DEVICE_KEY_H

#include "hardware-code.h"

namespace XOS::HardwareCode::Detail {

#if defined(XOS_HARDWARE_CODE_LINUX_TPM)
/**
 * @brief Binds the TPM key to the Linux installation without requiring privileged DMI reads.
 * @param product Permanent product namespace.
 * @return Installation digest or no value if machine-id is unavailable.
 */
[[nodiscard]] std::optional<Code> ReadLinuxInstallation(std::string_view product) noexcept;
#endif

/**
 * @brief Proves possession by signing and verifying a fresh local random challenge.
 * @param scope Product digest used to isolate key names.
 * @param enroll Allow key creation only during explicit enrollment.
 * @return SHA-256 of the proven public key, or no value on any error.
 */
[[nodiscard]] std::optional<Code> ProveKey(const Code& scope, bool enroll) noexcept;

}
#endif
