/**
 * @file hash.cc
 * @brief OpenSSL digest contexts and state copying.
 */

#include "hash.h"

#include "detail/openssl.h"

#include <stdexcept>

namespace XOS::Crypto {

/**
 * @brief Owns a digest and tracks whether it can accept more input.
 */
struct Hash::State {
    Detail::DigestContext context_{EVP_MD_CTX_new()};
    std::size_t           length_         = 0;
    std::size_t           default_length_ = 0;
    bool                  xof_            = false;
    bool                  finalized_      = false;
};

/**
 * @brief Fetches and initializes a provider digest.
 * @param algorithm OpenSSL digest name.
 * @param outputLength Optional XOF length.
 */
Hash::Hash(std::string_view algorithm, std::optional<std::size_t> outputLength)
    : state_(std::make_unique<State>()) {
    Detail::Begin();
    const auto name   = Detail::Name(algorithm);
    const auto digest = Detail::FetchDigest(name.c_str());
    if (!state_->context_) {
        Detail::Fail("allocate digest");
    }
    state_->xof_            = EVP_MD_xof(digest.get()) == 1;
    const int defaultLength = EVP_MD_get_size(digest.get());
    // OpenSSL 3.6 does not select a default length for SHAKE.
    if (state_->xof_ && defaultLength <= 0) {
        state_->length_ = EVP_MD_is_a(digest.get(), "SHAKE-128") == 1 ? 16 : 32;
    } else {
        state_->length_ = static_cast<std::size_t>(defaultLength);
    }
    state_->default_length_ = state_->length_;
    if (outputLength) {
        if (!state_->xof_ && *outputLength != state_->length_) {
            throw std::invalid_argument("output length is incompatible with the digest");
        }
        state_->length_ = *outputLength;
    }
    Detail::Check(
        EVP_DigestInit_ex2(state_->context_.get(), digest.get(), nullptr), "start digest");
}

/**
 * @brief Takes ownership of a copied context.
 * @param state Copied state.
 */
Hash::Hash(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {
}

/**
 * @brief Releases the digest state.
 */
Hash::~Hash() = default;

/**
 * @brief Transfers digest state.
 */
Hash::Hash(Hash&&) noexcept = default;

/**
 * @brief Replaces this digest state.
 * @return This object.
 */
Hash& Hash::operator=(Hash&&) noexcept = default;

/**
 * @brief Appends data to an active digest.
 * @param data Message fragment.
 * @return This digest.
 */
Hash& Hash::Update(ByteView data) {
    if (!state_ || state_->finalized_) {
        throw std::logic_error("digest is finalized");
    }
    Detail::Begin();
    Detail::Check(
        EVP_DigestUpdate(state_->context_.get(), Detail::Data(data), data.size()), "update digest");
    return *this;
}

/**
 * @brief Duplicates the provider state and optionally changes its XOF length.
 * @param outputLength Optional override.
 * @return Independent digest.
 */
Hash Hash::Copy(std::optional<std::size_t> outputLength) const {
    if (!state_ || state_->finalized_) {
        throw std::logic_error("digest is finalized");
    }
    const auto length = outputLength.value_or(state_->default_length_);
    if (!state_->xof_ && length != state_->length_) {
        throw std::invalid_argument("output length is incompatible with the digest");
    }
    Detail::Begin();
    auto copy = std::make_unique<State>();
    if (!copy->context_) {
        Detail::Fail("allocate digest copy");
    }
    Detail::Check(EVP_MD_CTX_copy_ex(copy->context_.get(), state_->context_.get()), "copy digest");
    copy->length_         = length;
    copy->default_length_ = state_->default_length_;
    copy->xof_            = state_->xof_;
    return Hash(std::move(copy));
}

/**
 * @brief Finalizes an active digest.
 * @return Raw digest bytes.
 */
Bytes Hash::Digest() {
    if (!state_ || state_->finalized_) {
        throw std::logic_error("digest is finalized");
    }
    Bytes result(state_->length_);
    state_->finalized_ = true;
    Detail::Begin();
    if (state_->xof_) {
        unsigned char empty = 0;
        Detail::Check(
            EVP_DigestFinalXOF(
                state_->context_.get(), result.empty() ? &empty : result.data(), result.size()),
            "finalize XOF");
    } else {
        unsigned int length = 0;
        Detail::Check(
            EVP_DigestFinal_ex(state_->context_.get(), result.data(), &length), "finalize digest");
        result.resize(length);
    }
    return result;
}

/**
 * @brief Hashes a complete message through the same provider as incremental hashing.
 * @param algorithm Digest name.
 * @param data Complete message.
 * @param outputLength Optional XOF length.
 * @return Raw digest bytes.
 */
Bytes HashData(std::string_view algorithm, ByteView data, std::optional<std::size_t> outputLength) {
    Hash hash(algorithm, outputLength);
    return hash.Update(data).Digest();
}

}  // namespace XOS::Crypto
