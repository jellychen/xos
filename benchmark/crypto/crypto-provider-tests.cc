/**
 * @file crypto-provider-tests.cc
 * @brief Catalog-wide checks for the configured OpenSSL provider.
 */

#include <crypto/crypto.h>

#include <algorithm>
#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::Crypto;

/**
 * @brief Aborts a catalog case if its result differs from the expected contract.
 * @param condition Assertion result.
 * @param operation Name of the failed check.
 */
void Require(bool condition, std::string_view operation) {
    if (!condition) {
        throw std::runtime_error(std::string(operation));
    }
}

/**
 * @brief Adds the algorithm name to any failing test diagnostic.
 * @tparam Operation Callable taking no arguments.
 * @param name Provider algorithm or alias.
 * @param run Test for the algorithm.
 */
template <class Operation>
void CheckCase(std::string_view name, Operation run) {
    try {
        run();
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string(name) + ": " + error.what());
    }
}

/**
 * @brief Decodes an even-length hexadecimal fixture.
 * @param text Static vector in hexadecimal.
 * @return Binary fixture.
 */
[[maybe_unused]] Bytes FromHex(std::string_view text) {
    Require(text.size() % 2 == 0, "invalid fixture length");
    Bytes result;
    result.reserve(text.size() / 2);
    for (std::size_t offset = 0; offset < text.size(); offset += 2) {
        unsigned int byte   = 0;
        const auto*  start  = text.data() + offset;
        const auto   parsed = std::from_chars(start, start + 2, byte, 16);
        Require(parsed.ec == std::errc{} && parsed.ptr == start + 2, "invalid fixture digit");
        result.push_back(static_cast<std::uint8_t>(byte));
    }
    return result;
}

#if XOS_CRYPTO_HAS_HASH
/**
 * @brief Checks all advertised digest aliases and Node.js reference vectors.
 */
void HashCatalog() {
    const auto algorithms = GetHashes();
    const auto data       = AsBytes("abc");
    for (const auto& name : algorithms) {
        CheckCase(name, [&] {
            const auto expected = HashData(name, data);
            auto       hash     = CreateHash(name);
            Require(
                hash.Update(data.first(1)).Update(data.subspan(1)).Digest() == expected,
                "streaming digest differs from one-shot output");
            Require(hash.Reset().Update(data).Digest() == expected, "reset after digest");
            hash.Reset().Update(AsBytes("discard this"));
            Bytes buffer(hash.DigestSize());
            Require(
                hash.Reset().Update(data).DigestInto(buffer) == expected.size() &&
                    buffer == expected,
                "reset discards pending data");
            Require(
                hash.ResetAndDigestInto(data, buffer) == expected.size() && buffer == expected,
                "reused one-shot digest");
        });
    }

    // Generated using Node.js 26.4.0 createHash(name).update("abc").digest("hex").
    const std::pair<std::string_view, std::string_view> vectors[] = {
#include "node-digest-vectors.inc"
    };
    for (const auto& [name, expected] : vectors) {
        CheckCase(name, [&] {
            Require(HashData(name, data) == FromHex(expected), "Node.js digest vector mismatch");
        });
    }
    std::cout << algorithms.size() << " provider digest names and " << std::size(vectors)
              << " Node.js digest vectors passed\n";
}
#endif

#if XOS_CRYPTO_HAS_CIPHER
/**
 * @brief Checks a cipher round trip and optional reference output.
 * @param name OpenSSL cipher name.
 * @param expectedCiphertext Node.js ciphertext in hexadecimal, or an empty span for a round trip.
 * @param expectedTag Node.js authentication tag in hexadecimal, when present.
 */
