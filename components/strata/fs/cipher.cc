/**
 * @file cipher.cc
 * @brief AES-256-GCM envelopes with independent nonces and external file keys.
 */

#include "cipher.h"

#ifdef STRATA_HAS_OPENSSL
#include <memory>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#endif

namespace XOS::Strata::Detail {

#ifdef STRATA_HAS_OPENSSL
namespace {

/**
 * @brief Scrubs ephemeral key bytes on all success and error exits.
 */
struct LocalKey {
    /**
     * @brief Temporary file key wiped by the destructor.
     */
    Secret value_{};

    /**
     * @brief Optional cipher context released together with the secret.
     */
    EVP_CIPHER_CTX* ctx_ = nullptr;

    /**
     * @brief Scrub all bytes of a temporary secret.
     */
    ~LocalKey() {
        EVP_CIPHER_CTX_free(ctx_);
        OPENSSL_cleanse(value_.data(), value_.size());
    }
};

}

/**
 * @brief Generate independent random key material and register it outside the volume.
 * @param db First validation or cryptographic error.
 * @param keys Trusted vault for this volume.
 * @return Public identifier of the new file key.
 */
std::string NewSecret(Database& db, KeyStore& keys) {
    LocalKey key;
    Secret   random{};
    if (!(RAND_bytes(key.value_.data(), key.value_.size()) == 1 &&
          RAND_bytes(random.data(), random.size()) == 1)) {
        db.Fail(EIO);
        return {};
    }

    /*
     * Encode the public random identifier independently of the secret bytes.
     */
    constexpr char kHex[] = "0123456789abcdef";
    std::string    id;
    for (unsigned char byte : random) {
        id += kHex[byte >> 4];
        id += kHex[byte & 15];
    }

    /*
     * Propagate failures from the external vault without persisting the secret.
     */
    auto error = keys.Create(id, key.value_);
    if (error) {
        db.Fail(error);
        return {};
    }

    return id;
}

/**
 * @brief Seal a page with AES-256-GCM or verify it before releasing plaintext.
 * @param db First validation or cryptographic error.
 * @param keys Trusted vault for this volume.
 * @param id Opaque external key identifier.
 * @param input Source bytes borrowed during the call.
 * @param seal True to encrypt, false to authenticate and decrypt.
 * @return Owned ciphertext envelope or verified plaintext.
 */
Bytes Crypt(Database& db, KeyStore& keys, const std::string& id, ByteView input, bool seal) {
    /*
     * Each envelope carries a fresh 96-bit nonce and a 128-bit authentication tag.
     */
    constexpr int kNonce = 12;
    constexpr int kTag   = 16;
    if (!(id.size() == 64 && input.size() <= 16777216 + kNonce + kTag &&
          (seal || input.size() > kNonce + kTag))) {
        db.Fail(EIO);
        return {};
    }
    LocalKey key;

    /*
     * Propagate failures from the external vault without persisting the secret.
     */
    auto error = keys.Load(id, key.value_);
    if (error) {
        db.Fail(error);
        return {};
    }

    /*
     * Release the OpenSSL context even if authentication fails.
     */
    key.ctx_ = EVP_CIPHER_CTX_new();
    if (!key.ctx_) {
        db.Fail(ENOMEM);
        return {};
    }

    /*
     * The plaintext length excludes both envelope fields.
     */
    int   length = static_cast<int>(input.size()) - (seal ? 0 : kNonce + kTag);
    Bytes output(length + kNonce + kTag);
    if (seal) {
        if (RAND_bytes(output.data(), kNonce) != 1) {
            db.Fail(EIO);
            return {};
        }
    }

    /*
     * Read the stored nonce for opening and use fresh randomness when sealing.
     */
    auto nonce = seal ? output.data() : input.data();
    auto src   = input.data() + (seal ? 0 : kNonce);
    auto dst   = output.data() + (seal ? kNonce : 0);
    if (!(EVP_CipherInit_ex(key.ctx_, EVP_aes_256_gcm(), nullptr, key.value_.data(), nonce, seal) ==
          1)) {
        db.Fail(EIO);
        return {};
    }
    if (!seal) {
        if (!(EVP_CIPHER_CTX_ctrl(
                  key.ctx_, EVP_CTRL_GCM_SET_TAG, kTag, const_cast<unsigned char*>(src + length)) ==
              1)) {
            db.Fail(EIO);
            return {};
        }
    }

    /*
     * Track actual output and reject any length mismatch.
     */
    int written = 0;
    int tail    = 0;
    if (!(EVP_CipherUpdate(key.ctx_, dst, &written, src, length) == 1 && written == length)) {
        db.Fail(EIO);
        return {};
    }

    if (EVP_CipherFinal_ex(key.ctx_, dst + written, &tail) != 1 || tail != 0) {
        OPENSSL_cleanse(output.data(), output.size());
        db.Fail(EIO);
        return {};
    }

    if (seal) {
        if (!(EVP_CIPHER_CTX_ctrl(key.ctx_, EVP_CTRL_GCM_GET_TAG, kTag, dst + length) == 1)) {
            db.Fail(EIO);
            return {};
        }
    } else {
        output.resize(length);
    }

    return output;
}
#else

/**
 * @brief Generate independent random key material and register it outside the volume.
 * @param db First validation or cryptographic error.
 * @param keys Trusted vault for this volume.
 * @return Public identifier of the new file key.
 */
std::string NewSecret(Database& db, [[maybe_unused]] KeyStore& keys) {
    db.Fail(ENOTSUP);
    return {};
}

/**
 * @brief Seal a page with AES-256-GCM or verify it before releasing plaintext.
 * @param db First validation or cryptographic error.
 * @param keys Trusted vault for this volume.
 * @param id Opaque external key identifier.
 * @param input Source bytes borrowed during the call.
 * @param seal True to encrypt, false to authenticate and decrypt.
 * @return Owned ciphertext envelope or verified plaintext.
 */
Bytes Crypt(
    Database&                           db,
    [[maybe_unused]] KeyStore&          keys,
    [[maybe_unused]] const std::string& id,
    [[maybe_unused]] ByteView           input,
    [[maybe_unused]] bool               seal) {
    db.Fail(ENOTSUP);
    return {};
}
#endif
}
