/**
 * @file cipher-context.cc
 * @brief Encryption, decryption and AEAD sequencing.
 */

#include "cipher-context.h"

#include "openssl-support.h"

#include <functional>
#include <limits>
#include <stdexcept>

#include <openssl/objects.h>

namespace XOS::Crypto::Detail {

/**
 * @brief Holds one active provider cipher and its call-order flags.
 */
struct CipherContext::State {
    Handle<EVP_CIPHER_CTX, EVP_CIPHER_CTX_free> context_;
    Bytes                                       tag_;  // Supplied or generated authentication tag.
    std::size_t                                 tag_length_ = 0;   // Selected tag length for AEAD.
    std::optional<std::size_t>                  ccm_length_;       // Declared CCM payload size.
    bool                                        encrypt_ = false;  // Direction of the transform.
    std::size_t update_headroom_ = 0;      // Fixed maximum expansion for a provider update.
    bool        aead_            = false;  // Whether the cipher requires a tag.
    bool        ccm_failed_      = false;  // CCM provider rejection to report at finalization.
    bool        ccm_             = false;  // Whether the payload must be supplied in one update.
    bool        gcm_             = false;  // Whether variable GCM tag lengths are supported.
    bool        wrap_            = false;  // Whether wrapping can add up to two blocks.
    bool        fixed_tag_       = false;  // Whether a tag length was specified by the caller.
    bool        started_         = false;  // Whether any payload has been supplied.
    bool        finalized_       = false;  // Whether the context can accept no further input.
    bool        succeeded_       = false;  // Whether finalization completed.
};

namespace {

/**
 * @brief Tests a GCM tag length allowed by the Node.js API.
 * @param length Tag length in bytes.
 * @return True for GCM tag sizes accepted by this interface.
 */
bool ValidGcmTag(std::size_t length) {
    return length == 4 || length == 8 || (length >= 12 && length <= 16);
}

}  // namespace

/**
 * @brief Applies provider length controls before introducing key material.
 * @param encrypt Cipher direction.
 * @param algorithm OpenSSL cipher name.
 * @param key Secret key.
 * @param iv Initialization vector.
 * @param tagLength Explicit AEAD tag size, when supplied.
 */
CipherContext::CipherContext(
    bool                       encrypt,
    std::string_view           algorithm,
    ByteView                   key,
    ByteView                   iv,
    std::optional<std::size_t> tagLength)
    : state_(std::make_unique<State>()) {
    Begin();
    const auto                                name = Name(algorithm);
    const Handle<EVP_CIPHER, EVP_CIPHER_free> cipher(
        EVP_CIPHER_fetch(nullptr, name.c_str(), nullptr));
    state_->context_.reset(EVP_CIPHER_CTX_new());
    auto* context = state_->context_.get();
    if (!cipher || !context) {
        Fail("fetch cipher");
    }
    if (!IsMessageCipher(cipher.get())) {
        throw std::invalid_argument("cipher requires TLS record controls");
    }

    const int  mode    = EVP_CIPHER_get_mode(cipher.get());
    const bool ocb     = mode == EVP_CIPH_OCB_MODE;
    state_->aead_      = (EVP_CIPHER_get_flags(cipher.get()) & EVP_CIPH_FLAG_AEAD_CIPHER) != 0;
    state_->ccm_       = mode == EVP_CIPH_CCM_MODE;
    state_->gcm_       = mode == EVP_CIPH_GCM_MODE;
    state_->wrap_      = mode == EVP_CIPH_WRAP_MODE;
    state_->fixed_tag_ = tagLength.has_value();
    state_->encrypt_   = encrypt;
    if ((state_->ccm_ || ocb) && !tagLength) {
        throw std::invalid_argument("CCM and OCB require an authentication tag length");
    }
    if (tagLength && (!state_->aead_ || *tagLength == 0 || *tagLength > 16 ||
                      (state_->gcm_ && !ValidGcmTag(*tagLength)))) {
        throw std::invalid_argument("invalid authentication tag length");
    }
    if (state_->aead_) {
        state_->tag_length_ = tagLength.value_or(16);
    }
    Check(
        EVP_CipherInit_ex2(context, cipher.get(), nullptr, nullptr, encrypt, nullptr),
        "initialize cipher");

    const int ivLength = IntSize(iv.size());
    // The fetched CCM descriptor length can differ from a fresh context's default.
    if (state_->ccm_ || ivLength != EVP_CIPHER_get_iv_length(cipher.get())) {
        if (!state_->aead_) {
            throw std::invalid_argument("invalid IV length");
        }
        Check(
            EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_AEAD_SET_IVLEN, ivLength, nullptr),
            "set cipher IV length");
    }
    if (ocb || state_->ccm_) {
        Check(
            EVP_CIPHER_CTX_ctrl(
                context, EVP_CTRL_AEAD_SET_TAG, IntSize(state_->tag_length_), nullptr),
            "configure cipher tag");
    }
    Check(EVP_CIPHER_CTX_set_key_length(context, IntSize(key.size())), "set cipher key length");
    Check(
        EVP_CipherInit_ex2(
            context, nullptr, Data(key), iv.empty() ? nullptr : iv.data(), encrypt, nullptr),
        "set cipher key and IV");
    const auto blockSize = static_cast<std::size_t>(EVP_CIPHER_CTX_get_block_size(context));
    // CMS 3DES wrap adds an IV and checksum. Padded AES wrap may also add two blocks.
    state_->update_headroom_ = state_->wrap_ ? 2 * blockSize : blockSize;
}

