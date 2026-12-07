/**
 * @file ssh-crypto.h
 * @brief Supplies Windows CNG primitives for the SSH transport.
 */

#ifndef XOS_SERVICE_BACKEND_WINDOWS_SSH_CRYPTO_H
#define XOS_SERVICE_BACKEND_WINDOWS_SSH_CRYPTO_H

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include <windows.h>
#include <bcrypt.h>
#include <ncrypt.h>

namespace XOS::Service::Detail {

/**
 * @brief Borrowed Windows host-key handle.
 */
struct SshHostKey {
    /**
     * @brief Borrowed persisted or PKCS#12 key, when selected.
     */
    NCRYPT_KEY_HANDLE certificate_ = 0;

    /**
     * @brief Borrowed in-memory private key imported from PEM, when selected.
     */
    BCRYPT_KEY_HANDLE pem_ = nullptr;
};

/**
 * @brief Owns the CNG traffic keys and CTR counters of an SSH session.
 */
class SshCrypto final {
public:

    /**
     * @brief Release CNG handles and clear key material retained in memory.
     */
    ~SshCrypto();

    /**
     * @brief Fill an already-sized buffer with system random bytes.
     * @param bytes Destination.
     * @return True if filled successfully.
     */
    static bool Random(std::string& bytes);

    /**
     * @brief Export a P-256 host public point.
     * @param key Borrowed ECDSA private-key handle.
     * @return Uncompressed SEC1 point, or an empty string on failure.
     */
    static std::string Public(SshHostKey key);

    /**
     * @brief Generate an ephemeral ECDH key and derive the shared secret.
     * @param peer Uncompressed peer P-256 point.
     * @param point Receives the local uncompressed point on success.
     * @return Big-endian 32-byte secret, or an empty string on failure.
     */
    static std::string Exchange(std::string_view peer, std::string& point);

    /**
     * @brief Sign the exchange hash with the host's ECDSA P-256 key.
     * @param key Borrowed host-key handle.
     * @param hash SSH exchange hash to sign as a message.
     * @return SSH-formatted ECDSA signature, or an empty string on failure.
     */
    static std::string Sign(SshHostKey key, std::string_view hash);

    /**
     * @brief Compute a SHA-256 digest.
     * @param bytes Borrowed input.
     * @return Binary digest, or an empty string on failure.
     */
    static std::string Hash(std::string_view bytes);

    /**
     * @brief Derive SSH traffic keys, IVs and authentication keys.
     * @param secret Encoded SSH mpint shared secret.
     * @param hash SSH exchange hash and session ID.
     * @return True on successful initialization.
     */
    bool Establish(std::string_view secret, std::string_view hash);

    /**
     * @brief Apply the directional AES-CTR cipher to whole blocks.
     * @param bytes Mutable bytes, in multiples of 16.
     * @param outgoing True when using the server-to-client direction.
     * @return True if every byte was transformed.
     */
    bool Crypt(std::string& bytes, bool outgoing);

    /**
     * @brief Generate the MAC for an outgoing packet.
     * @param seq Packet sequence number.
     * @param packet Plaintext SSH packet.
     * @return Binary MAC, or an empty string on failure.
     */
    std::string Tag(std::uint32_t seq, std::string_view packet) const;

    /**
     * @brief Validate the MAC of an incoming packet.
     * @param seq Packet sequence number.
     * @param packet Decrypted packet.
     * @param tag Received MAC.
     * @return True when the complete MAC matches.
     */
    bool Verify(std::uint32_t seq, std::string_view packet, std::string_view tag) const;

private:

    /**
     * @brief Providers kept open for the traffic keys and each packet MAC.
     */
    BCRYPT_ALG_HANDLE aes_  = nullptr;
    BCRYPT_ALG_HANDLE hmac_ = nullptr;

    /**
     * @brief Directional traffic keys used to encrypt counter blocks.
     */
    BCRYPT_KEY_HANDLE rx_ = nullptr;
    BCRYPT_KEY_HANDLE tx_ = nullptr;

    /**
     * @brief Next big-endian counter value for each traffic direction.
     */
    std::array<unsigned char, 16> rx_iv_{};
    std::array<unsigned char, 16> tx_iv_{};

    /**
     * @brief Directional HMAC-SHA256 keys.
     */
    std::string rx_mac_;
    std::string tx_mac_;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_WINDOWS_SSH_CRYPTO_H
