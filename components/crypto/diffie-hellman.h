/**
 * @file diffie-hellman.h
 * @brief Stateful finite-field Diffie-Hellman agreement.
 */

#ifndef XOS_CRYPTO_DIFFIE_HELLMAN_H
#define XOS_CRYPTO_DIFFIE_HELLMAN_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_DIFFIE_HELLMAN
#include "bytes.h"

#include <memory>

namespace XOS::Crypto {

/**
 * @brief Owns classic DH parameters and a writable key pair. Use on one thread at a time.
 */
class DiffieHellman {
public:

    /**
     * @brief Generates parameters using the requested bit length and generator.
     * @param bits Size of the prime in bits.
     * @param generator Integer generator, at least two.
     */
    explicit DiffieHellman(int bits, unsigned int generator = 2);

    /**
     * @brief Uses supplied DH parameters.
     * @param prime Unsigned big-endian prime.
     * @param generator Unsigned big-endian generator, defaulting to two if empty.
     */
    explicit DiffieHellman(ByteView prime, ByteView generator = {});

    /**
     * @brief Loads a predefined MODP group.
     * @param group Group name from modp1, modp2, modp5, modp14 through modp18.
     */
    explicit DiffieHellman(std::string_view group);
    ~DiffieHellman();
    DiffieHellman(DiffieHellman&&) noexcept;
    DiffieHellman& operator=(DiffieHellman&&) noexcept;

    /**
     * @brief Creates a key pair using the configured parameters.
     * @return Unsigned big-endian public key.
     */
    [[nodiscard]] Bytes GenerateKeys();

    /**
     * @brief Computes the padded secret for a valid peer public key.
     * @param otherPublicKey Peer key in unsigned big-endian format.
     * @return Shared secret padded to the prime size.
     */
    [[nodiscard]] Bytes ComputeSecret(ByteView otherPublicKey) const;

    /**
     * @brief Retrieves the modulus.
     * @return Unsigned big-endian prime.
     */
    [[nodiscard]] Bytes GetPrime() const;

    /**
     * @brief Retrieves the generator.
     * @return Unsigned big-endian generator.
     */
    [[nodiscard]] Bytes GetGenerator() const;

    /**
     * @brief Retrieves the public key.
     * @return Unsigned big-endian public key.
     */
    [[nodiscard]] Bytes GetPublicKey() const;

    /**
     * @brief Retrieves the private key.
     * @return Unsigned big-endian private key.
     */
    [[nodiscard]] Bytes GetPrivateKey() const;

    /**
     * @brief Replaces the public key component for explicitly supplied parameters.
     * @param key Unsigned big-endian public key.
     * @return This agreement object.
     */
    DiffieHellman& SetPublicKey(ByteView key);

    /**
     * @brief Replaces the private key component for explicitly supplied parameters.
     * @param key Unsigned big-endian private key.
     * @return This agreement object.
     */
    DiffieHellman& SetPrivateKey(ByteView key);

    /**
     * @brief Returns the verification flags recorded when the parameters were initialized.
     * @return Bitmask of OpenSSL DH parameter checks.
     */
    [[nodiscard]] int VerifyError() const;

private:

    struct State;
    std::unique_ptr<State> state_;  // Owned parameters, key and verification results.

    /**
     * @brief Checks that the object still owns an agreement context.
     * @return Owned state by reference.
     */
    [[nodiscard]] State& GetState() const;

    /**
     * @brief Stores the DH parameter validation flags.
     */
    void CheckParameters();
};

}  // namespace XOS::Crypto
#endif

#endif
