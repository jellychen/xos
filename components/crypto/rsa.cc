/**
 * @file rsa.cc
 * @brief Provider-backed RSA asymmetric cipher operations.
 */

#include "rsa.h"

#include "detail/key-access.h"

#include <stdexcept>

#include <openssl/core_names.h>
#include <openssl/rsa.h>

namespace XOS::Crypto {

namespace {

/**
 * @brief Runs a paired RSA initialization and transformation with checked output sizing.
 * @param key RSA key.
 * @param data Message or ciphertext.
 * @param privateKey Whether the operation requires private key material.
 * @param init Provider operation initializer.
 * @param apply Provider RSA operation function.
 * @param options Configured padding, OAEP hash and label.
 * @param fallbackPadding Padding used when none is specified.
 * @return Transformed data.
 */
Bytes Transform(
    const KeyObject& key,
    ByteView         data,
    bool             privateKey,
    int (*init)(EVP_PKEY_CTX*),
    int (*apply)(EVP_PKEY_CTX*, unsigned char*, std::size_t*, const unsigned char*, std::size_t),
    const RsaOptions& options,
    int               fallbackPadding) {
    if (privateKey && key.Type() != KeyType::PRIVATE) {
        throw std::invalid_argument("RSA operation requires a private key");
    }
    Detail::Begin();
    auto* nativeKey = Detail::KeyAccess::Get(key);
    if (EVP_PKEY_is_a(nativeKey, "RSA") != 1) {
        throw std::invalid_argument("RSA operation requires an unrestricted RSA key");
    }
    const Detail::KeyContext context(EVP_PKEY_CTX_new_from_pkey(nullptr, nativeKey, nullptr));
    if (!context) {
        Detail::Fail("allocate RSA context");
    }

    Detail::Check(init(context.get()), "initialize RSA operation");
    const int padding = options.padding_.value_or(fallbackPadding);
    Detail::Check(EVP_PKEY_CTX_set_rsa_padding(context.get(), padding), "set RSA padding");
    if (privateKey && fallbackPadding == kRsaPkcs1OaepPadding && padding == kRsaPkcs1Padding) {
        // Refuse providers that cannot guarantee implicit rejection for v1.5 decryption.
        unsigned int enabled  = 0;
        OSSL_PARAM   params[] = {
            OSSL_PARAM_construct_uint(OSSL_ASYM_CIPHER_PARAM_IMPLICIT_REJECTION, &enabled),
            OSSL_PARAM_construct_end(),
        };
        if (EVP_PKEY_CTX_get_params(context.get(), params) != 1 || enabled != 1) {
            throw std::invalid_argument("RSA provider lacks implicit rejection");
        }
    }
    if (padding == kRsaPkcs1OaepPadding) {
        const auto digest = Detail::Name(options.oaep_hash_);
        Detail::Check(
            EVP_PKEY_CTX_set_rsa_oaep_md_name(context.get(), digest.c_str(), nullptr),
            "set RSA OAEP digest");
        Detail::Check(
            EVP_PKEY_CTX_set_rsa_mgf1_md_name(context.get(), digest.c_str(), nullptr),
            "set RSA OAEP MGF1 digest");
        if (!options.oaep_label_.empty()) {
            const int size = Detail::IntSize(options.oaep_label_.size());
            auto* label    = OPENSSL_memdup(options.oaep_label_.data(), options.oaep_label_.size());
            if (!label) {
                Detail::Fail("copy RSA OAEP label");
            }
            if (EVP_PKEY_CTX_set0_rsa_oaep_label(context.get(), label, size) != 1) {
                OPENSSL_free(label);
                Detail::Fail("set RSA OAEP label");
            }
        }
    } else if (!options.oaep_label_.empty()) {
        throw std::invalid_argument("RSA OAEP label requires OAEP padding");
    }

    std::size_t length = 0;
    Detail::Check(
        apply(context.get(), nullptr, &length, Detail::Data(data), data.size()), "size RSA output");
    Bytes output(length);
    if (apply(context.get(), output.data(), &length, Detail::Data(data), data.size()) != 1) {
        OPENSSL_cleanse(output.data(), output.size());
        Detail::Fail("complete RSA operation");
    }
    output.resize(length);
    return output;
}

}  // namespace

/**
 * @brief Encrypts with the RSA asymmetric cipher provider.
 * @param key RSA key.
 * @param data Plaintext.
 * @param options Encryption options.
 * @return Ciphertext.
 */
Bytes PublicEncrypt(const KeyObject& key, ByteView data, const RsaOptions& options) {
    return Transform(
        key, data, false, EVP_PKEY_encrypt_init, EVP_PKEY_encrypt, options, kRsaPkcs1OaepPadding);
}

/**
 * @brief Decrypts with the RSA asymmetric cipher provider.
 * @param key Private RSA key.
 * @param data Ciphertext.
 * @param options Decryption options.
 * @return Plaintext.
 */
Bytes PrivateDecrypt(const KeyObject& key, ByteView data, const RsaOptions& options) {
    return Transform(
        key, data, true, EVP_PKEY_decrypt_init, EVP_PKEY_decrypt, options, kRsaPkcs1OaepPadding);
}

/**
 * @brief Applies the legacy private-key transform using the signature primitive.
 * @param key Private RSA key.
 * @param data Message bytes.
 * @param padding Padding mode.
 * @return Encoded message.
 */
Bytes PrivateEncrypt(const KeyObject& key, ByteView data, int padding) {
    return Transform(
        key,
        data,
        true,
        EVP_PKEY_sign_init,
        EVP_PKEY_sign,
        RsaOptions{.padding_ = padding, .oaep_label_ = {}},
        kRsaPkcs1Padding);
}

/**
 * @brief Applies the legacy public-key recovery primitive.
 * @param key RSA key.
 * @param data Encoded message.
 * @param padding Padding mode.
 * @return Recovered input.
 */
Bytes PublicDecrypt(const KeyObject& key, ByteView data, int padding) {
    return Transform(
        key,
        data,
        false,
        EVP_PKEY_verify_recover_init,
        EVP_PKEY_verify_recover,
        RsaOptions{.padding_ = padding, .oaep_label_ = {}},
        kRsaPkcs1Padding);
}

}  // namespace XOS::Crypto
