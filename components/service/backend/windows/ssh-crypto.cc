/**
 * @file ssh-crypto.cc
 * @brief Implements SSH cryptographic operations through Windows CNG.
 */

#include "ssh-crypto.h"

#include "../../protocol/ssh/wire.h"
#include "../../../../common/functional/scope-exit.h"

#include <algorithm>
#include <cstring>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Size in bytes of a P-256 coordinate and SHA-256 output.
 */
constexpr ULONG kCoordinateSize = 32;

/**
 * @brief Convert a fixed-width CNG public blob to an uncompressed SEC1 point.
 * @param bytes Native blob consisting of a header and two P-256 coordinates.
 * @param magic Expected native key type.
 * @return Uncompressed point or an empty string on mismatch.
 */
std::string PublicPoint(std::string_view bytes, ULONG magic) {
    BCRYPT_ECCKEY_BLOB blob{};
    if (bytes.size() != sizeof(blob) + 2 * kCoordinateSize) {
        return {};
    }
    std::memcpy(&blob, bytes.data(), sizeof(blob));
    if (blob.dwMagic != magic || blob.cbKey != kCoordinateSize) {
        return {};
    }
    std::string point(1, '\x04');
    point.append(bytes.substr(sizeof(blob)));
    return point;
}

/**
 * @brief Hash one or two regions with an open SHA-256 provider.
 * @param algorithm Open hash or HMAC provider.
 * @param key Borrowed HMAC key, empty for a normal hash.
 * @param first First data region.
 * @param second Optional second data region.
 * @return Binary digest or an empty string on failure.
 */
std::string Digest(
    BCRYPT_ALG_HANDLE algorithm,
    std::string_view  key,
    std::string_view  first,
    std::string_view  second = {}) {
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(
            algorithm,
            &hash,
            nullptr,
            0,
            reinterpret_cast<PUCHAR>(const_cast<char*>(key.data())),
            static_cast<ULONG>(key.size()),
            0) < 0) {
        return {};
    }
    Common::ScopeExit release([&]() noexcept { BCryptDestroyHash(hash); });
    for (const auto part : {first, second}) {
        if (!part.empty() && BCryptHashData(
                                 hash,
                                 reinterpret_cast<PUCHAR>(const_cast<char*>(part.data())),
                                 static_cast<ULONG>(part.size()),
                                 0) < 0) {
            return {};
        }
    }
    std::string output(kCoordinateSize, '\0');
    if (BCryptFinishHash(hash, reinterpret_cast<PUCHAR>(output.data()), kCoordinateSize, 0) < 0) {
        return {};
    }
    return output;
}

/**
 * @brief Authenticate an SSH packet together with its wire sequence number.
 * @param algorithm Open HMAC-SHA256 provider.
 * @param key Directional HMAC key.
 * @param sequence Packet sequence number.
 * @param packet Plaintext SSH packet.
 * @return Binary MAC or an empty string on failure.
 */
std::string PacketMac(
    BCRYPT_ALG_HANDLE algorithm,
    std::string_view  key,
    std::uint32_t     sequence,
    std::string_view  packet) {
    std::string prefix;
    PutSsh32(prefix, sequence);
    return Digest(algorithm, key, prefix, packet);
}

}  // namespace

/**
 * @brief Destroy session keys before releasing the shared algorithm handles.
 */
SshCrypto::~SshCrypto() {
    for (const auto key : {rx_, tx_}) {
        if (key != nullptr) {
            BCryptDestroyKey(key);
        }
    }
    for (const auto provider : {aes_, hmac_}) {
        if (provider != nullptr) {
            BCryptCloseAlgorithmProvider(provider, 0);
        }
    }
    SecureZeroMemory(rx_mac_.data(), rx_mac_.size());
    SecureZeroMemory(tx_mac_.data(), tx_mac_.size());
}

/**
 * @brief Fill an already-sized output buffer with CNG random bytes.
 * @param bytes Destination.
 * @return True on success.
 */