/**
 * @brief Releases the cipher context.
 */
CipherContext::~CipherContext() = default;

/**
 * @brief Transfers the complete cipher state.
 */
CipherContext::CipherContext(CipherContext&&) noexcept = default;

/**
 * @brief Replaces the complete cipher state.
 * @return This cipher context.
 */
CipherContext& CipherContext::operator=(CipherContext&&) noexcept = default;

/**
 * @brief Rejects a moved-from or finalized stream.
 */
void CipherContext::RequireActive() const {
    if (!state_ || state_->finalized_) {
        throw std::logic_error("cipher is finalized");
    }
}

/**
 * @brief Declares the total CCM length before AAD and payload updates.
 * @param length Message length in bytes.
 */
void CipherContext::ConfigureCcm(std::size_t length) {
    if (state_->ccm_length_) {
        if (*state_->ccm_length_ != length) {
            throw std::invalid_argument("CCM payload length differs from its declared length");
        }
        return;
    }
    if (!state_->encrypt_ && state_->tag_.empty()) {
        throw std::logic_error("CCM requires the tag before AAD or ciphertext");
    }
    int ignored = 0;
    Check(
        EVP_CipherUpdate(state_->context_.get(), nullptr, &ignored, nullptr, IntSize(length)),
        "set CCM plaintext length");
    state_->ccm_length_ = length;
}

/**
 * @brief Computes the provider's maximum output including buffered block overhead.
 * @param inputSize Input size in bytes.
 * @return Required output capacity.
 */
std::size_t CipherContext::UpdateBufferSize(std::size_t inputSize) const {
    RequireActive();
    const auto     headroom   = state_->update_headroom_;
    constexpr auto kMaxOutput = static_cast<std::size_t>(std::numeric_limits<int>::max());
    if (headroom > kMaxOutput || inputSize > kMaxOutput - headroom) {
        throw std::length_error("cipher update exceeds the output size limit");
    }
    return inputSize + headroom;
}

/**
 * @brief Submits a payload fragment with an internally owned destination.
 * @param data Payload bytes.
 * @return Output for the fragment.
 */
Bytes CipherContext::Update(ByteView data) {
    Bytes output(UpdateBufferSize(data.size()));
    output.resize(WriteUpdate(data, output));
    return output;
}

/**
 * @brief Checks the caller buffer before mutating the provider context.
 * @param data Payload bytes.
 * @param output Destination buffer.
 * @return Number of bytes written.
 */
std::size_t CipherContext::UpdateInto(ByteView data, std::span<std::uint8_t> output) {
    const auto size = UpdateBufferSize(data.size());
    if (output.size() < size) {
        throw std::length_error("buffer is too small for the cipher update");
    }
    auto                                 destination = output.first(size);
    const std::less<const std::uint8_t*> before;
    if (!data.empty() && !destination.empty() &&
        before(data.data(), destination.data() + destination.size()) &&
        before(destination.data(), data.data() + data.size())) {
        throw std::invalid_argument("cipher input and output overlap");
    }
    return WriteUpdate(data, destination);
}

/**
 * @brief Transforms a payload fragment into a checked destination.
 * @param data Payload bytes.
 * @param output Validated destination.
 * @return Number of bytes written.
 */
std::size_t CipherContext::WriteUpdate(ByteView data, std::span<std::uint8_t> output) {
    auto* context = state_->context_.get();
    Begin();
    if (state_->ccm_) {
        if (state_->started_) {
            throw std::logic_error("CCM requires a single payload update");
        }
        ConfigureCcm(data.size());
    }
    state_->started_ = true;
    int written      = 0;
    if (EVP_CipherUpdate(
            context, output.data(), &written, Data(data), static_cast<int>(data.size())) != 1) {
        OPENSSL_cleanse(output.data(), output.size());
        if (state_->ccm_ && !state_->encrypt_) {
            // CCM authenticates in Update; expose decryption failures at Final.
            state_->ccm_failed_ = true;
            Begin();
            return 0;
        }
        state_->finalized_ = true;
        Fail("update cipher");
    }
    if (written < 0 || static_cast<std::size_t>(written) > output.size()) {
        state_->finalized_ = true;
        OPENSSL_cleanse(output.data(), output.size());
        Fail("cipher update returned an invalid output size");
    }
    return static_cast<std::size_t>(written);
}

