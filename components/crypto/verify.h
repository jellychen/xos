/**
 * @file verify.h
 * @brief Incremental verification of digest-based signature algorithms.
 */

#ifndef XOS_CRYPTO_VERIFY_H
#define XOS_CRYPTO_VERIFY_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_SIGNATURE && XOS_CRYPTO_HAS_HASH
#include "hash.h"
#include "signature.h"

namespace XOS::Crypto {

/**
 * @brief Digests message fragments before verifying a signature.
 */
class Verify {
public:

    /**
     * @brief Starts accumulating the message.
     * @param algorithm Digest name.
     */
    explicit Verify(std::string_view algorithm) : algorithm_(algorithm), hash_(algorithm) {
    }

    /**
     * @brief Adds another fragment.
     * @param data Message fragment.
     * @return This verification context.
     */
    Verify& Update(ByteView data) {
        hash_.Update(data);
        return *this;
    }

    /**
     * @brief Finalizes verification with a supplied key and signature.
     * @param key Verification key.
     * @param signature Encoded signature.
     * @param options Signature options.
     * @return True for a valid signature.
     */
    [[nodiscard]] bool
    Final(const KeyObject& key, ByteView signature, const SignatureOptions& options = {}) {
        return Detail::VerifyDigest(algorithm_, hash_.Digest(), key, signature, options);
    }

private:

    std::string algorithm_;  // Digest name required by the verification provider.
    Hash        hash_;       // Incremental digest state.
};

}  // namespace XOS::Crypto
#endif

#endif
