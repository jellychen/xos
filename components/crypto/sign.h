/**
 * @file sign.h
 * @brief Incremental signing of digest-based signature algorithms.
 */

#ifndef XOS_CRYPTO_SIGN_H
#define XOS_CRYPTO_SIGN_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_SIGNATURE && XOS_CRYPTO_HAS_HASH
#include "hash.h"
#include "signature.h"

namespace XOS::Crypto {

/**
 * @brief Digests fragments before signing exactly once with a supplied private key.
 */
class Sign {
public:

    /**
     * @brief Starts accumulating a message for signing.
     * @param algorithm Digest name.
     */
    explicit Sign(std::string_view algorithm) : algorithm_(algorithm), hash_(algorithm) {
    }

    /**
     * @brief Appends a message fragment.
     * @param data Message fragment.
     * @return This signing context.
     */
    Sign& Update(ByteView data) {
        hash_.Update(data);
        return *this;
    }

    /**
     * @brief Finalizes the digest and signs it.
     * @param key Signing private key.
     * @param options Signature options.
     * @return Encoded signature.
     */
    [[nodiscard]] Bytes Final(const KeyObject& key, const SignatureOptions& options = {}) {
        return Detail::SignDigest(algorithm_, hash_.Digest(), key, options);
    }

private:

    std::string algorithm_;  // Digest name required by the signing provider.
    Hash        hash_;       // Incremental digest state.
};

}  // namespace XOS::Crypto
#endif

#endif
