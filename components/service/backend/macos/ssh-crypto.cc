/**
 * @file ssh-crypto.cc
 * @brief Implements SSH cryptographic operations using Apple system primitives.
 */

#include "ssh-crypto.h"
#include "../../protocol/ssh/wire.h"

#include "../../../../common/functional/scope-exit.h"

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Copy encoded bytes from an owned Core Foundation buffer and release it.
 * @param data Owned buffer or null.
 * @return Copied bytes or an empty string.
 */
std::string CopyBytes(CFDataRef data) {
    if (data == nullptr) {
        return {};
    }
    Common::ScopeExit release([&]() noexcept { CFRelease(data); });
    return {
        reinterpret_cast<const char*>(CFDataGetBytePtr(data)),
        static_cast<std::size_t>(CFDataGetLength(data))};
}

/**
 * @brief Compute the SSH HMAC over the sequence number and the complete plaintext packet.
 * @param key Shared MAC key.
 * @param seq Directional packet sequence number.
 * @param packet Plaintext packet.
 * @return Binary HMAC-SHA256 tag.
 */
std::string Mac(std::string_view key, std::uint32_t seq, std::string_view packet) {
    std::string input;
    PutSsh32(input, seq);
    input.append(packet);
    std::string result(32, '\0');
    CCHmac(kCCHmacAlgSHA256, key.data(), key.size(), input.data(), input.size(), result.data());
    return result;
}

}  // namespace

/**
 * @brief Release native cipher contexts.
 */
SshCrypto::~SshCrypto() {
    if (rx_ != nullptr) {
        CCCryptorRelease(rx_);
    }
    if (tx_ != nullptr) {
        CCCryptorRelease(tx_);
    }
}

/**
 * @brief Fill a buffer using the system random source.
 * @param bytes Output byte storage.
 * @return Whether the full buffer was filled.
 */
bool SshCrypto::Random(std::string& bytes) {
    return SecRandomCopyBytes(
               kSecRandomDefault, bytes.size(), reinterpret_cast<std::uint8_t*>(bytes.data())) ==
           errSecSuccess;
}

/**
 * @brief Export the public point associated with an EC key.
 * @param key Borrowed private key.
 * @return Uncompressed SEC1 public point or an empty string.
 */
std::string SshCrypto::Public(SecKeyRef key) {
    const auto publicKey = SecKeyCopyPublicKey(key);
    if (publicKey == nullptr) {
        return {};
    }
    Common::ScopeExit release([&]() noexcept { CFRelease(publicKey); });
    auto              point = CopyBytes(SecKeyCopyExternalRepresentation(publicKey, nullptr));
    return point.size() == 65 && point.front() == '\x04' ? point : std::string{};
}

/**
 * @brief Import a peer point and derive a fresh P-256 ECDH secret.
 * @param peer Peer SEC1 public point.
 * @param point Output server SEC1 public point.
 * @return Raw ECDH secret or an empty string.
 */
