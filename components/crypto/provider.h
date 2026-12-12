/**
 * @file provider.h
 * @brief OpenSSL-backed algorithm discovery and process configuration.
 */

#ifndef XOS_CRYPTO_PROVIDER_H
#define XOS_CRYPTO_PROVIDER_H

#include "crypto-features.h"

#if !XOS_CRYPTO_FREESTANDING

#include "cipher-info.h"

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace XOS::Crypto {

/**
 * @brief Returns available cipher names and aliases from loaded providers.
 * @return Sorted lowercase names, or an empty list when the corresponding group is disabled.
 */
[[nodiscard]] std::vector<std::string> GetCiphers();

/**
 * @brief Returns available digest names and aliases from loaded providers.
 * @return Sorted lowercase names, or an empty list when the corresponding group is disabled.
 */
[[nodiscard]] std::vector<std::string> GetHashes();

/**
 * @brief Returns available MAC names from loaded providers.
 * @return Sorted lowercase names, or an empty list when the corresponding group is disabled.
 */
[[nodiscard]] std::vector<std::string> GetMacs();

/**
 * @brief Lists built-in short names for elliptic curves.
 * @return Sorted EC group names, or an empty list when the ECDH group is disabled.
 */
[[nodiscard]] std::vector<std::string> GetCurves();

/**
 * @brief Looks up a cipher and optionally checks proposed key and IV lengths.
 * @param name OpenSSL cipher name.
 * @param keyLength Proposed key length in bytes.
 * @param ivLength Proposed IV length in bytes.
 * @return Cipher properties or an empty result.
 */
[[nodiscard]] std::optional<CipherInfo> GetCipherInfo(
    std::string_view   name,
    std::optional<int> keyLength = {},
    std::optional<int> ivLength  = {});

/**
 * @brief Looks up a cipher by numeric OpenSSL identifier.
 * @param nid Cipher identifier.
 * @param keyLength Proposed key length in bytes.
 * @param ivLength Proposed IV length in bytes.
 * @return Cipher properties or an empty result.
 */
[[nodiscard]] std::optional<CipherInfo>
GetCipherInfo(int nid, std::optional<int> keyLength = {}, std::optional<int> ivLength = {});

#if XOS_CRYPTO_HAS_BACKEND

/**
 * @brief Reads the default OpenSSL library context's FIPS property setting.
 * @return True if FIPS selection is enabled.
 */
[[nodiscard]] bool GetFips() noexcept;

/**
 * @brief Changes FIPS property selection process-wide. Call only during coordinated startup.
 * @param enabled True to require a configured FIPS provider.
 */
void SetFips(bool enabled);

/**
 * @brief Selects a registered legacy OpenSSL ENGINE during coordinated host startup.
 * @param name Engine identifier known to OpenSSL.
 * @param flags OpenSSL ENGINE method bits to configure.
 */
void SetEngine(std::string_view name, unsigned int flags = 0xffffu);

/**
 * @brief Reads current OpenSSL secure heap allocation bytes.
 * @return Used bytes, or zero if the secure heap is unavailable.
 */
[[nodiscard]] std::size_t SecureHeapUsed() noexcept;

#endif  // XOS_CRYPTO_HAS_BACKEND

}  // namespace XOS::Crypto

#endif  // !XOS_CRYPTO_FREESTANDING

#endif
