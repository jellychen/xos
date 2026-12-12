/**
 * @file certificate.h
 * @brief Legacy browser SPKAC operations.
 */

#ifndef XOS_CRYPTO_CERTIFICATE_H
#define XOS_CRYPTO_CERTIFICATE_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_BACKEND

#include "bytes.h"

namespace XOS::Crypto {

/**
 * @brief Extracts and verifies legacy Signed Public Key and Challenge data.
 */
class Certificate {
public:

    /**
     * @brief Exports the SPKAC challenge.
     * @param spkac Base64 SPKAC data.
     * @return Challenge bytes or an empty buffer if parsing fails.
     */
    [[nodiscard]] static Bytes ExportChallenge(std::string_view spkac);

    /**
     * @brief Extracts the SPKAC public key.
     * @param spkac Base64 SPKAC data.
     * @return PEM public key bytes or an empty buffer if parsing fails.
     */
    [[nodiscard]] static Bytes ExportPublicKey(std::string_view spkac);

    /**
     * @brief Verifies the SPKAC signature.
     * @param spkac Base64 SPKAC data.
     * @return True for a valid signature.
     */
    [[nodiscard]] static bool VerifySpkac(std::string_view spkac);
};

}  // namespace XOS::Crypto

#endif  // XOS_CRYPTO_HAS_BACKEND

#endif
