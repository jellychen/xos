/**
 * @file hash.cc
 * @brief OpenSSL digest contexts and state copying.
 */

#include "hash.h"

#include "openssl-support.h"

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

namespace {

/**
 * @brief Selects the default length for a fetched digest.
 * @param digest Provider digest.
 * @param xof Whether the algorithm supports extendable output.
 * @return Default digest size in bytes.
 */
std::size_t DefaultLength(const EVP_MD* digest, bool xof) {
    const int length = EVP_MD_get_size(digest);
    if (length >= 0 && (length != 0 || !xof)) {
        return static_cast<std::size_t>(length);
    }
    // OpenSSL 3.6 does not select a default SHAKE length.
    if (xof) {
        return EVP_MD_is_a(digest, "SHAKE-128") == 1 ? 16 : 32;
    }
    Detail::Fail("get digest length");
}

/**
 * @brief Checks a fixed digest length or chooses the requested XOF length.
 * @param defaultLength Default digest length.
 * @param xof Whether a nondefault length is permitted.
 * @param outputLength Optional requested length.
 * @return Selected length in bytes.
 */
std::size_t
SelectLength(std::size_t defaultLength, bool xof, std::optional<std::size_t> outputLength) {
    const auto length = outputLength.value_or(defaultLength);
    if (!xof && length != defaultLength) {
        throw std::invalid_argument("output length is incompatible with the digest");
    }
    return length;
}

/**
 * @brief Selects just the prefix to be written without changing a short destination.
 * @param output Caller-provided storage.
 * @param length Requested output length.
 * @return Destination prefix.
 */
std::span<std::uint8_t> OutputPrefix(std::span<std::uint8_t> output, std::size_t length) {
    if (length > output.size()) {
        throw std::length_error("buffer is too small for the digest");
    }
    return output.first(length);
}

/**
 * @brief Finalizes an initialized digest into a destination of the selected length.
 * @param context Active digest context.
 * @param xof Whether the digest uses extendable output.
 * @param output Output span of the selected length.
 * @return Bytes written.
 */
std::size_t Finalize(EVP_MD_CTX* context, bool xof, std::span<std::uint8_t> output) {
    unsigned char empty = 0;
    auto*         data  = output.empty() ? &empty : output.data();
    if (xof) {
        Detail::Check(EVP_DigestFinalXOF(context, data, output.size()), "finalize XOF");
        return output.size();
    }
    unsigned int length = 0;
    Detail::Check(EVP_DigestFinal_ex(context, data, &length), "finalize digest");
    return length;
}

/**
 * @brief Hashes a complete message with the fetched digest.
 * @param digest Provider digest.
 * @param xof Whether the digest uses extendable output.
 * @param data Complete message.
 * @param output Destination sized for this digest.
 * @return Bytes written.
 */
std::size_t
WriteHash(const EVP_MD* digest, bool xof, ByteView data, std::span<std::uint8_t> output) {
    if (!xof) {
        unsigned int  length = 0;
        unsigned char empty  = 0;
        auto*         dest   = output.empty() ? &empty : output.data();
        Detail::Check(
            EVP_Digest(Detail::Data(data), data.size(), dest, &length, digest, nullptr),
            "digest message");
        return length;
    }
    const Detail::DigestContext context(EVP_MD_CTX_new());
    if (!context) {
        Detail::Fail("allocate digest");
    }
    Detail::Check(EVP_DigestInit_ex2(context.get(), digest, nullptr), "start digest");
    Detail::Check(
        EVP_DigestUpdate(context.get(), Detail::Data(data), data.size()), "update digest");
    return Finalize(context.get(), true, output);
}

}  // namespace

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
    state_->default_length_ = DefaultLength(digest.get(), state_->xof_);
    state_->length_         = SelectLength(state_->default_length_, state_->xof_, outputLength);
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
 * @brief Reinitializes the existing provider context without fetching an algorithm.
 * @return This digest.
 */
Hash& Hash::Reset() {
    if (!state_) {
        throw std::logic_error("digest has been moved");
    }
    Detail::Begin();
    state_->finalized_ = true;
    Detail::Check(EVP_DigestInit_ex2(state_->context_.get(), nullptr, nullptr), "reset digest");
    state_->finalized_ = false;
    return *this;
}

/**
 * @brief Processes an independent message with one validation and error-handling scope.
 * @param data Complete message.
 * @param output Caller-owned digest storage.
 * @return Bytes written.
 */
std::size_t Hash::ResetAndDigestInto(ByteView data, std::span<std::uint8_t> output) {
    const auto destination = OutputPrefix(output, DigestSize());
    auto*      context     = state_->context_.get();
    Detail::Begin();
    state_->finalized_ = true;
    Detail::Check(EVP_DigestInit_ex2(context, nullptr, nullptr), "reset digest");
    Detail::Check(EVP_DigestUpdate(context, Detail::Data(data), data.size()), "update digest");
    return Finalize(context, state_->xof_, destination);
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
    const auto length = SelectLength(state_->default_length_, state_->xof_, outputLength);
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
 * @brief Reads the selected output length.
 * @return Configured length in bytes.
 */
std::size_t Hash::DigestSize() const {
    if (!state_) {
        throw std::logic_error("digest has been moved");
    }
    return state_->length_;
}

/**
 * @brief Validates the destination before consuming the active digest.
 * @param output Output buffer with capacity for this digest.
 * @return Bytes written.
 */
std::size_t Hash::DigestInto(std::span<std::uint8_t> output) {
    if (!state_ || state_->finalized_) {
        throw std::logic_error("digest is finalized");
    }
    const auto dest    = OutputPrefix(output, state_->length_);
    state_->finalized_ = true;
    Detail::Begin();
    return Finalize(state_->context_.get(), state_->xof_, dest);
}

/**
 * @brief Allocates a result and finalizes an active digest into it.
 * @return Raw digest bytes.
 */
Bytes Hash::Digest() {
    if (!state_ || state_->finalized_) {
        throw std::logic_error("digest is finalized");
    }
    Bytes result(state_->length_);
    result.resize(DigestInto(result));
    return result;
}

/**
 * @brief Hashes a complete message without constructing an incremental hash object.
 * @param algorithm Digest name.
 * @param data Complete message.
 * @param outputLength Optional XOF length.
 * @return Raw digest bytes.
 */
Bytes HashData(std::string_view algorithm, ByteView data, std::optional<std::size_t> outputLength) {
    Detail::Begin();
    const auto name   = Detail::Name(algorithm);
    const auto digest = Detail::FetchDigest(name.c_str());
    const bool xof    = EVP_MD_xof(digest.get()) == 1;
    Bytes      result(SelectLength(DefaultLength(digest.get(), xof), xof, outputLength));
    result.resize(WriteHash(digest.get(), xof, data, result));
    return result;
}

/**
 * @brief Hashes a complete message into the validated destination prefix.
 * @param algorithm Digest name.
 * @param data Complete message.
 * @param output Destination for the digest.
 * @param outputLength Optional XOF length.
 * @return Bytes written.
 */
std::size_t HashDataInto(
    std::string_view           algorithm,
    ByteView                   data,
    std::span<std::uint8_t>    output,
    std::optional<std::size_t> outputLength) {
    Detail::Begin();
    const auto name   = Detail::Name(algorithm);
    const auto digest = Detail::FetchDigest(name.c_str());
    const bool xof    = EVP_MD_xof(digest.get()) == 1;
    const auto length = SelectLength(DefaultLength(digest.get(), xof), xof, outputLength);
    return WriteHash(digest.get(), xof, data, OutputPrefix(output, length));
}

}  // namespace XOS::Crypto