void CipherCase(
    std::string_view name,
    std::string_view expectedCiphertext = {},
    std::string_view expectedTag        = {}) {
    CheckCase(name, [&] {
        const auto info = GetCipherInfo(name);
        Require(info.has_value(), "listed cipher has no descriptor");
        Bytes       key(static_cast<std::size_t>(info->key_length_));
        const Bytes iv(static_cast<std::size_t>(info->iv_length_));
        // XTS requires distinct key halves.
        for (std::size_t index = 0; index < key.size(); ++index) {
            key[index] = static_cast<std::uint8_t>(index);
        }

        const auto& mode       = info->mode_;
        const bool  paddedWrap = mode == "wrap" && info->name_.find("pad") != std::string::npos;
        const Bytes plaintext(paddedWrap ? 29 : 32, 0x61);
        const bool  aead = mode == "gcm" || mode == "ccm" || mode == "ocb" || mode == "siv" ||
                          mode == "gcm-siv" || name == "chacha20-poly1305";
        if (aead) {
            const auto aad    = AsBytes("associated data");
            auto       sealed = EncryptAead(name, key, iv, plaintext, aad);
            if (!expectedCiphertext.empty()) {
                Require(
                    sealed.ciphertext_ == FromHex(expectedCiphertext) &&
                        sealed.tag_ == FromHex(expectedTag),
                    "Node.js authenticated vector");
            }
            Require(
                DecryptAead(name, key, iv, sealed.ciphertext_, sealed.tag_, aad) == plaintext,
                "authenticated round trip");
            sealed.tag_.front() ^= 1;
            try {
                static_cast<void>(DecryptAead(name, key, iv, sealed.ciphertext_, sealed.tag_, aad));
            } catch (const std::exception&) {
                return;
            }
            throw std::runtime_error("modified tag was accepted");
        }

        Cipheriv cipher(name, key, iv);
        Bytes    encrypted(cipher.UpdateBufferSize(plaintext.size()));
        encrypted.resize(cipher.UpdateInto(plaintext, encrypted));
        const auto rest = cipher.Final();
        encrypted.insert(encrypted.end(), rest.begin(), rest.end());
        const bool randomizedWrap = mode == "wrap" && iv.empty();
        if (!expectedCiphertext.empty() && !randomizedWrap) {
            Require(encrypted == FromHex(expectedCiphertext), "Node.js cipher vector");
        }
        Decipheriv decipher(name, key, iv);
        Bytes      decrypted(decipher.UpdateBufferSize(encrypted.size()));
        decrypted.resize(decipher.UpdateInto(encrypted, decrypted));
        const auto tail = decipher.Final();
        decrypted.insert(decrypted.end(), tail.begin(), tail.end());
        Require(decrypted == plaintext, "cipher round trip");

        // CMS 3DES wrap chooses a fresh IV internally. Decrypt the captured vector as well.
        if (randomizedWrap && !expectedCiphertext.empty()) {
            Decipheriv nodeDecipher(name, key, iv);
            Require(
                nodeDecipher.Update(FromHex(expectedCiphertext)) == plaintext &&
                    nodeDecipher.Final().empty(),
                "Node.js wrapped key");
        }
    });
}

/**
 * @brief Checks all advertised cipher names and known ciphertext from Node.js.
 */
void CipherCatalog() {
    Require(!GetCipherInfo("rc4-hmac-md5"), "TLS record cipher advertised as message cipher");
    const auto algorithms = GetCiphers();
    for (const auto& name : algorithms) {
        CipherCase(name);
    }

    /**
     * @brief Recorded ciphertext and detached tag from the reference runtime.
     */
    struct Vector {
        std::string_view name_;        // Node.js cipher name or alias.
        std::string_view ciphertext_;  // Hexadecimal ciphertext.
        std::string_view tag_;         // Hexadecimal tag for AEAD.
    };

    constexpr Vector vectors[] = {
#include "node-cipher-vectors.inc"
    };
    for (const auto& vector : vectors) {
        CipherCase(vector.name_, vector.ciphertext_, vector.tag_);
    }
    std::cout << algorithms.size() << " provider cipher names and " << std::size(vectors)
              << " Node.js cipher vectors passed\n";
}
#endif

#if XOS_CRYPTO_HAS_MAC
/**
 * @brief Tests every advertised MAC alias with a known tag.
 */
