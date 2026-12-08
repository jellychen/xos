/**
 * @file kdf.cc
 * @brief Derivation using OpenSSL EVP KDF contexts.
 */

#include "kdf.h"

#include "openssl-support.h"

#include <algorithm>
#include <stdexcept>

#include <openssl/core_names.h>
#include <openssl/kdf.h>

namespace XOS::Crypto {

#if XOS_CRYPTO_HAS_HKDF || XOS_CRYPTO_HAS_ARGON2
namespace {

/**
 * @brief Builds a read-only provider parameter referencing caller bytes.
 * @param name OpenSSL parameter key.
 * @param bytes Borrowed bytes.
 * @return Parameter valid while the supplied bytes remain alive.
 */
OSSL_PARAM Octets(const char* name, ByteView bytes) {
    return OSSL_PARAM_construct_octet_string(
        name, const_cast<unsigned char*>(Detail::Data(bytes)), bytes.size());
}

/**
 * @brief Derives bytes through a fetched provider KDF.
 * @param algorithm NUL-terminated KDF name.
 * @param parameters Null-terminated provider parameter array.
 * @param length Number of output bytes.
 * @return Derived bytes.
 */
Bytes Derive(const char* algorithm, const OSSL_PARAM* parameters, std::size_t length) {
    const Detail::Handle<EVP_KDF, EVP_KDF_free> kdf(EVP_KDF_fetch(nullptr, algorithm, nullptr));
    if (!kdf) {
        Detail::Fail("fetch key derivation function");
    }
    const Detail::Handle<EVP_KDF_CTX, EVP_KDF_CTX_free> context(EVP_KDF_CTX_new(kdf.get()));
    if (!context) {
        Detail::Fail("allocate key derivation context");
    }
    Bytes         output(length);
    unsigned char empty = 0;
    Detail::Check(
        EVP_KDF_derive(
            context.get(), output.empty() ? &empty : output.data(), output.size(), parameters),
        "derive key");
    return output;
}

}  // namespace
#endif

#if XOS_CRYPTO_HAS_PBKDF2
/**
 * @brief Validates PBKDF2 inputs and derives with the caller's digest.
 * @param password Password bytes.
 * @param salt Salt bytes.
 * @param iterations Iteration count.
 * @param length Byte count.
 * @param digest Digest name.
 * @return Derived key.
 */
Bytes Pbkdf2Sync(
    ByteView         password,
    ByteView         salt,
    int              iterations,
    std::size_t      length,
    std::string_view digest) {
    if (iterations <= 0) {
        throw std::invalid_argument("PBKDF2 iterations must be positive");
    }
    Detail::Begin();
    auto          name           = Detail::Name(digest);
    const auto    md             = Detail::FetchDigest(name.c_str());
    const int     outputLength   = Detail::IntSize(length);
    const int     passwordLength = Detail::IntSize(password.size());
    const int     saltLength     = Detail::IntSize(salt.size());
    Bytes         output(length);
    unsigned char empty = 0;
    Detail::Check(
        PKCS5_PBKDF2_HMAC(
            reinterpret_cast<const char*>(Detail::Data(password)),
            passwordLength,
            Detail::Data(salt),
            saltLength,
            iterations,
            md.get(),
            outputLength,
            output.empty() ? &empty : output.data()),
        "derive PBKDF2 key");
    return output;
}
#endif

#if XOS_CRYPTO_HAS_HKDF
/**
 * @brief Enforces the RFC 5869 block limit before allocating the output.
 * @param digest Digest name.
 * @param key Input key material.
 * @param salt Optional salt.
 * @param info Application context.
 * @param length Output byte count.
 * @return Derived key.
 */
Bytes HkdfSync(
    std::string_view digest,
    ByteView         key,
    ByteView         salt,
    ByteView         info,
    std::size_t      length) {
    if (info.size() > 1024) {
        throw std::invalid_argument("HKDF info exceeds 1024 bytes");
    }
    Detail::Begin();
    auto       name = Detail::Name(digest);
    const auto md   = Detail::FetchDigest(name.c_str());
    if (EVP_MD_xof(md.get()) == 1) {
        Detail::Fail("fetch HKDF digest");
    }
    const int digestSize = EVP_MD_get_size(md.get());
    if (digestSize <= 0 || length > 255 * static_cast<std::size_t>(digestSize)) {
        throw std::length_error("HKDF output length exceeds the digest limit");
    }
    name                = EVP_MD_get0_name(md.get());
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, name.data(), 0),
        Octets(OSSL_KDF_PARAM_KEY, key),
        Octets(OSSL_KDF_PARAM_SALT, salt),
        Octets(OSSL_KDF_PARAM_INFO, info),
        OSSL_PARAM_construct_end(),
    };
    // Some providers reject a zero-byte expand. Validate by deriving one byte.
    auto output = Derive("HKDF", params, std::max(length, std::size_t{1}));
    if (length == 0) {
        OPENSSL_cleanse(output.data(), output.size());
        output.clear();
    }
    return output;
}
#endif

