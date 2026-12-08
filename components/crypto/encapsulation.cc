/**
 * @file encapsulation.cc
 * @brief Provider KEM and generic key agreement operations.
 */

#include "encapsulation.h"

#include "key-access.h"

#include <stdexcept>

#include <openssl/core_names.h>

namespace XOS::Crypto {

namespace {

/**
 * @brief Allocates the provider operation context for an asymmetric key.
 * @param key Managed asymmetric key handle.
 * @return Owned key operation context.
 */
Detail::KeyContext NewContext(const KeyObject& key) {
    Detail::KeyContext context(
        EVP_PKEY_CTX_new_from_pkey(nullptr, Detail::KeyAccess::Get(key), nullptr));
    if (!context) {
        Detail::Fail("allocate asymmetric key operation");
    }
    return context;
}

#if XOS_CRYPTO_HAS_KEM
/**
 * @brief Selects the KEM operation required by each key family.
 * @param key Managed KEM key.
 * @return Parameter value, or null for the provider default.
 */
const char* KemOperation(const KeyObject& key) {
    const auto type = key.AsymmetricKeyType();
    if (type == "rsa") {
        return "RSASVE";
    }
    if (type == "ec" || type == "x25519" || type == "x448") {
        return "DHKEM";
    }
    return nullptr;
}

/**
 * @brief Configures the provider's default KEM or an explicit operation name.
 * @param context Key operation context.
 * @param key Local KEM key.
 * @param encrypt True for encapsulation, false for decapsulation.
 */
void InitKem(EVP_PKEY_CTX* context, const KeyObject& key, bool encrypt) {
    const char* operation = KemOperation(key);
    OSSL_PARAM  params[]  = {
        OSSL_PARAM_construct_end(),
        OSSL_PARAM_construct_end(),
    };
    if (operation) {
        params[0] = OSSL_PARAM_construct_utf8_string(
            OSSL_KEM_PARAM_OPERATION, const_cast<char*>(operation), 0);
    }
    const int result = encrypt ? EVP_PKEY_encapsulate_init(context, params)
                               : EVP_PKEY_decapsulate_init(context, params);
    Detail::Check(result, "initialize KEM operation");
}
#endif

}  // namespace

#if XOS_CRYPTO_HAS_KEM
/**
 * @brief Generates encapsulation bytes and the corresponding shared secret.
 * @param key KEM public or private key.
 * @return Ciphertext and shared secret.
 */
Encapsulation Encapsulate(const KeyObject& key) {
    Detail::Begin();
    auto context = NewContext(key);
    InitKem(context.get(), key, true);
    std::size_t keyLength        = 0;
    std::size_t ciphertextLength = 0;
    Detail::Check(
        EVP_PKEY_encapsulate(context.get(), nullptr, &ciphertextLength, nullptr, &keyLength),
        "size encapsulation");
    Encapsulation result{Bytes(keyLength), Bytes(ciphertextLength)};
    Detail::Check(
        EVP_PKEY_encapsulate(
            context.get(),
            result.ciphertext_.data(),
            &ciphertextLength,
            result.shared_key_.data(),
            &keyLength),
        "encapsulate key");
    result.shared_key_.resize(keyLength);
    result.ciphertext_.resize(ciphertextLength);
    return result;
}

/**
 * @brief Opens an encapsulation with private key material.
 * @param key KEM private key.
 * @param ciphertext Encapsulation bytes.
 * @return Shared secret.
 */
Bytes Decapsulate(const KeyObject& key, ByteView ciphertext) {
    if (key.Type() != KeyType::PRIVATE) {
        throw std::invalid_argument("decapsulation requires a private key");
    }
    Detail::Begin();
    auto context = NewContext(key);
    InitKem(context.get(), key, false);
    std::size_t length = 0;
    Detail::Check(
        EVP_PKEY_decapsulate(
            context.get(), nullptr, &length, Detail::Data(ciphertext), ciphertext.size()),
        "size decapsulation");
    Bytes output(length);
    if (EVP_PKEY_decapsulate(
            context.get(), output.data(), &length, Detail::Data(ciphertext), ciphertext.size()) !=
        1) {
        OPENSSL_cleanse(output.data(), output.size());
        Detail::Fail("decapsulate key");
    }
    output.resize(length);
    return output;
}
#endif

#if XOS_CRYPTO_HAS_KEY_AGREEMENT
/**
 * @brief Validates the peer key and derives a shared secret.
 * @param privateKey Local key.
 * @param publicKey Peer key.
 * @return Shared secret in the provider's native encoding.
 */
Bytes DeriveSharedSecret(const KeyObject& privateKey, const KeyObject& publicKey) {
    if (privateKey.Type() != KeyType::PRIVATE) {
        throw std::invalid_argument("key agreement requires a private key");
    }
    Detail::Begin();
    auto context = NewContext(privateKey);
    Detail::Check(EVP_PKEY_derive_init(context.get()), "initialize shared secret derivation");
    Detail::Check(
        EVP_PKEY_derive_set_peer(context.get(), Detail::KeyAccess::Get(publicKey)),
        "set key agreement peer");
    std::size_t length = 0;
    Detail::Check(EVP_PKEY_derive(context.get(), nullptr, &length), "size shared secret");
    Bytes output(length);
    if (EVP_PKEY_derive(context.get(), output.data(), &length) != 1) {
        OPENSSL_cleanse(output.data(), output.size());
        Detail::Fail("derive shared secret");
    }
    output.resize(length);
    return output;
}
#endif

}  // namespace XOS::Crypto