void MacCatalog() {
    const auto algorithms = GetMacs();
    const auto key  = FromHex("00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff");
    const auto iv   = FromHex("000102030405060708090a0b");
    const auto data = AsBytes("abc");
    for (const auto& name : algorithms) {
        CheckCase(name, [&] {
            std::string_view           digest;
            std::string_view           cipher;
            std::string_view           expected;
            ByteView                   macKey(key);
            ByteView                   nonce;
            ByteView                   custom;
            std::optional<std::size_t> size;
            if (name == "hmac") {
                digest   = "sha256";
                expected = "c523adb6e8584aa9c80de47e6470e9180657274b0013e4460c74ba8adae45426";
            } else if (name == "cmac") {
                cipher   = "aes-128-cbc";
                macKey   = macKey.first(16);
                expected = "9f3fbe2109d464153d8172a81edc6c11";
            } else if (name == "gmac") {
                cipher   = "aes-128-gcm";
                macKey   = macKey.first(16);
                nonce    = iv;
                expected = "5b8151bd4ed4dcf68c089bdfc8120b62";
            } else if (name == "siphash") {
                macKey   = macKey.first(16);
                expected = "04707a7b004a2c8d205009fafb87e7f3";
            } else if (name == "poly1305") {
                expected = "f327a8007a0521afd01bb75d27324d0c";
            } else if (name == "blake2bmac") {
                expected =
                    "ed9c640f764d93a6258e085c91b2c9887ceaa0ef8eb0af15ea4bb8177bbd6d938"
                    "8f52b9119ec7cc465a4c4c37a9283b5fe7c10483fe4bdbc8676676b8357c59c";
            } else if (name == "blake2smac") {
                expected = "f932f516bb1efa853a435cc16cd6990c0359f8eb2d7268939dd00f3b51868df0";
            } else if (name.starts_with("kmac")) {
                size     = 32;
                custom   = AsBytes("pet");
                expected = name.ends_with("128")
                               ? "de05ee16edfc4e20b0a21262823e6b5f90499a5c74e4485aaf206dddad21d2a3"
                               : "9e9fa80634088d1ed91035bce2e78a3132556ad47ffb1cf4a20b1d4611050946";
            }
            Require(!expected.empty(), "MAC has no test vector");
            // Reference tags were recorded with the OpenSSL 3.6.4 mac command.
            Mac mac(name, macKey, digest, cipher, nonce, custom, size);
            Require(
                mac.Update(data.first(1)).Update(data.subspan(1)).Final() == FromHex(expected),
                "MAC vector mismatch");
        });
    }
    std::cout << algorithms.size() << " provider MAC names passed\n";
}
#endif

#if XOS_CRYPTO_HAS_ECDH
/**
 * @brief Checks bidirectional ECDH for all advertised curves.
 */
void CurveCatalog() {
    const auto curves = GetCurves();
    for (const auto& curve : curves) {
        CheckCase(curve, [&] {
            ECDH       first(curve);
            ECDH       second(curve);
            const auto firstPoint  = first.GenerateKeys();
            const auto secondPoint = second.GenerateKeys();
            const auto firstSecret = first.ComputeSecret(secondPoint);
            Require(
                !firstSecret.empty() && firstSecret == second.ComputeSecret(firstPoint),
                "peer secrets differ");
        });
    }
    std::cout << curves.size() << " provider curve names passed\n";
}
#endif

#if XOS_CRYPTO_HAS_SIGNATURE
/**
 * @brief Checks signing, verification and modified-message rejection for a generated key.
 * @param type Asymmetric key family.
 * @param digest Digest name or an empty string for a message signature scheme.
 * @param options Family-specific key generation options.
 */
void SignatureCase(
    std::string_view     type,
    std::string_view     digest,
    const KeyGenOptions& options = {}) {
    CheckCase(type, [&] {
        const auto keys       = GenerateKeyPairSync(type, options);
        const auto data       = AsBytes("abc");
        const auto signedData = SignData(digest, data, keys.private_key_);
        Require(VerifyData(digest, data, keys.public_key_, signedData), "signature verification");
        Require(
            !VerifyData(digest, AsBytes("changed"), keys.public_key_, signedData),
            "changed message passed signature verification");
        const auto exported = keys.private_key_.Export("DER", "pkcs8");
        Require(
            CreatePrivateKey(exported, "DER", "pkcs8").Equals(keys.private_key_),
            "private key DER round trip");
    });
}

/**
 * @brief Exercises classical and post-quantum signing families.
 */
void SignatureCatalog() {
    for (const auto* family : {"rsa", "rsa-pss", "dsa"}) {
        SignatureCase(family, "sha256");
    }
    KeyGenOptions ec;
    ec.named_curve_ = "prime256v1";
    SignatureCase("ec", "sha256", ec);
    SignatureCase("sm2", "sm3");

    constexpr std::string_view kPureSignatures[] = {
        "ed25519",
        "ed448",
        "ml-dsa-44",
        "ml-dsa-65",
        "ml-dsa-87",
        "slh-dsa-sha2-128s",
        "slh-dsa-sha2-128f",
        "slh-dsa-sha2-192s",
        "slh-dsa-sha2-192f",
        "slh-dsa-sha2-256s",
        "slh-dsa-sha2-256f",
        "slh-dsa-shake-128s",
        "slh-dsa-shake-128f",
        "slh-dsa-shake-192s",
        "slh-dsa-shake-192f",
        "slh-dsa-shake-256s",
        "slh-dsa-shake-256f",
    };
    for (const auto family : kPureSignatures) {
        SignatureCase(family, {});
    }
    std::cout << 5 + std::size(kPureSignatures) << " signature schemes passed\n";
}
#endif