std::string SshCrypto::Exchange(std::string_view peer, std::string& point) {
    if (peer.size() != 65 || peer.front() != '\x04') {
        return {};
    }
    const int  bits = 256;
    const auto size = CFNumberCreate(nullptr, kCFNumberIntType, &bits);
    if (size == nullptr) {
        return {};
    }
    Common::ScopeExit releaseSize([&]() noexcept { CFRelease(size); });
    const void*       keys[]{kSecAttrKeyType, kSecAttrKeySizeInBits, kSecAttrKeyClass};
    const void*       values[]{kSecAttrKeyTypeECSECPrimeRandom, size, kSecAttrKeyClassPublic};
    const auto        localOptions = CFDictionaryCreate(
        nullptr, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const auto peerOptions = CFDictionaryCreate(
        nullptr, keys, values, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const auto wire =
        CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(peer.data()), peer.size());
    Common::ScopeExit releaseOptions([&]() noexcept {
        if (localOptions != nullptr) {
            CFRelease(localOptions);
        }
        if (peerOptions != nullptr) {
            CFRelease(peerOptions);
        }
        if (wire != nullptr) {
            CFRelease(wire);
        }
    });
    if (localOptions == nullptr || peerOptions == nullptr || wire == nullptr) {
        return {};
    }
    const auto        local  = SecKeyCreateRandomKey(localOptions, nullptr);
    const auto        remote = SecKeyCreateWithData(wire, peerOptions, nullptr);
    Common::ScopeExit releaseKeys([&]() noexcept {
        if (local != nullptr) {
            CFRelease(local);
        }
        if (remote != nullptr) {
            CFRelease(remote);
        }
    });
    if (local == nullptr || remote == nullptr) {
        return {};
    }
    point              = Public(local);
    const auto options = CFDictionaryCreate(
        nullptr,
        nullptr,
        nullptr,
        0,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    if (point.empty() || options == nullptr) {
        if (options != nullptr) {
            CFRelease(options);
        }
        return {};
    }
    Common::ScopeExit releaseExchange([&]() noexcept { CFRelease(options); });
    return CopyBytes(SecKeyCopyKeyExchangeResult(
        local, kSecKeyAlgorithmECDHKeyExchangeStandard, remote, options, nullptr));
}

/**
 * @brief Convert the native DER ECDSA signature to the SSH pair of mpints.
 * @param key SSH host identity.
 * @param hash Exchange digest of exactly 32 bytes.
 * @return SSH signature blob.
 */
std::string SshCrypto::Sign(SecKeyRef key, std::string_view hash) {
    const auto digest =
        CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(hash.data()), hash.size());
    if (digest == nullptr) {
        return {};
    }
    Common::ScopeExit release([&]() noexcept { CFRelease(digest); });
    const auto        der = CopyBytes(SecKeyCreateSignature(
        key, kSecKeyAlgorithmECDSASignatureMessageX962SHA256, digest, nullptr));
    if (der.size() < 8 || der[0] != '\x30' ||
        static_cast<unsigned char>(der[1]) != der.size() - 2 || der[2] != '\x02') {
        return {};
    }
    const auto r = static_cast<unsigned char>(der[3]);
    if (r > 33 || r + 6U > der.size() || der[r + 4U] != '\x02') {
        return {};
    }
    const auto s = static_cast<unsigned char>(der[r + 5U]);
    if (s > 33 || r + s + 6U != der.size()) {
        return {};
    }
    std::string pair;
    PutSshInteger(pair, std::string_view(der).substr(4, r));
    PutSshInteger(pair, std::string_view(der).substr(r + 6, s));
    std::string result;
    PutSshString(result, "ecdsa-sha2-nistp256");
    PutSshString(result, pair);
    return result;
}

/**
 * @brief Hash one exchange transcript or KDF input.
 * @param bytes Borrowed input data.
 * @return Binary SHA-256 result.
 */
std::string SshCrypto::Hash(std::string_view bytes) {
    std::string hash(32, '\0');
    CC_SHA256(
        bytes.data(),
        static_cast<CC_LONG>(bytes.size()),
        reinterpret_cast<unsigned char*>(hash.data()));
    return hash;
}

/**
 * @brief Initialize the independent incoming and outgoing AES-CTR states.
 * @param secret SSH-encoded K.
 * @param hash Exchange hash and session identifier.
 * @return True when both cipher contexts are initialized.
 */
bool SshCrypto::Establish(std::string_view secret, std::string_view hash) {
    const auto make = [&](char id) {
        std::string bytes(secret);
        bytes.append(hash).push_back(id);
        bytes.append(hash);
        return Hash(bytes);
    };
    const auto rxIv  = make('A');
    const auto txIv  = make('B');
    const auto rxKey = make('C');
    const auto txKey = make('D');
    rx_mac_          = make('E');
    tx_mac_          = make('F');
    return CCCryptorCreateWithMode(
               kCCEncrypt,
               kCCModeCTR,
               kCCAlgorithmAES,
               ccNoPadding,
               rxIv.data(),
               rxKey.data(),
               16,
               nullptr,
               0,
               0,
               kCCModeOptionCTR_BE,
               &rx_) == kCCSuccess &&
           CCCryptorCreateWithMode(
               kCCEncrypt,
               kCCModeCTR,
               kCCAlgorithmAES,
               ccNoPadding,
               txIv.data(),
               txKey.data(),
               16,
               nullptr,
               0,
               0,
               kCCModeOptionCTR_BE,
               &tx_) == kCCSuccess;
}

/**
 * @brief Apply the negotiated streaming cipher to one directional byte span.
 * @param bytes Mutable packet bytes.
 * @param outgoing Direction of the cipher.
 * @return True when the whole span was transformed.
 */
bool SshCrypto::Crypt(std::string& bytes, bool outgoing) {
    if (bytes.empty()) {
        return true;
    }
    std::size_t written = 0;
    return CCCryptorUpdate(
               outgoing ? tx_ : rx_,
               bytes.data(),
               bytes.size(),
               bytes.data(),
               bytes.size(),
               &written) == kCCSuccess &&
           written == bytes.size();
}

/**
 * @brief Compute this side's packet authenticator before encryption.
 * @param seq Packet sequence number.
 * @param packet Plaintext packet.
 * @return Binary tag.
 */
std::string SshCrypto::Tag(std::uint32_t seq, std::string_view packet) const {
    return Mac(tx_mac_, seq, packet);
}

/**
 * @brief Check an incoming packet tag without data-dependent early exit.
 * @param seq Packet sequence number.
 * @param packet Decrypted packet bytes.
 * @param tag Borrowed 32-byte received tag.
 * @return True if every byte matches.
 */
bool SshCrypto::Verify(std::uint32_t seq, std::string_view packet, std::string_view tag) const {
    if (tag.size() != 32) {
        return false;
    }
    const auto expected   = Mac(rx_mac_, seq, packet);
    unsigned   difference = 0;
    for (std::size_t index = 0; index < tag.size(); ++index) {
        difference |= static_cast<unsigned char>(tag[index] ^ expected[index]);
    }
    return difference == 0;
}

}  // namespace XOS::Service::Detail