/**
 * @brief Returns buffered ciphertext or verified buffered plaintext.
 * @return Output from cipher finalization.
 */
Bytes CipherContext::Final() {
    RequireActive();
    Begin();
    auto* context = state_->context_.get();
    if (state_->aead_ && !state_->encrypt_ && state_->tag_.empty()) {
        state_->finalized_ = true;
        throw std::logic_error("missing cipher authentication tag");
    }
    if (state_->ccm_ && !state_->started_) {
        static_cast<void>(Update({}));
    }
    if (state_->ccm_failed_) {
        state_->finalized_ = true;
        Fail("authenticate CCM ciphertext");
    }
    const auto blockSize = static_cast<std::size_t>(EVP_CIPHER_CTX_get_block_size(context));
    // A stream-mode provider commonly reports a one-byte block and writes nothing at final.
    // Keep that path on the stack and retain a full buffer for modes with pending blocks.
    std::uint8_t singleByte = 0;
    Bytes        output(blockSize > 1 ? blockSize : 0);
    auto*        destination = output.empty() ? &singleByte : output.data();
    state_->finalized_       = true;
    int written              = 0;
    if (EVP_CipherFinal_ex(context, destination, &written) != 1) {
        OPENSSL_cleanse(destination, output.empty() ? 1 : output.size());
        Fail("finalize cipher or authenticate ciphertext");
    }
    if (state_->aead_ && state_->encrypt_) {
        state_->tag_.resize(state_->tag_length_);
        Check(
            EVP_CIPHER_CTX_ctrl(
                context, EVP_CTRL_AEAD_GET_TAG, IntSize(state_->tag_.size()), state_->tag_.data()),
            "get encryption tag");
    }
    state_->succeeded_ = true;
    if (output.empty()) {
        return written == 0 ? Bytes{} : Bytes{singleByte};
    }
    output.resize(static_cast<std::size_t>(written));
    return output;
}

/**
 * @brief Selects block padding on an active provider context.
 * @param enabled Whether to pad and remove padding.
 */
void CipherContext::SetAutoPadding(bool enabled) {
    RequireActive();
    Begin();
    Check(EVP_CIPHER_CTX_set_padding(state_->context_.get(), enabled), "configure cipher padding");
}

/**
 * @brief Declares associated data before transforming the message.
 * @param data Associated data bytes.
 * @param plaintextLength Whole plaintext length for CCM.
 */
void CipherContext::SetAAD(ByteView data, std::optional<std::size_t> plaintextLength) {
    RequireActive();
    if (!state_->aead_ || state_->started_) {
        throw std::logic_error("associated data requires an unused AEAD cipher");
    }
    const int length = IntSize(data.size());
    Begin();
    if (state_->ccm_) {
        if (!plaintextLength) {
            throw std::invalid_argument("CCM requires the plaintext length");
        }
        ConfigureCcm(*plaintextLength);
    }
    int ignored = 0;
    Check(
        EVP_CipherUpdate(state_->context_.get(), nullptr, &ignored, Data(data), length),
        "authenticate associated data");
}

/**
 * @brief Configures the tag on an active decryption context.
 * @param tag Received authentication tag.
 */
void CipherContext::SetAuthTag(ByteView tag) {
    RequireActive();
    if (!state_->aead_ || state_->encrypt_ || !state_->tag_.empty() ||
        (state_->ccm_ && state_->started_)) {
        throw std::logic_error("cannot set an authentication tag in this cipher state");
    }
    const bool variableGcm = state_->gcm_ && !state_->fixed_tag_;
    if (variableGcm ? !ValidGcmTag(tag.size()) : tag.size() != state_->tag_length_) {
        throw std::invalid_argument("invalid authentication tag length");
    }
    Bytes copy(tag.begin(), tag.end());
    Begin();
    Check(
        EVP_CIPHER_CTX_ctrl(
            state_->context_.get(), EVP_CTRL_AEAD_SET_TAG, IntSize(copy.size()), copy.data()),
        "set decryption tag");
    state_->tag_ = std::move(copy);
}

/**
 * @brief Returns a tag only after successful authenticated encryption.
 * @return Copy of the authentication tag.
 */
Bytes CipherContext::GetAuthTag() const {
    if (!state_ || !state_->aead_ || !state_->encrypt_ || !state_->succeeded_) {
        throw std::logic_error("encryption authentication tag is unavailable");
    }
    return state_->tag_;
}

}  // namespace XOS::Crypto::Detail