#if XOS_CRYPTO_HAS_KEY_AGREEMENT
/**
 * @brief Exercises key agreement using classical, elliptic and Montgomery key objects.
 */
void KeyAgreementCatalog() {
    for (const auto* family : {"dh", "dhx", "ec", "x25519", "x448"}) {
        CheckCase(family, [&] {
            KeyGenOptions options;
            options.named_curve_ = std::string_view(family) == "ec" ? "prime256v1" : "ffdhe2048";
            const auto first     = GenerateKeyPairSync(family, options);
            const auto second    = GenerateKeyPairSync(family, options);
            const auto secret    = DeriveSharedSecret(first.private_key_, second.public_key_);
            Require(
                !secret.empty() &&
                    secret == DeriveSharedSecret(second.private_key_, first.public_key_),
                "key agreement secrets differ");
        });
    }
    std::cout << "5 key-object agreement families passed\n";
}
#endif

#if XOS_CRYPTO_HAS_DIFFIE_HELLMAN
/**
 * @brief Checks every built-in Node.js MODP group with two independently generated keys.
 */
void ModpCatalog() {
    constexpr std::string_view kGroups[] = {
        "modp1",
        "modp2",
        "modp5",
        "modp14",
        "modp15",
        "modp16",
        "modp17",
        "modp18",
    };
    for (const auto group : kGroups) {
        CheckCase(group, [&] {
            auto       first        = CreateDiffieHellmanGroup(group);
            auto       second       = CreateDiffieHellmanGroup(group);
            const auto firstPublic  = first.GenerateKeys();
            const auto secondPublic = second.GenerateKeys();
            const auto secret       = first.ComputeSecret(secondPublic);
            Require(
                !secret.empty() && secret == second.ComputeSecret(firstPublic),
                "MODP secrets differ");
        });
    }
    std::cout << std::size(kGroups) << " MODP groups passed\n";
}
#endif

#if XOS_CRYPTO_HAS_KEM
/**
 * @brief Checks encapsulation and decapsulation for one key type and configuration.
 * @param family Provider key type.
 * @param options Family-specific key generation options.
 */
void KemCase(std::string_view family, const KeyGenOptions& options = {}) {
    CheckCase(family, [&] {
        const auto keys   = GenerateKeyPairSync(family, options);
        const auto result = Encapsulate(keys.public_key_);
        Require(!result.shared_key_.empty() && !result.ciphertext_.empty(), "empty encapsulation");
        Require(
            Decapsulate(keys.private_key_, result.ciphertext_) == result.shared_key_,
            "encapsulation secrets differ");
    });
}

/**
 * @brief Tests classical and standardized post-quantum encapsulation mechanisms.
 */
void KemCatalog() {
    for (const auto* family :
         {"rsa", "x25519", "x448", "ml-kem-512", "ml-kem-768", "ml-kem-1024"}) {
        KemCase(family);
    }
    for (const auto* curve : {"prime256v1", "secp384r1", "secp521r1"}) {
        KeyGenOptions options;
        options.named_curve_ = curve;
        KemCase("ec", options);
    }
    std::cout << "9 KEM configurations passed\n";
}
#endif

}  // namespace

/**
 * @brief Runs the applicable catalog tests and reports the first failing algorithm.
 * @return Zero on success.
 */
int main() {
    try {
#if XOS_CRYPTO_HAS_HASH
        HashCatalog();
#endif
#if XOS_CRYPTO_HAS_CIPHER
        CipherCatalog();
#endif
#if XOS_CRYPTO_HAS_MAC
        MacCatalog();
#endif
#if XOS_CRYPTO_HAS_ECDH
        CurveCatalog();
#endif
#if XOS_CRYPTO_HAS_SIGNATURE
        SignatureCatalog();
#endif
#if XOS_CRYPTO_HAS_KEY_AGREEMENT
        KeyAgreementCatalog();
#endif
#if XOS_CRYPTO_HAS_DIFFIE_HELLMAN
        ModpCatalog();
#endif
#if XOS_CRYPTO_HAS_KEM
        KemCatalog();
#endif
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