bool SshCrypto::Random(std::string& bytes) {
    return BCryptGenRandom(
               nullptr,
               reinterpret_cast<PUCHAR>(bytes.data()),
               static_cast<ULONG>(bytes.size()),
               BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0;
}

/**
 * @brief Export the host's ECDSA P-256 public key in wire format.
 * @param key Borrowed CNG key.
 * @return Uncompressed SEC1 point or an empty string.
 */
std::string SshCrypto::Public(SshHostKey key) {
    std::array<unsigned char, sizeof(BCRYPT_ECCKEY_BLOB) + 2 * kCoordinateSize> blob{};
    ULONG                                                                       written = 0;
    const auto                                                                  status =
        key.pem_ != nullptr
                                                                             ? BCryptExportKey(
                  key.pem_, nullptr, BCRYPT_ECCPUBLIC_BLOB, blob.data(), blob.size(), &written, 0)
                                                                             : NCryptExportKey(
                  key.certificate_,
                  0,
                  BCRYPT_ECCPUBLIC_BLOB,
                  nullptr,
                  blob.data(),
                  blob.size(),
                  &written,
                  0);
    if (status != 0 || written != blob.size()) {
        return {};
    }
    return PublicPoint(
        {reinterpret_cast<const char*>(blob.data()), blob.size()}, BCRYPT_ECDSA_PUBLIC_P256_MAGIC);
}

/**
 * @brief Derive the raw shared point using the P-256 ECDH provider.
 * @param peer Uncompressed remote point.
 * @param point Receives the local uncompressed public point.
 * @return Big-endian shared secret or an empty string on failure.
 */
std::string SshCrypto::Exchange(std::string_view peer, std::string& point) {
    if (peer.size() != 1 + 2 * kCoordinateSize || peer.front() != '\x04') {
        return {};
    }
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_ECDH_P256_ALGORITHM, nullptr, 0) < 0) {
        return {};
    }
    Common::ScopeExit close([&]() noexcept { BCryptCloseAlgorithmProvider(algorithm, 0); });

    // ImportKeyPair validates the peer point for the selected curve.
    const BCRYPT_ECCKEY_BLOB header{BCRYPT_ECDH_PUBLIC_P256_MAGIC, kCoordinateSize};
    std::array<unsigned char, sizeof(header) + 2 * kCoordinateSize> blob{};
    std::memcpy(blob.data(), &header, sizeof(header));
    std::memcpy(blob.data() + sizeof(header), peer.data() + 1, peer.size() - 1);
    BCRYPT_KEY_HANDLE remote = nullptr;
    BCRYPT_KEY_HANDLE local  = nullptr;
    Common::ScopeExit destroyKeys([&]() noexcept {
        for (const auto key : {remote, local}) {
            if (key != nullptr) {
                BCryptDestroyKey(key);
            }
        }
    });
    if (BCryptImportKeyPair(
            algorithm, nullptr, BCRYPT_ECCPUBLIC_BLOB, &remote, blob.data(), blob.size(), 0) < 0 ||
        BCryptGenerateKeyPair(algorithm, &local, 256, 0) < 0 ||
        BCryptFinalizeKeyPair(local, 0) < 0) {
        return {};
    }
    ULONG written = 0;
    if (BCryptExportKey(
            local, nullptr, BCRYPT_ECCPUBLIC_BLOB, blob.data(), blob.size(), &written, 0) < 0 ||
        written != blob.size()) {
        return {};
    }
    auto localPoint = PublicPoint(
        {reinterpret_cast<const char*>(blob.data()), blob.size()}, BCRYPT_ECDH_PUBLIC_P256_MAGIC);
    BCRYPT_SECRET_HANDLE agreement = nullptr;
    if (localPoint.empty() || BCryptSecretAgreement(local, remote, &agreement, 0) < 0) {
        return {};
    }
    Common::ScopeExit destroySecret([&]() noexcept { BCryptDestroySecret(agreement); });

    std::string secret(kCoordinateSize, '\0');
    if (BCryptDeriveKey(
            agreement,
            BCRYPT_KDF_RAW_SECRET,
            nullptr,
            reinterpret_cast<PUCHAR>(secret.data()),
            kCoordinateSize,
            &written,
            0) < 0 ||
        (written == 0 || written > kCoordinateSize)) {
        return {};
    }
    // CNG exposes this secret in little-endian, whereas the SSH mpint is big-endian.
    std::ranges::reverse(secret);
    point = std::move(localPoint);
    return secret;
}

/**
 * @brief Sign the SHA-256 digest of the SSH exchange hash and encode the two signature coordinates.
 * @param key Borrowed CNG key.
 * @param hash Exchange hash, signed as a message.
 * @return SSH ECDSA signature bytes or an empty string on failure.
 */
std::string SshCrypto::Sign(SshHostKey key, std::string_view hash) {
    auto                                           digest = Hash(hash);
    std::array<unsigned char, 2 * kCoordinateSize> signature{};
    ULONG                                          written = 0;
    if (digest.size() != kCoordinateSize) {
        return {};
    }
    auto*      data   = reinterpret_cast<PUCHAR>(digest.data());
    const auto status = key.pem_ != nullptr ? BCryptSignHash(
                                                  key.pem_,
                                                  nullptr,
                                                  data,
                                                  kCoordinateSize,
                                                  signature.data(),
                                                  signature.size(),
                                                  &written,
                                                  0)
                                            : NCryptSignHash(
                                                  key.certificate_,
                                                  nullptr,
                                                  data,
                                                  kCoordinateSize,
                                                  signature.data(),
                                                  signature.size(),
                                                  &written,
                                                  0);
    if (status != 0 || written != signature.size()) {
        return {};
    }
    const std::string_view coordinates(reinterpret_cast<const char*>(signature.data()), written);
    std::string            pair;
    PutSshInteger(pair, coordinates.substr(0, kCoordinateSize));
    PutSshInteger(pair, coordinates.substr(kCoordinateSize));
    std::string result;
    PutSshString(result, "ecdsa-sha2-nistp256");
    PutSshString(result, pair);
    return result;
}

