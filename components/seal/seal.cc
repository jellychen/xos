/**
 * @file seal.cc
 * @brief Common signature profile for memory buffers and streamed files.
 */

#include "seal.h"

#include "../crypto/constants.h"
#include "../crypto/sign.h"
#include "../crypto/verify.h"

#include <array>
#include <fstream>
#include <stdexcept>

namespace XOS::Seal {
namespace {

/**
 * @brief Enforces the key role and modulus width before reading input.
 * @param key Borrowed provider key.
 * @param role Required public or private role.
 * @throws std::invalid_argument For an incompatible key.
 * @throws std::exception On provider or allocation failure.
 */
void CheckKey(const Crypto::KeyObject& key, Crypto::KeyType role) {
    /*
     * Reject unrelated algorithms before interpreting RSA metadata.
     */
    if (key.Type() != role || key.AsymmetricKeyType() != "rsa") {
        throw std::invalid_argument("expected an RSA key of the requested role");
    }

    /*
     * Missing modulus metadata cannot establish the required width.
     */
    const auto details = key.GetAsymmetricKeyDetails();
    if (!details || details->modulus_length_ != 3072) {
        throw std::invalid_argument("expected a 3072-bit RSA key");
    }
}

/**
 * @brief Pins PSS padding and a SHA-256 sized salt in both directions.
 * @return Provider options with a 32-byte salt.
 * @throws std::bad_optional_access If the provider lacks the PSS constant.
 */
[[nodiscard]] Crypto::SignatureOptions GetOptions() {
    /*
     * A missing padding constant must never select the default padding.
     */
    Crypto::SignatureOptions options;
    options.padding_     = Crypto::GetCryptoConstant("RSA_PKCS1_PSS_PADDING").value();
    options.salt_length_ = 32;
    return options;
}

/**
 * @brief Feeds every byte to a signing or verification context.
 * @param path Borrowed file name.
 * @param context Caller-owned digest consumer.
 * @throws std::exception On open, read, allocation or digest failure.
 */
void ReadFile(const std::filesystem::path& path, auto& context) {
    /*
     * Binary mode preserves line endings. The buffer holds one 64 KiB chunk.
     */
    std::ifstream                   input(path, std::ios::binary);
    std::array<std::uint8_t, 65536> buffer;
    if (!input) {
        throw std::runtime_error("cannot open input file");
    }

    /*
     * Deliver the final short chunk before accepting clean EOF.
     */
    while (input) {
        input.read(reinterpret_cast<char*>(buffer.data()), buffer.size());

        /*
         * Only initialized bytes belong to the message.
         */
        const auto count = static_cast<std::size_t>(input.gcount());
        context.Update(Crypto::ByteView(buffer).first(count));
    }

    /*
     * Never finalize a digest of a partially read file.
     */
    if (input.bad() || !input.eof()) {
        throw std::runtime_error("cannot read input file");
    }
}

}

/**
 * @brief Creates a fresh RSA-3072 pair for detached signatures.
 * @return Owned public and private keys.
 * @throws std::exception On allocation or provider failure.
 */
[[nodiscard]] Crypto::KeyPair GenerateKeyPair() {
    /*
     * Fix the modulus size for interoperability across providers.
     */
    Crypto::KeyGenOptions options;
    options.modulus_length_ = 3072;
    return Crypto::GenerateKeyPairSync("rsa", options);
}

/**
 * @brief Signs the complete byte sequence with RSA-PSS and SHA-256.
 * @param data Binary input, possibly empty.
 * @param key Trusted RSA-3072 private key.
 * @return Owned raw signature bytes.
 * @throws std::exception On invalid key, allocation or provider failure.
 */
[[nodiscard]] Crypto::Bytes Sign(Crypto::ByteView data, const Crypto::KeyObject& key) {
    CheckKey(key, Crypto::KeyType::PRIVATE);

    /*
     * Keep the signing digest local to this call.
     */
    Crypto::Sign context("sha256");
    context.Update(data);
    return context.Final(key, GetOptions());
}

/**
 * @brief Verifies the complete byte sequence with RSA-PSS and SHA-256.
 * @param data Binary input, possibly empty.
 * @param key Trusted RSA-3072 public key.
 * @param signature Raw detached signature bytes.
 * @return True only for a matching signature.
 * @throws std::exception On invalid key, allocation or provider failure.
 */
[[nodiscard]] bool
Verify(Crypto::ByteView data, const Crypto::KeyObject& key, Crypto::ByteView signature) {
    CheckKey(key, Crypto::KeyType::PUBLIC);

    /*
     * Reject truncated signatures and trailing bytes before provider dispatch.
     */
    if (signature.size() != kSignatureSize) {
        return false;
    }

    /*
     * Keep the verification digest local to this call.
     */
    Crypto::Verify context("sha256");
    context.Update(data);
    return context.Final(key, signature, GetOptions());
}

/**
 * @brief Signs the complete file in bounded chunks with RSA-PSS and SHA-256.
 * @param path Binary input path.
 * @param key Trusted RSA-3072 private key.
 * @return Owned raw signature bytes.
 * @throws std::exception On invalid key, file error, allocation or provider failure.
 */
[[nodiscard]] Crypto::Bytes SignFile(
    const std::filesystem::path& path,
    const Crypto::KeyObject&     key) {
    CheckKey(key, Crypto::KeyType::PRIVATE);

    /*
     * Keep the signing digest local to this call.
     */
    Crypto::Sign context("sha256");
    ReadFile(path, context);
    return context.Final(key, GetOptions());
}

/**
 * @brief Verifies the complete file in bounded chunks with RSA-PSS and SHA-256.
 * @param path Binary input path.
 * @param key Trusted RSA-3072 public key.
 * @param signature Raw detached signature bytes.
 * @return True only for a matching signature.
 * @throws std::exception On invalid key, file error, allocation or provider failure.
 */
[[nodiscard]] bool VerifyFile(
    const std::filesystem::path& path,
    const Crypto::KeyObject&     key,
    Crypto::ByteView             signature) {
    CheckKey(key, Crypto::KeyType::PUBLIC);

    /*
     * Reject truncated signatures and trailing bytes before provider dispatch.
     */
    if (signature.size() != kSignatureSize) {
        return false;
    }

    /*
     * Keep the verification digest local to this call.
     */
    Crypto::Verify context("sha256");
    ReadFile(path, context);
    return context.Final(key, signature, GetOptions());
}

}
