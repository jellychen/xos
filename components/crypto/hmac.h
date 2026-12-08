/**
 * @file hmac.h
 * @brief Incremental keyed hashes.
 */

#ifndef XOS_CRYPTO_HMAC_H
#define XOS_CRYPTO_HMAC_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_MAC
#include "mac.h"

namespace XOS::Crypto {

/**
 * @brief Owns incremental HMAC state.
 */
class Hmac {
public:

    /**
     * @brief Starts HMAC with a provider digest and a binary key.
     * @param digest Digest name.
     * @param key Secret key bytes.
     */
    Hmac(std::string_view digest, ByteView key) : mac_("HMAC", key, digest) {
    }

    /**
     * @brief Authenticates the next message fragment.
     * @param data Message fragment.
     * @return This HMAC.
     */
    Hmac& Update(ByteView data) {
        mac_.Update(data);
        return *this;
    }

    /**
     * @brief Finalizes HMAC. Repeated calls return an empty buffer.
     * @return Raw authentication tag.
     */
    [[nodiscard]] Bytes Digest() {
        if (finalized_) {
            return {};
        }
        finalized_ = true;
        return mac_.Final();
    }

private:

    Mac  mac_;                // Active MAC implementation.
    bool finalized_ = false;  // Whether the digest has been consumed.
};

}  // namespace XOS::Crypto
#endif

#endif