/**
 * @brief Hash one region with the system SHA-256 provider.
 * @param bytes Borrowed input bytes.
 * @return Binary digest or an empty string on failure.
 */
std::string SshCrypto::Hash(std::string_view bytes) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        return {};
    }
    Common::ScopeExit close([&]() noexcept { BCryptCloseAlgorithmProvider(algorithm, 0); });
    return Digest(algorithm, {}, bytes);
}

/**
 * @brief Initialize SSH AES-CTR and HMAC traffic directions.
 * @param secret Encoded SSH mpint shared secret.
 * @param hash SSH exchange hash and initial session ID.
 * @return True when all directional keys are installed.
 */
bool SshCrypto::Establish(std::string_view secret, std::string_view hash) {
    if (BCryptOpenAlgorithmProvider(&aes_, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0 ||
        BCryptSetProperty(
            aes_,
            BCRYPT_CHAINING_MODE,
            reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_ECB)),
            sizeof(BCRYPT_CHAIN_MODE_ECB),
            0) < 0 ||
        BCryptOpenAlgorithmProvider(
            &hmac_, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0) {
        return false;
    }

    std::string material(secret);
    material.append(hash).push_back('\0');
    material.append(hash);
    Common::ScopeExit clear([&]() noexcept { SecureZeroMemory(material.data(), material.size()); });
    for (char letter = 'A'; letter <= 'F'; ++letter) {
        material[secret.size() + hash.size()] = letter;
        auto              output              = Hash(material);
        Common::ScopeExit clearOutput(
            [&]() noexcept { SecureZeroMemory(output.data(), output.size()); });
        if (output.size() != kCoordinateSize) {
            return false;
        }
        if (letter <= 'B') {
            auto& counter = letter == 'A' ? rx_iv_ : tx_iv_;
            std::copy_n(output.begin(), counter.size(), counter.begin());
        } else if (letter <= 'D') {
            auto& key = letter == 'C' ? rx_ : tx_;
            if (BCryptGenerateSymmetricKey(
                    aes_, &key, nullptr, 0, reinterpret_cast<PUCHAR>(output.data()), 16, 0) < 0) {
                return false;
            }
        } else {
            (letter == 'E' ? rx_mac_ : tx_mac_) = output;
        }
    }
    return true;
}

/**
 * @brief Generate and apply an AES counter keystream in one CNG operation.
 * @param bytes Mutable complete AES blocks.
 * @param outgoing Select the server-to-client direction.
 * @return True on success.
 */
bool SshCrypto::Crypt(std::string& bytes, bool outgoing) {
    auto& counter = outgoing ? tx_iv_ : rx_iv_;
    if (bytes.empty()) {
        return true;
    }
    if (bytes.size() % counter.size() != 0) {
        return false;
    }
    std::string       stream(bytes.size(), '\0');
    Common::ScopeExit clear([&]() noexcept { SecureZeroMemory(stream.data(), stream.size()); });
    for (std::size_t offset = 0; offset < stream.size(); offset += counter.size()) {
        std::memcpy(stream.data() + offset, counter.data(), counter.size());
        for (std::size_t digit = counter.size(); digit != 0; --digit) {
            if (++counter[digit - 1] != 0) {
                break;
            }
        }
    }
    auto*      data    = reinterpret_cast<PUCHAR>(stream.data());
    const auto size    = static_cast<ULONG>(stream.size());
    ULONG      written = 0;
    if (BCryptEncrypt(
            outgoing ? tx_ : rx_, data, size, nullptr, nullptr, 0, data, size, &written, 0) < 0 ||
        written != size) {
        return false;
    }
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        bytes[index] ^= stream[index];
    }
    return true;
}

/**
 * @brief Generate this side's packet authenticator before encryption.
 * @param seq Packet sequence number.
 * @param packet Plaintext packet.
 * @return Binary tag, or an empty string on failure.
 */
std::string SshCrypto::Tag(std::uint32_t seq, std::string_view packet) const {
    return PacketMac(hmac_, tx_mac_, seq, packet);
}

/**
 * @brief Check a received packet MAC without data-dependent early exit.
 * @param seq Packet sequence number.
 * @param packet Decrypted packet.
 * @param tag Received authentication tag.
 * @return True when all authentication bytes match.
 */
bool SshCrypto::Verify(std::uint32_t seq, std::string_view packet, std::string_view tag) const {
    const auto expected = PacketMac(hmac_, rx_mac_, seq, packet);
    if (tag.size() != kCoordinateSize || expected.size() != kCoordinateSize) {
        return false;
    }
    unsigned difference = 0;
    for (std::size_t index = 0; index < tag.size(); ++index) {
        difference |= static_cast<unsigned char>(tag[index] ^ expected[index]);
    }
    return difference == 0;
}

}  // namespace XOS::Service::Detail
