/**
 * @file mac.cc
 * @brief Provider MAC selection and incremental authentication.
 */

#include "mac.h"

#include "openssl-support.h"

#include <stdexcept>

#include <openssl/core_names.h>

namespace XOS::Crypto {

/**
 * @brief Holds the provider context and its finalization state.
 */
struct Mac::State {
    Detail::Handle<EVP_MAC_CTX, EVP_MAC_CTX_free> context_;
    bool                                          finalized_ = false;
};

/**
 * @brief Initializes a provider MAC with family-specific parameters.
 * @param algorithm MAC name.
 * @param key Secret key.
 * @param digest HMAC digest name.
 * @param cipher Underlying block cipher name.
 * @param iv Nonce for GMAC.
 * @param custom Optional KMAC customization bytes.
 * @param outputLength Optional tag size.
 */
Mac::Mac(
    std::string_view           algorithm,
    ByteView                   key,
    std::string_view           digest,
    std::string_view           cipher,
    ByteView                   iv,
    ByteView                   custom,
    std::optional<std::size_t> outputLength)
    : state_(std::make_unique<State>()) {
    Detail::Begin();
    const auto                                  name = Detail::Name(algorithm);
    const Detail::Handle<EVP_MAC, EVP_MAC_free> mac(EVP_MAC_fetch(nullptr, name.c_str(), nullptr));
    if (!mac) {
        Detail::Fail("fetch MAC");
    }
    state_->context_.reset(EVP_MAC_CTX_new(mac.get()));
    if (!state_->context_) {
        Detail::Fail("allocate MAC context");
    }

    auto digestName = digest.empty() ? std::string{} : Detail::Name(digest);
    if (!digestName.empty()) {
        const auto md = Detail::FetchDigest(digestName.c_str());
        digestName    = EVP_MD_get0_name(md.get());
    }
    auto       cipherName = cipher.empty() ? std::string{} : Detail::Name(cipher);
    OSSL_PARAM params[6];
    auto*      next = params;
    if (!digestName.empty()) {
        *next++ = OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_DIGEST, digestName.data(), 0);
    }
    if (!cipherName.empty()) {
        *next++ = OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_CIPHER, cipherName.data(), 0);
    }
    if (!iv.empty()) {
        *next++ = OSSL_PARAM_construct_octet_string(
            OSSL_MAC_PARAM_IV, const_cast<unsigned char*>(iv.data()), iv.size());
    }
    if (!custom.empty()) {
        *next++ = OSSL_PARAM_construct_octet_string(
            OSSL_MAC_PARAM_CUSTOM, const_cast<unsigned char*>(custom.data()), custom.size());
    }
    if (outputLength) {
        *next++ = OSSL_PARAM_construct_size_t(OSSL_MAC_PARAM_SIZE, &*outputLength);
    }
    *next = OSSL_PARAM_construct_end();
    Detail::Check(
        EVP_MAC_init(state_->context_.get(), Detail::Data(key), key.size(), params), "start MAC");
}

/**
 * @brief Releases provider state and keys.
 */
Mac::~Mac() = default;

/**
 * @brief Transfers provider state.
 */
Mac::Mac(Mac&&) noexcept = default;

/**
 * @brief Replaces provider state.
 * @return This MAC.
 */
Mac& Mac::operator=(Mac&&) noexcept = default;

/**
 * @brief Authenticates a message fragment.
 * @param data Message to append.
 * @return This MAC.
 */
Mac& Mac::Update(ByteView data) {
    if (!state_ || state_->finalized_) {
        throw std::logic_error("MAC is finalized");
    }
    Detail::Begin();
    Detail::Check(
        EVP_MAC_update(state_->context_.get(), Detail::Data(data), data.size()), "update MAC");
    return *this;
}

/**
 * @brief Retrieves the tag and makes further updates invalid.
 * @return Raw authentication tag.
 */
Bytes Mac::Final() {
    if (!state_ || state_->finalized_) {
        throw std::logic_error("MAC is finalized");
    }
    Detail::Begin();
    Bytes         result(EVP_MAC_CTX_get_mac_size(state_->context_.get()));
    std::size_t   length = 0;
    unsigned char empty  = 0;
    state_->finalized_   = true;
    Detail::Check(
        EVP_MAC_final(
            state_->context_.get(),
            result.empty() ? &empty : result.data(),
            &length,
            result.size()),
        "finalize MAC");
    result.resize(length);
    return result;
}

}  // namespace XOS::Crypto
