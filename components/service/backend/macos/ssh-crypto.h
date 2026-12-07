/**
 * @file ssh-crypto.h
 * @brief Supplies Apple system ECDH, ECDSA, AES-CTR and HMAC to the SSH transport.
 */

#ifndef XOS_SERVICE_BACKEND_MACOS_SSH_CRYPTO_H
#define XOS_SERVICE_BACKEND_MACOS_SSH_CRYPTO_H

#include <string>
#include <string_view>

#include <CommonCrypto/CommonCrypto.h>
#include <Security/Security.h>

namespace XOS::Service::Detail {

/**
 * @brief Borrowed Apple host-key handle.
 */
using SshHostKey = SecKeyRef;

/**
 * @brief Keeps session traffic keys and performs the negotiated algorithms.
 */
class SshCrypto final {
public:

    /**
     * @brief Release encrypted traffic state.
     */
    ~SshCrypto();

    /**
     * @brief Fill a mutable buffer with bytes from the system CSPRNG.
     * @param bytes Output buffer.
     * @return True on success.
     */
    static bool Random(std::string& bytes);

    /**
     * @brief Export an uncompressed SEC1 public point for a private key.
     * @param key Borrowed P-256 private key.
     * @return 65-byte public point on success.
     */
    static std::string Public(SecKeyRef key);

    /**
     * @brief Derive an ephemeral P-256 shared secret.
     * @param peer Borrowed uncompressed public point.
     * @param point Receives the server's ephemeral public point.
     * @return Raw X coordinate of the shared point or empty on failure.
     */
    static std::string Exchange(std::string_view peer, std::string& point);

    /**
     * @brief Sign a SHA-256 exchange hash with the fixed SSH host identity.
     * @param key Borrowed P-256 identity.
     * @param hash 32-byte SHA-256 digest.
     * @return SSH ECDSA signature blob or empty on failure.
     */
    static std::string Sign(SecKeyRef key, std::string_view hash);

    /**
     * @brief Compute a SHA-256 digest.
     * @param bytes Borrowed input.
     * @return Binary 32-byte hash.
     */
    static std::string Hash(std::string_view bytes);

    /**
     * @brief Derive traffic IVs, keys and MAC keys from the exchange.
     * @param secret SSH-encoded mpint K.
     * @param hash First and current exchange hash H.
     * @return True when both directions are ready.
     */
    bool Establish(std::string_view secret, std::string_view hash);

    /**
     * @brief Advance one directional AES-CTR stream in place.
     * @param bytes Borrowed mutable ciphertext or plaintext.
     * @param outgoing Select server-to-client keys.
     * @return True on success.
     */
    bool Crypt(std::string& bytes, bool outgoing);

    /**
     * @brief Append the outgoing packet MAC.
     * @param seq Packet sequence number.
     * @param packet Plaintext binary packet.
     * @return Binary 32-byte tag.
     */
    std::string Tag(std::uint32_t seq, std::string_view packet) const;

    /**
     * @brief Verify the packet tag before processing any decrypted contents.
     * @param seq Expected packet sequence number.
     * @param packet Decrypted packet.
     * @param tag Borrowed 32-byte packet tag.
     * @return True if the tag matches.
     */
    bool Verify(std::uint32_t seq, std::string_view packet, std::string_view tag) const;

private:

    /**
     * @brief Incoming AES-CTR state.
     */
    CCCryptorRef rx_ = nullptr;
    /**
     * @brief Outgoing AES-CTR state.
     */
    CCCryptorRef tx_ = nullptr;
    /**
     * @brief Incoming HMAC-SHA256 key.
     */
    std::string rx_mac_;
    /**
     * @brief Outgoing HMAC-SHA256 key.
     */
    std::string tx_mac_;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_MACOS_SSH_CRYPTO_H
