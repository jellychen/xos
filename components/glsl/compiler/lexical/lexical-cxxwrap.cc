/**
 * @file lexical-cxxwrap.cc
 * @brief Hides the scanner behind inline storage and collects compact errors with reused capacity.
 */

#include "lexical-cxxwrap.h"
#include "lex-lexer.h"
#include <new>
#include <utility>

namespace GLSL {

namespace {

static_assert(sizeof(Lexer) <= 96, "The hidden scanner must fit the public inline storage");
static_assert(
    alignof(Lexer) <= alignof(std::max_align_t),
    "The public storage must align the scanner");

/**
 * @brief Retrieves the live scanner constructed in the wrapper's opaque inline storage.
 * @param storage Aligned bytes containing a placement-constructed Lexer.
 * @return Mutable scanner reference; no allocation or indirection through a heap object occurs.
 */
Lexer& Cursor(std::byte* storage) noexcept {
    return *std::launder(reinterpret_cast<Lexer*>(storage));
}

/**
 * @brief Reads the live scanner without exposing its type in the wrapper's public declaration.
 * @param storage Aligned bytes containing a placement-constructed Lexer.
 * @return Immutable scanner reference.
 */
const Lexer& Cursor(const std::byte* storage) noexcept {
    return *std::launder(reinterpret_cast<const Lexer*>(storage));
}

/**
 * @brief Returns immutable diagnostic text without constructing strings or formatting numbers.
 * @param kind Lexical error or reserved-word kind.
 * @return Static message; non-error kinds produce an empty view.
 */
std::string_view ErrorMessage(LexTokenKind kind) noexcept {
    switch (kind) {
    case LexTokenKind::RESERVED_WORD:           return "Reserved keyword in this language version";
    case LexTokenKind::ERROR_INVALID_CHARACTER: return "Invalid source character";
    case LexTokenKind::ERROR_UNSUPPORTED_OPERATOR:
        return "Operator is unavailable in this language version";
    case LexTokenKind::ERROR_NUL_CHARACTER:  return "Embedded NUL in explicitly sized source";
    case LexTokenKind::ERROR_INVALID_NUMBER: return "Malformed numeric literal";
    case LexTokenKind::ERROR_UNSUPPORTED_LITERAL:
        return "Literal suffix is unavailable in this language version";
    case LexTokenKind::ERROR_UNTERMINATED_COMMENT: return "Unterminated block comment";
    case LexTokenKind::ERROR_INVALID_COMMENT:      return "Comment contains a forbidden NUL byte";
    case LexTokenKind::ERROR_STRING_LITERAL:
        return "Core GLSL and ESSL do not have quoted literals";
    case LexTokenKind::ERROR_INVALID_STRING:         return "Invalid string escape or string length";
    case LexTokenKind::ERROR_UNTERMINATED_STRING:    return "Unterminated quoted construct";
    case LexTokenKind::ERROR_IDENTIFIER_TOO_LONG:    return "Identifier exceeds 1024 characters";
    case LexTokenKind::ERROR_PREPROCESSOR_DIRECTIVE: return "Directive recognition is disabled";
    case LexTokenKind::ERROR_INVALID_OPTIONS:        return "Invalid language profile or version";
    case LexTokenKind::ERROR_SOURCE_TOO_LARGE:
        return "Source exceeds the compact byte-coordinate limit";
    default: return {};
    }
}

}

/**
 * @brief Constructs the scanner directly in opaque storage, leaving error ownership inline.
 * @param options Settings applied to this scanner and subsequent inputs.
 */
LexicalAnalyzer::LexicalAnalyzer(LexOptions options) noexcept : options_(options) {
    new (state_) Lexer({}, options_);
}

/**
 * @brief Runs the hidden destructor and frees overflow errors while preserving caller-owned memory.
 */
LexicalAnalyzer::~LexicalAnalyzer() {
    Cursor(state_).~Lexer();
    if (owns_errors_) {
        delete[] errors_;
    }
}

/**
 * @brief Transfers the cursor and either copies four inline slots or transfers a buffer pointer.
 * @param other Instance left empty, allocation-free and reusable with desktop defaults.
 */
LexicalAnalyzer::LexicalAnalyzer(LexicalAnalyzer&& other) noexcept
    : options_(other.options_),
      error_size_(other.error_size_),
      error_capacity_(other.error_capacity_),
      owns_errors_(other.owns_errors_),
      external_errors_(other.external_errors_),
      storage_failed_(other.storage_failed_) {
    new (state_) Lexer(Cursor(other.state_));
    if (other.errors_ == other.inline_errors_) {
        for (std::size_t i = 0; i < error_size_; ++i) {
            inline_errors_[i] = other.inline_errors_[i];
        }
    } else {
        errors_ = other.errors_;
    }
    other.errors_          = other.inline_errors_;
    other.error_size_      = 0;
    other.error_capacity_  = 4;
    other.owns_errors_     = false;
    other.external_errors_ = false;
    other.storage_failed_  = false;
    other.options_         = {};
    Cursor(other.state_).Reset({}, other.options_);
}

/**
 * @brief Replaces this object's owned storage with a move-constructed representation in place.
 * @param other Source instance; moving an object onto itself is a no-op.
 * @return This instance after ownership and cursor transfer.
 */
LexicalAnalyzer& LexicalAnalyzer::operator=(LexicalAnalyzer&& other) noexcept {
    if (this != &other) {
        this->~LexicalAnalyzer();
        new (this) LexicalAnalyzer(std::move(other));
    }

    return *this;
}

/**
 * @brief Defers new configuration until Reset so an in-progress scan retains consistent rules.
 * @param options Desired next-input policy.
 * @return This instance for chained configuration.
 */
LexicalAnalyzer& LexicalAnalyzer::Configure(LexOptions options) noexcept {
    options_ = options;
    return *this;
}

/**
 * @brief Selects the latest core version of the desired language for the next input.
 * @param enabled Whether to choose ESSL 320 rather than desktop GLSL 460.
 * @return This instance; a following SetVersion overrides the selected default.
 */
LexicalAnalyzer& LexicalAnalyzer::SetGles(bool enabled) noexcept {
    options_.profile_ = enabled ? LexProfile::ESSL : LexProfile::GLSL;
    options_.version_ = enabled ? 320 : 460;
    return *this;
}

/**
 * @brief Sets the explicit next-input version without allocating a settings object.
 * @param version Supported numeric version; zero selects the legacy family default.
 * @return This instance for chained configuration.
 */
LexicalAnalyzer& LexicalAnalyzer::SetVersion(std::uint16_t version) noexcept {
    options_.version_ = version;
    return *this;
}

/**
 * @brief Changes whether future inputs return trivia as physical source-span records.
 * @param enabled Whether to return whitespace, comments and standalone continuations.
 * @return This instance for chained configuration.
 */
LexicalAnalyzer& LexicalAnalyzer::SetEmitTrivia(bool enabled) noexcept {
    options_.emit_trivia_ = enabled;
    return *this;
}

/**
 * @brief Clears per-scan errors while retaining reusable overflow capacity and the chosen buffer.
 * @param source New borrowed immutable bytes; source text is never copied.
 */
void LexicalAnalyzer::Reset(std::string_view source) noexcept {
    Cursor(state_).Reset(source, options_);
    error_size_     = 0;
    storage_failed_ = false;
}

/**
 * @brief Appends an error using inline or caller storage, growing only owned overflow arrays.
 * @param token Compact error record referring to the current source.
 */
void LexicalAnalyzer::RecordError(const LexToken& token) noexcept {
    if (error_size_ == error_capacity_) {
        /**
         * @brief Fixed buffers and an earlier failure never trigger a hidden allocation retry.
         */
        if (external_errors_ || storage_failed_) {
            return;
        }

        if (error_capacity_ > SIZE_MAX / (2 * sizeof(LexToken))) {
            storage_failed_ = true;
            return;
        }

        const auto capacity    = error_capacity_ ? error_capacity_ * 2 : 4;
        auto*      replacement = new (std::nothrow) LexToken[capacity];
        if (!replacement) {
            storage_failed_ = true;
            return;
        }
        for (std::size_t i = 0; i < error_size_; ++i) {
            replacement[i] = errors_[i];
        }

        if (owns_errors_) {
            delete[] errors_;
        }
        errors_         = replacement;
        error_capacity_ = capacity;
        owns_errors_    = true;
    }
    errors_[error_size_++] = token;
}

/**
 * @brief Fetches a token and appends error records only on the exceptional lexical path.
 * @return Next token or stable EOF; no valid token is retained by the wrapper.
 */
LexToken LexicalAnalyzer::Next() noexcept {
    const auto token = Cursor(state_).Next();
    if (LexIsError(token.kind_)) {
        RecordError(token);
    }

    return token;
}

/**
 * @brief Streams into caller-owned token memory without allocating another token collection.
 * @param tokens Writable records, or null for a no-op.
 * @param capacity Writable record count.
 * @return Written count, including an encountered EOF marker.
 */
std::size_t LexicalAnalyzer::Read(LexToken* tokens, std::size_t capacity) noexcept {
    if (!tokens) {
        return 0;
    }
    std::size_t count = 0;
    while (count < capacity) {
        tokens[count++] = Next();
        if (tokens[count - 1].kind_ == LexTokenKind::END_OF_INPUT) {
            break;
        }
    }

    return count;
}

/**
 * @brief Validates a complete input using the same streaming path as Next and Read.
 * @param source Borrowed source kept alive for subsequent text/error inspection.
 * @return True when no lexical errors or error-storage failures occurred.
 */
bool LexicalAnalyzer::Process(std::string_view source) noexcept {
    Reset(source);
    while (Next().kind_ != LexTokenKind::END_OF_INPUT) {
    }

    return GetErrorCount() == 0 && !storage_failed_;
}

/**
 * @brief Returns a checked view into the original input without copying or normalizing bytes.
 * @param token Record relative to the current source.
 * @return Borrowed raw spelling or an empty view for invalid bounds.
 */
std::string_view LexicalAnalyzer::GetText(const LexToken& token) const noexcept {
    return Cursor(state_).GetText(token);
}

/**
 * @brief Copies logical spelling directly into caller memory, or computes its required length.
 * @param token Current-source record.
 * @param destination Writable bytes, or null for a query.
 * @param capacity Writable byte count without an implicit NUL terminator.
 * @return Required logical byte count, even when capacity is smaller.
 */
std::size_t LexicalAnalyzer::CopySpelling(
    const LexToken& token,
    char*           destination,
    std::size_t     capacity) const noexcept {
    return Cursor(state_).CopySpelling(token, destination, capacity);
}

/**
 * @brief Borrows stored diagnostics without creating an array or copying their token records.
 * @return Immutable view in recognition order; inspect GetUnstoredErrorCount for omitted records.
 */
LexTokenView LexicalAnalyzer::GetErrors() const noexcept {
    return {errors_, error_size_};
}

/**
 * @brief Reads the hidden scanner's complete error counter, including unstored errors.
 * @return Lexical error count since the most recent Reset.
 */
std::uint32_t LexicalAnalyzer::GetErrorCount() const noexcept {
    return Cursor(state_).GetErrorCount();
}

/**
 * @brief Distinguishes a complete diagnostic view from fixed-buffer or allocation truncation.
 * @return Number of errors observed but not retained as records.
 */
std::size_t LexicalAnalyzer::GetUnstoredErrorCount() const noexcept {
    return static_cast<std::size_t>(GetErrorCount()) - error_size_;
}

/**
 * @brief Supplies a static explanation for one retained error without per-error string allocation.
 * @param index Stored-record index.
 * @return Message text or an empty view for an out-of-range index.
 */
std::string_view LexicalAnalyzer::GetErrorMessage(std::size_t index) const noexcept {
    return index < error_size_ ? ErrorMessage(errors_[index].kind_) : std::string_view{};
}

/**
 * @brief Reports an owned error-array growth failure independently of ordinary lexical errors.
 * @return Whether the current scan exhausted its error-storage allocation path.
 */
bool LexicalAnalyzer::HasStorageFailure() const noexcept {
    return storage_failed_;
}

/**
 * @brief Selects fixed caller-owned storage and releases any previous owned overflow array.
 * @param storage Writable records, or null to disable storing records while still counting errors.
 * @param capacity Writable record count; no fallback heap allocation is performed.
 * @return This instance with a cleared stored-error view; Reset starts the next scan.
 */
LexicalAnalyzer& LexicalAnalyzer::SetErrorBuffer(LexToken* storage, std::size_t capacity) noexcept {
    if (owns_errors_) {
        delete[] errors_;
    }
    errors_          = storage;
    error_size_      = 0;
    error_capacity_  = storage ? capacity : 0;
    owns_errors_     = false;
    external_errors_ = true;
    storage_failed_  = false;
    return *this;
}

/**
 * @brief Restores owned error collection while reusing an already owned overflow allocation.
 * @return This instance with a cleared stored-error view; Reset starts the next scan.
 */
LexicalAnalyzer& LexicalAnalyzer::UseOwnedErrorBuffer() noexcept {
    if (!owns_errors_) {
        errors_         = inline_errors_;
        error_capacity_ = 4;
    }
    error_size_      = 0;
    external_errors_ = false;
    storage_failed_  = false;
    return *this;
}

}
