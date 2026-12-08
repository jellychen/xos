/**
 * @file ecdh.h
 * @brief Stateful elliptic-curve Diffie-Hellman and SEC 1 point encoding.
 */

#ifndef XOS_CRYPTO_ECDH_H
#define XOS_CRYPTO_ECDH_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_ECDH
#include "bytes.h"

#include <memory>

namespace XOS::Crypto {

/**
 * @brief SEC 1 elliptic-curve point output format.
 */
enum class PointFormat {
    COMPRESSED   = 2,  // X coordinate and the sign of Y.
    UNCOMPRESSED = 4,  // Full X and Y coordinates.
    HYBRID       = 6   // Full coordinates and the sign of Y.
};

/**
 * @brief Owns an EC key for elliptic-curve agreement on one thread at a time.
 */
class ECDH {
public:

    /**
     * @brief Selects the named curve for the local key and any peers.
     * @param curve Named OpenSSL EC group.
     */
    explicit ECDH(std::string_view curve);
    ~ECDH();
    ECDH(ECDH&&) noexcept;
    ECDH& operator=(ECDH&&) noexcept;

    /**
     * @brief Generates a new EC key and returns its public point.
     * @param format SEC 1 point representation.
     * @return Encoded public key.
     */
    [[nodiscard]] Bytes GenerateKeys(PointFormat format = PointFormat::UNCOMPRESSED);

    /**
     * @brief Computes a shared secret after validating the peer point.
     * @param otherPublicKey SEC 1 peer point.
     * @return Fixed-width shared X coordinate.
     */
    [[nodiscard]] Bytes ComputeSecret(ByteView otherPublicKey) const;

    /**
     * @brief Retrieves the public point.
     * @param format SEC 1 point representation.
     * @return Encoded public point.
     */
    [[nodiscard]] Bytes GetPublicKey(PointFormat format = PointFormat::UNCOMPRESSED) const;

    /**
     * @brief Retrieves the private scalar without leading zeros.
     * @return Big-endian private key.
     */
    [[nodiscard]] Bytes GetPrivateKey() const;

    /**
     * @brief Sets a validated scalar and derives its corresponding public point.
     * @param key Big-endian private scalar.
     * @return This agreement object.
     */
    ECDH& SetPrivateKey(ByteView key);

    /**
     * @brief Sets a validated public point.
     * @param key SEC 1 public point.
     * @return This agreement object.
     */
    ECDH& SetPublicKey(ByteView key);

    /**
     * @brief Converts a validated SEC 1 point between encodings.
     * @param key SEC 1 point.
     * @param curve Named OpenSSL EC group.
     * @param format Requested output format.
     * @return Encoded point.
     */
    [[nodiscard]] static Bytes ConvertKey(
        ByteView         key,
        std::string_view curve,
        PointFormat      format = PointFormat::UNCOMPRESSED);

private:

    struct State;
    std::unique_ptr<State> state_;  // Owns the group and key components.

    /**
     * @brief Checks that the object owns an active context.
     * @return Current backend state.
     */
    [[nodiscard]] State& GetState() const;
};

}  // namespace XOS::Crypto
#endif

#endif