#if XOS_CRYPTO_HAS_SCRYPT
/**
 * @brief Passes scrypt cost limits to the same provider that allocates the work memory.
 * @param password Password bytes.
 * @param salt Salt bytes.
 * @param length Output byte count.
 * @param options Scrypt resource options.
 * @return Derived key.
 */
Bytes ScryptSync(
    ByteView             password,
    ByteView             salt,
    std::size_t          length,
    const ScryptOptions& options) {
    static_cast<void>(Detail::IntSize(length));
    Detail::Begin();
    Bytes         output(length);
    unsigned char empty = 0;
    Detail::Check(
        EVP_PBE_scrypt(
            reinterpret_cast<const char*>(Detail::Data(password)),
            password.size(),
            Detail::Data(salt),
            salt.size(),
            options.cost_,
            options.block_size_,
            options.parallelization_,
            options.max_memory_,
            output.empty() ? &empty : output.data(),
            output.size()),
        "derive scrypt key");
    return output;
}
#endif

#if XOS_CRYPTO_HAS_ARGON2
/**
 * @brief Derives an Argon2 tag using one worker and the requested number of lanes.
 * @param algorithm Argon2 variant.
 * @param parameters Message, salt, cost and optional inputs.
 * @return Derived tag bytes.
 */
Bytes Argon2Sync(std::string_view algorithm, const Argon2Parameters& parameters) {
    if ((algorithm != "argon2d" && algorithm != "argon2i" && algorithm != "argon2id") ||
        parameters.nonce_.size() < 8 || parameters.tag_length_ < 4 ||
        parameters.tag_length_ > 0x7fffffffu || parameters.parallelism_ == 0 ||
        parameters.parallelism_ > 0xffffffu || parameters.passes_ == 0 ||
        parameters.memory_ < 8 * parameters.parallelism_) {
        throw std::invalid_argument("invalid Argon2 parameters");
    }
    Detail::Begin();
    const auto    name     = Detail::Name(algorithm);
    auto          lanes    = parameters.parallelism_;
    auto          memory   = parameters.memory_;
    auto          passes   = parameters.passes_;
    std::uint32_t threads  = 1;
    OSSL_PARAM    params[] = {
        Octets(OSSL_KDF_PARAM_PASSWORD, parameters.message_),
        Octets(OSSL_KDF_PARAM_SALT, parameters.nonce_),
        Octets(OSSL_KDF_PARAM_SECRET, parameters.secret_),
        Octets(OSSL_KDF_PARAM_ARGON2_AD, parameters.associated_data_),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_THREADS, &threads),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &memory),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &passes),
        OSSL_PARAM_construct_end(),
    };
    return Derive(name.c_str(), params, parameters.tag_length_);
}
#endif

}  // namespace XOS::Crypto
