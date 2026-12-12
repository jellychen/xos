/**
 * @file lex-lexer.cc
 * @brief Executes finite lexical automata over borrowed bytes without allocating token storage.
 */

#include "lex-lexer.h"
#include "lex-tables.h"

namespace GLSL {

namespace {

/**
 * @brief Tests the case-sensitive ASCII identifier alphabet independently of the process locale.
 * @param ch Unsigned byte or the -1 end marker.
 * @return Whether the byte can begin an identifier.
 */
constexpr bool IsIdentifierStart(int ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
}

/**
 * @brief Tests the ASCII decimal digit alphabet without invoking locale-aware library routines.
 * @param ch Unsigned byte or the -1 end marker.
 * @return Whether the byte is a decimal digit.
 */
constexpr bool IsDigit(int ch) noexcept {
    return ch >= '0' && ch <= '9';
}

/**
 * @brief Recognizes the six whitespace characters permitted during GLSL/ESSL source processing.
 * @param ch Unsigned byte or normalized LF.
 * @return Whether the character separates lexical tokens.
 */
constexpr bool IsWhitespace(int ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\v' || ch == '\f' || ch == '\n';
}

/**
 * @brief Reads one original directive byte, skipping only original continuation pairs.
 * @param text Raw directive span.
 * @param offset Cursor advanced past eligible continuation pairs.
 * @param splice Whether the selected version supports continuation removal.
 * @return Unsigned byte, or -1 at the end of this bounded view.
 */
int DirectivePeek(std::string_view text, std::size_t& offset, bool splice) noexcept {
    while (splice && offset + 1 < text.size() && text[offset] == '\\' &&
           (text[offset + 1] == '\n' || text[offset + 1] == '\r')) {
        const char first = text[offset + 1];
        offset += 2;
        if (offset < text.size() && (text[offset] == '\n' || text[offset] == '\r') &&
            text[offset] != first) {
            ++offset;
        }
    }

    return offset < text.size() ? static_cast<unsigned char>(text[offset]) : -1;
}

/**
 * @brief Skips directive whitespace and comments while retaining original source ownership.
 * @param text Bounded raw directive bytes.
 * @param offset Cursor advanced past trivia.
 * @param splice Whether original continuation pairs are removed.
 */
void DirectiveTrivia(std::string_view text, std::size_t& offset, bool splice) noexcept {
    for (;;) {
        const int ch = DirectivePeek(text, offset, splice);
        if (IsWhitespace(ch) || ch == '\r') {
            ++offset;
        } else if (ch == '/' && offset + 1 < text.size() && text[offset + 1] == '*') {
            offset += 2;
            bool star = false;
            while (DirectivePeek(text, offset, splice) >= 0) {
                const int current = DirectivePeek(text, offset, splice);
                ++offset;
                if (star && current == '/') {
                    break;
                }
                star = current == '*';
            }
        } else {
            return;
        }
    }
}

/**
 * @brief Copies one bounded metadata word into caller stack storage, with no line-size limit.
 * @param text Original directive bytes; arbitrary intervening comments are skipped by cursor.
 * @param offset Cursor advanced past the logical word.
 * @param splice Whether original continuation pairs are removed.
 * @param word Caller-owned character buffer.
 * @param capacity Writable byte count.
 * @return Borrowed word in caller memory, or empty for an oversized or absent metadata word.
 */
std::string_view DirectiveWord(
    std::string_view text,
    std::size_t&     offset,
    bool             splice,
    char*            word,
    std::size_t      capacity) noexcept {
    DirectiveTrivia(text, offset, splice);
    std::size_t length = 0;
    for (;;) {
        const int ch = DirectivePeek(text, offset, splice);
        if (!IsIdentifierStart(ch) && !IsDigit(ch)) {
            break;
        }

        if (length < capacity) {
            word[length] = static_cast<char>(ch);
        }
        ++length;
        ++offset;
    }

    return length <= capacity ? std::string_view(word, length) : std::string_view{};
}

/**
 * @brief Finds one version's static keyword mask without allocating or maintaining a registry.
 * @param profile Selected language family.
 * @param version Numeric language version.
 * @return One supported version bit, or zero for an unsupported version.
 */
std::uint16_t VersionMask(LexProfile profile, std::uint16_t version) noexcept {
    constexpr std::uint16_t desktop[] = {
        110, 120, 130, 140, 150, 330, 400, 410, 420, 430, 440, 450, 460};
    constexpr std::uint16_t embedded[] = {100, 300, 310, 320};
    const auto*             versions   = profile == LexProfile::ESSL ? embedded : desktop;
    const std::size_t       count      = profile == LexProfile::ESSL ? 4 : 13;
    for (std::size_t i = 0; i < count; ++i) {
        if (versions[i] == version) {
            return static_cast<std::uint16_t>(1u << i);
        }
    }

    return 0;
}

/**
 * @brief Identifies integer operators reserved in desktop 110/120 and ESSL 100.
 * @param kind Concrete operator accepted by the operator trie.
 * @return Whether this operator requires desktop 130 or ESSL 300.
 */
bool IsIntegerOperator(LexTokenKind kind) noexcept {
    switch (kind) {
    case LexTokenKind::PERCENT:
    case LexTokenKind::BITWISE_NOT:
    case LexTokenKind::BITWISE_AND:
    case LexTokenKind::BITWISE_OR:
    case LexTokenKind::BITWISE_XOR:
    case LexTokenKind::SHIFT_LEFT:
    case LexTokenKind::SHIFT_RIGHT:
    case LexTokenKind::MODULO_ASSIGN:
    case LexTokenKind::AND_ASSIGN:
    case LexTokenKind::OR_ASSIGN:
    case LexTokenKind::XOR_ASSIGN:
    case LexTokenKind::SHIFT_LEFT_ASSIGN:
    case LexTokenKind::SHIFT_RIGHT_ASSIGN: return true;
    default:                               return false;
    }
}

}

/**
 * @brief Initializes an allocation-free cursor and validates compact-coordinate limits.
 * @param source Borrowed immutable source bytes.
 * @param options Explicit language and scanning policy; directives do not override it.
 */
Lexer::Lexer(std::string_view source, LexOptions options) noexcept {
    Reset(source, options);
}

/**
 * @brief Resolves the language version and resets every piece of request-local cursor state.
 * @param source New borrowed immutable bytes, valid throughout scanning.
 * @param options Lexical policy; invalid versions produce one error token before stable EOF.
 */
void Lexer::Reset(std::string_view source, LexOptions options) noexcept {
    source_           = source;
    options_          = options;
    offset_           = 0;
    line_             = 1;
    line_offset_      = 0;
    error_count_      = 0;
    version_mask_     = 0;
    pending_error_    = LexTokenKind::END_OF_INPUT;
    directive_prefix_ = true;
    finished_         = false;

    if (source.size() > MaxSourceSize()) {
        /**
         * @brief A rejected view is never dereferenced or truncated to a misleading 32-bit
         * location.
         */
        source_        = {};
        pending_error_ = LexTokenKind::ERROR_SOURCE_TOO_LARGE;
        return;
    }

    if (!options_.version_) {
        options_.version_ = options_.profile_ == LexProfile::ESSL ? 100 : 110;
    }

    version_mask_ = VersionMask(options_.profile_, options_.version_);

    if (!version_mask_ ||
        (options_.profile_ != LexProfile::GLSL && options_.profile_ != LexProfile::ESSL)) {
        source_        = {};
        pending_error_ = LexTokenKind::ERROR_INVALID_OPTIONS;
    }
}

/**
 * @brief Enables splicing only in versions whose core source-processing rules define it.
 * @return Whether original backslash-newline pairs are removed before recognition.
 */
bool Lexer::SplicesEnabled() const noexcept {
    return options_.splice_lines_ &&
           (options_.profile_ == LexProfile::ESSL ? options_.version_ >= 300
                                                  : options_.version_ >= 420);
}

/**
 * @brief Measures one original newline without assuming NUL termination or a trailing sentinel.
 * @param at Raw source byte index.
 * @return Two for CRLF/LFCR, one for CR/LF, or zero for another byte/EOF.
 */
std::uint32_t Lexer::NewlineWidth(std::uint32_t at) const noexcept {
    if (at >= source_.size() || (source_[at] != '\r' && source_[at] != '\n')) {
        return 0;
    }

    if (at + 1 < source_.size() && (source_[at + 1] == '\r' || source_[at + 1] == '\n') &&
        source_[at + 1] != source_[at]) {
        return 2;
    }

    return 1;
}

/**
 * @brief Reads logical lookahead by walking original bytes, without creating a normalized copy.
 * @param ahead Number of logical characters to skip.
 * @return Unsigned byte, normalized newline, or -1 when no logical character remains.
 */
int Lexer::Peek(std::uint32_t ahead) const noexcept {
    auto at = offset_;
    if (ahead == 0) {
        if (at >= source_.size()) {
            return -1;
        }
        const auto byte = static_cast<unsigned char>(source_[at]);
        if (byte != '\\' || !SplicesEnabled()) {
            return byte == '\r' ? '\n' : byte;
        }
    }

    const bool splice = SplicesEnabled();
    for (;;) {
        /**
         * @brief Walk only original pairs: a newly adjacent backslash/newline is never rescanned.
         */
        while (splice && at < source_.size() && source_[at] == '\\') {
            const auto width = NewlineWidth(at + 1);
            if (!width) {
                break;
            }
            at += width + 1;
        }

        if (at >= source_.size()) {
            return -1;
        }

        const auto newline = NewlineWidth(at);
        if (!ahead) {
            return newline ? '\n' : static_cast<unsigned char>(source_[at]);
        }
        --ahead;
        at += newline ? newline : 1;
    }
}

/**
 * @brief Deletes original continuation pairs while retaining physical line numbering.
 */
void Lexer::SkipSplices() noexcept {
    if (!SplicesEnabled()) {
        return;
    }
    while (offset_ < source_.size() && source_[offset_] == '\\') {
        const auto width = NewlineWidth(offset_ + 1);
        if (!width) {
            break;
        }
        offset_ += width + 1;
        ++line_;
        line_offset_ = 0;

        /**
         * @brief A removed newline does not make an ineligible # become a directive prefix.
         */
    }
}

/**
 * @brief Consumes a logical character, updating its original byte position and physical line.
 */
void Lexer::Advance() noexcept {
    if (offset_ >= source_.size()) {
        return;
    }

    auto ch = source_[offset_];
    if (ch == '\\') {
        SkipSplices();
        if (offset_ >= source_.size()) {
            return;
        }
        ch = source_[offset_];
    }

    if (ch == '\r' || ch == '\n') {
        offset_ += NewlineWidth(offset_);
        ++line_;
        line_offset_      = 0;
        directive_prefix_ = true;
    } else {
        ++offset_;
        ++line_offset_;
        if (ch != ' ' && ch != '\t') {
            directive_prefix_ = false;
        }
    }
}

/**
 * @brief Captures a token's physical starting coordinates before any further logical lookahead.
 * @param kind Initial concrete kind.
 * @return Zero-length token at the current raw byte offset.
 */
LexToken Lexer::Start(LexTokenKind kind) const noexcept {
    return {offset_, 0, line_, line_offset_, kind};
}

/**
 * @brief Completes one raw span and counts invalid or forbidden reserved-word tokens.
 * @param token Captured start and final kind.
 * @return Token with its original byte span length.
 */
LexToken Lexer::Finish(LexToken token) noexcept {
    token.length_ = offset_ - token.offset_;
    if (LexIsError(token.kind_)) {
        ++error_count_;
    }

    return token;
}

/**
 * @brief Recognizes an identifier while advancing the immutable keyword DFA for each ASCII byte.
 * @return Version-selected keyword, reserved word, identifier or ESSL length-limit error.
 */
LexToken Lexer::ScanIdentifier() noexcept {
    auto          token          = Start(LexTokenKind::IDENTIFIER);
    std::uint16_t keyword_state  = 0;
    std::uint32_t logical_length = 0;
    const auto*   end            = source_.data() + source_.size();
    for (;;) {
        const auto* begin  = source_.data() + offset_;
        const auto* cursor = begin;
        while (cursor != end) {
            const auto byte = static_cast<unsigned char>(*cursor);
            if (!IsIdentifierStart(byte) && !IsDigit(byte)) {
                break;
            }
            if (keyword_state != UINT16_MAX) {
                keyword_state = LexKeywordTransition(keyword_state, byte);
            }
            ++cursor;
        }
        const auto length = static_cast<std::uint32_t>(cursor - begin);
        offset_ += length;
        line_offset_ += length;
        logical_length += length;

        // Preserve a standalone continuation when the following byte ends the identifier.
        if (cursor == end || *cursor != '\\') {
            break;
        }
        const int next = Peek();
        if (!IsIdentifierStart(next) && !IsDigit(next)) {
            break;
        }
        SkipSplices();
    }
    directive_prefix_ = false;
    token.kind_ = (options_.profile_ == LexProfile::ESSL || options_.glslang_compatible_) &&
                          logical_length > 1024
                      ? LexTokenKind::ERROR_IDENTIFIER_TOO_LONG
                      : LexKeywordKind(keyword_state, options_, version_mask_);
    return Finish(token);
}

/**
 * @brief Runs numeric state transitions without decimal conversion, temporary strings or regex.
 * @return Accepted core literal type, malformed spelling or a version-gated suffix error.
 */
LexToken Lexer::ScanNumber() noexcept {
    auto          token          = Start(LexTokenKind::ERROR_INVALID_NUMBER);
    auto          state          = LexNumberState::START;
    std::uint64_t value          = 0;
    unsigned      radix          = 10;
    bool          overflow       = false;
    std::uint32_t logical_length = 0;
    while (offset_ < source_.size()) {
        const auto byte      = static_cast<unsigned char>(source_[offset_]);
        const int  character = byte == '\\' ? Peek() : byte;
        auto       next      = LexNumberTransition(state, character);
        if (options_.glslang_compatible_) {
            if ((state == LexNumberState::DOUBLE_LOWER || state == LexNumberState::DOUBLE_UPPER) &&
                (character == 'f' || character == 'F')) {
                next = LexNumberState::DOUBLE_SUFFIX;
            }

            if (next == LexNumberState::DOUBLE_LOWER || next == LexNumberState::DOUBLE_UPPER ||
                next == LexNumberState::HALF_PREFIX) {
                const auto suffix = Peek(1);
                if (suffix != 'f' && suffix != 'F') {
                    break;
                }
            }
        } else if (next >= LexNumberState::HALF_PREFIX && next != LexNumberState::STOP) {
            break;
        }

        if (next == LexNumberState::STOP) {
            break;
        }

        if (next == LexNumberState::ZERO) {
            radix = 8;
        } else if (next == LexNumberState::HEX_PREFIX) {
            radix = 16;
        }

        if (next == LexNumberState::ZERO || next == LexNumberState::DECIMAL ||
            next == LexNumberState::OCTAL || next == LexNumberState::HEXADECIMAL) {
            const unsigned digit = IsDigit(character)
                                       ? static_cast<unsigned>(character - '0')
                                       : static_cast<unsigned>((character | 32) - 'a' + 10);
            if (!overflow) {
                // All radices and digits are at most 16 and 15. Only a full-width
                // prefix needs the radix-specific overflow check before multiplication.
                if (value > UINT64_MAX / 16 && value > (UINT64_MAX - digit) / radix) {
                    overflow = true;
                } else {
                    value = value * radix + digit;
                }
            }
        }
        state = next;
        // Leave a trailing continuation for the dispatcher if it does not join this literal.
        if (byte == '\\') {
            SkipSplices();
        }
        ++offset_;
        ++line_offset_;
        ++logical_length;
    }
    directive_prefix_      = false;
    token.kind_            = LexNumberKind(state);
    const auto  minimum    = options_.profile_ == LexProfile::ESSL ? 300 : 130;
    const auto& extensions = options_.extensions_;
    const bool  es         = options_.profile_ == LexProfile::ESSL;
    const bool  int16      = token.kind_ == LexTokenKind::INTEGER_16_LITERAL ||
                       token.kind_ == LexTokenKind::UNSIGNED_INTEGER_16_LITERAL;
    const bool int64 = token.kind_ == LexTokenKind::INTEGER_64_LITERAL ||
                       token.kind_ == LexTokenKind::UNSIGNED_INTEGER_64_LITERAL;
    const bool explicit_types =
        extensions.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES);
    if ((!options_.glslang_compatible_ && token.kind_ == LexTokenKind::UNSIGNED_INTEGER_LITERAL &&
         options_.version_ < minimum) ||
        (state == LexNumberState::FLOAT_SUFFIX &&
         options_.version_ < (options_.profile_ == LexProfile::ESSL ? 300 : 120)) ||
        (token.kind_ == LexTokenKind::DOUBLE_LITERAL &&
         (options_.glslang_compatible_
              ? (!es && options_.version_ >= 150 && options_.version_ < 400 &&
                 !extensions.Has(LexExtension::GL_ARB_GPU_SHADER_FP64) &&
                 !(options_.vertex_stage_ &&
                   extensions.Has(LexExtension::GL_ARB_VERTEX_ATTRIB_64BIT)))
              : (es || options_.version_ < 400))) ||
        (token.kind_ == LexTokenKind::FLOAT_16_LITERAL && !explicit_types &&
         !extensions.Has(LexExtension::GL_AMD_GPU_SHADER_HALF_FLOAT) &&
         !extensions.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_FLOAT16)) ||
        (int16 &&
         (es || (!explicit_types && !extensions.Has(LexExtension::GL_AMD_GPU_SHADER_INT16) &&
                 !extensions.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_INT16)))) ||
        (int64 &&
         (es || (!explicit_types && !extensions.Has(LexExtension::GL_ARB_GPU_SHADER_INT64) &&
                 !extensions.Has(LexExtension::GL_NV_GPU_SHADER5) &&
                 !extensions.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_INT64))))) {
        token.kind_ = LexTokenKind::ERROR_UNSUPPORTED_LITERAL;
    }

    if (LexCategory(token.kind_) == LexTokenCategory::INTEGER_LITERAL) {
        const std::uint64_t maximum = int64 || (int16 && radix == 16) ? UINT64_MAX
                                      : int16 && radix == 10          ? UINT16_MAX
                                                                      : UINT32_MAX;
        if (overflow || value > maximum) {
            token.kind_ = LexTokenKind::ERROR_INVALID_NUMBER;
        }
    }

    if (options_.glslang_compatible_ && logical_length > 1024) {
        token.kind_ = LexTokenKind::ERROR_INVALID_NUMBER;
    }

    return Finish(token);
}

/**
 * @brief Recognizes line/block comments using finite delimiter states and original source spans.
 * @return Comment trivia or an invalid/unterminated comment; arbitrary nonzero bytes are allowed.
 */
LexToken Lexer::ScanComment() noexcept {
    const bool block      = Peek(1) == '*';
    const bool old_prefix = directive_prefix_;
    auto       token      = Start(block ? LexTokenKind::BLOCK_COMMENT : LexTokenKind::LINE_COMMENT);
    Advance();
    Advance();
    bool star    = false;
    bool newline = false;
    bool nul     = false;
    bool closed  = !block;
    for (;;) {
        const int ch = Peek();
        if (ch < 0 || (!block && ch == '\n')) {
            break;
        }
        nul     = nul || ch == 0;
        newline = newline || ch == '\n';
        if (block && star && ch == '/') {
            Advance();
            closed = true;
            break;
        }
        star = ch == '*';
        Advance();
    }

    /**
     * @brief Comments replace whitespace; their contents do not invalidate an otherwise legal #
     * prefix.
     */
    directive_prefix_ = newline || old_prefix;
    if (!closed) {
        token.kind_ = LexTokenKind::ERROR_UNTERMINATED_COMMENT;
    } else if (nul) {
        token.kind_ = LexTokenKind::ERROR_INVALID_COMMENT;
    }

    return Finish(token);
}

/**
 * @brief Groups a directive's bytes with a finite quote/comment state, without evaluating it.
 * @return Opaque directive or a quote/comment/NUL/configuration error covering that construct.
 */
LexToken Lexer::ScanDirective() noexcept {
    auto token = Start(
        options_.allow_directives_ ? LexTokenKind::PREPROCESSOR_DIRECTIVE
                                   : LexTokenKind::ERROR_PREPROCESSOR_DIRECTIVE);
    char quote        = 0;
    bool escaped      = false;
    bool block        = false;
    bool star         = false;
    bool line_comment = false;
    bool nul          = false;
    while (Peek() >= 0) {
        const int ch = Peek();
        if (ch == '\n' && !block) {
            break;
        }
        nul = nul || ch == 0;
        if (block) {
            if (star && ch == '/') {
                block = false;
                star  = false;
            } else {
                star = ch == '*';
            }
        } else if (quote) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == quote) {
                quote = 0;
            }
        } else if (!line_comment) {
            if (ch == '/' && Peek(1) == '*') {
                Advance();
                block = true;
                star  = false;
            } else if (ch == '/' && Peek(1) == '/') {
                line_comment = true;
            } else if (ch == '"' || ch == '\'') {
                quote = static_cast<char>(ch);
            }
        }
        Advance();
    }

    if (block) {
        token.kind_ = LexTokenKind::ERROR_UNTERMINATED_COMMENT;
    } else if (quote) {
        token.kind_ = LexTokenKind::ERROR_UNTERMINATED_STRING;
    } else if (nul) {
        token.kind_ = LexTokenKind::ERROR_NUL_CHARACTER;
    }
    token = Finish(token);
    if (token.kind_ == LexTokenKind::PREPROCESSOR_DIRECTIVE) {
        ApplyDirective(token);
    }

    return token;
}

/**
 * @brief Updates compact metadata state in source order, including extension disables and aliases.
 * @param token Completed retained directive span; preprocessing validates its grammar separately.
 */
void Lexer::ApplyDirective(const LexToken& token) noexcept {
    const auto  text   = GetText(token);
    std::size_t offset = 1;
    char        word[128];
    const bool  splice    = SplicesEnabled();
    const auto  directive = DirectiveWord(text, offset, splice, word, sizeof(word));
    const bool  extension = directive == "extension";
    const bool  version   = directive == "version";
    if (!extension && !version) {
        return;
    }

    const auto name = DirectiveWord(text, offset, splice, word, sizeof(word));
    if (extension) {
        const bool all     = name == "all";
        const auto feature = LexFindExtension(name);
        DirectiveTrivia(text, offset, splice);
        if (DirectivePeek(text, offset, splice) != ':') {
            return;
        }
        ++offset;
        const auto behavior = DirectiveWord(text, offset, splice, word, sizeof(word));
        if (behavior != "enable" && behavior != "require" && behavior != "warn" &&
            behavior != "disable") {
            return;
        }

        const bool enabled = behavior != "disable";
        if (all) {
            options_.extensions_.SetAll(enabled);
        } else {
            options_.extensions_.Set(feature, enabled);
        }
    } else {
        unsigned number = 0;
        for (const char ch : name) {
            if (!IsDigit(ch) || number > 6553) {
                return;
            }
            number = number * 10 + static_cast<unsigned>(ch - '0');
        }

        const auto profile_word = DirectiveWord(text, offset, splice, word, sizeof(word));
        const auto profile =
            profile_word == "es" || number == 100 ? LexProfile::ESSL : LexProfile::GLSL;
        const auto mask = VersionMask(profile, static_cast<std::uint16_t>(number));
        if (mask) {
            options_.profile_ = profile;
            options_.version_ = static_cast<std::uint16_t>(number);
            version_mask_     = mask;
        }
    }
}

/**
 * @brief Consumes an invalid core string/character spelling without leaking its bytes as tokens.
 * @return Unsupported quoted literal, or an unterminated-quote error before a logical newline.
 */
LexToken Lexer::ScanQuote() noexcept {
    auto      token = Start(LexTokenKind::ERROR_UNTERMINATED_STRING);
    const int quote = Peek();
    Advance();
    bool        invalid_escape = false;
    std::size_t decoded_length = 0;
    const bool  allowed =
        quote == '"' && (options_.extensions_.Has(LexExtension::GL_EXT_DEBUG_PRINTF) ||
                         options_.extensions_.Has(LexExtension::GL_EXT_SPIRV_INTRINSICS));
    while (Peek() >= 0 && Peek() != '\n') {
        const int ch = Peek();
        Advance();
        if (ch == quote) {
            token.kind_ = !allowed ? LexTokenKind::ERROR_STRING_LITERAL
                          : invalid_escape || decoded_length > 1024
                              ? LexTokenKind::ERROR_INVALID_STRING
                              : LexTokenKind::STRING_LITERAL;
            break;
        }

        if (ch == '\\') {
            const int escaped = Peek();
            if (escaped < 0 || escaped == '\n') {
                break;
            }
            Advance();
            if (escaped == 'x') {
                std::size_t digits = 0;
                for (;;) {
                    const int digit = Peek();
                    if (!IsDigit(digit) && !(digit >= 'a' && digit <= 'f') &&
                        !(digit >= 'A' && digit <= 'F')) {
                        break;
                    }
                    Advance();
                    ++digits;
                }
                invalid_escape = invalid_escape || digits == 0;
            } else if (escaped >= '0' && escaped <= '7') {
                for (int i = 0; i < 2 && Peek() >= '0' && Peek() <= '7'; ++i) {
                    Advance();
                }
            } else if (
                escaped != '\'' && escaped != '"' && escaped != '?' && escaped != '\\' &&
                escaped != 'a' && escaped != 'b' && escaped != 'f' && escaped != 'n' &&
                escaped != 'r' && escaped != 't' && escaped != 'v') {
                invalid_escape = true;
            }
        }
        ++decoded_length;
    }

    return Finish(token);
}

/**
 * @brief Uses the sparse operator DFA to recognize the longest valid core punctuation spelling.
 * @param ch Already classified leading logical byte at the current cursor.
 * @return Concrete token, a version-reserved integer operator, or a one-byte invalid character.
 */
LexToken Lexer::ScanOperator(int ch) noexcept {
    auto token = Start(ch == 0 ? LexTokenKind::ERROR_NUL_CHARACTER
                               : LexTokenKind::ERROR_INVALID_CHARACTER);
    std::uint16_t state = 0;
    while (ch >= 0) {
        const auto next = LexOperatorTransition(state, static_cast<unsigned char>(ch));
        if (next == UINT16_MAX) {
            break;
        }
        state = next;
        Advance();
        ch = Peek();
    }

    if (offset_ == token.offset_) {
        Advance();
    } else {
        token.kind_ = LexOperatorKind(state);
    }

    if (!options_.glslang_compatible_ && IsIntegerOperator(token.kind_) &&
        options_.version_ < (options_.profile_ == LexProfile::ESSL ? 300 : 130)) {
        token.kind_ = LexTokenKind::ERROR_UNSUPPORTED_OPERATOR;
    }

    return Finish(token);
}

/**
 * @brief Dispatches by the leading character class and returns one bounded-memory token.
 * @return Next token or stable EOF; every nonempty invalid construct still advances the cursor.
 */
LexToken Lexer::Next() noexcept {
    if (pending_error_ != LexTokenKind::END_OF_INPUT) {
        auto token     = Start(pending_error_);
        pending_error_ = LexTokenKind::END_OF_INPUT;
        finished_      = true;
        return Finish(token);
    }

    if (finished_) {
        return Start(LexTokenKind::END_OF_INPUT);
    }
    for (;;) {
        if (offset_ < source_.size() && source_[offset_] == '\\' && SplicesEnabled() &&
            NewlineWidth(offset_ + 1)) {
            auto token = Start(LexTokenKind::LINE_CONTINUATION);
            SkipSplices();
            if (options_.emit_trivia_) {
                return Finish(token);
            }
        }

        const int ch = Peek();
        if (ch < 0) {
            finished_ = true;
            return Start(LexTokenKind::END_OF_INPUT);
        }

        if (IsWhitespace(ch)) {
            auto token = Start(LexTokenKind::WHITESPACE);
            do {
                Advance();
            } while (IsWhitespace(Peek()));
            if (options_.emit_trivia_) {
                return Finish(token);
            }
            continue;
        }

        if (ch == '/' && (Peek(1) == '/' || Peek(1) == '*')) {
            auto token = ScanComment();
            if (options_.emit_trivia_ || LexIsError(token.kind_)) {
                return token;
            }
            continue;
        }

        if (IsIdentifierStart(ch)) {
            return ScanIdentifier();
        }

        if (IsDigit(ch) || (ch == '.' && IsDigit(Peek(1)))) {
            return ScanNumber();
        }

        if (ch == '#' && directive_prefix_) {
            return ScanDirective();
        }

        if (ch == '"' || ch == '\'') {
            return ScanQuote();
        }

        return ScanOperator(ch);
    }
}

/**
 * @brief Fills caller-provided records without retaining the destination or allocating a vector.
 * @param tokens Writable output array, or null for a no-op.
 * @param capacity Number of writable records.
 * @return Written count, stopping after the first EOF record.
 */
std::size_t Lexer::Read(LexToken* tokens, std::size_t capacity) noexcept {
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
 * @brief Exposes original source bytes after overflow-safe span validation.
 * @param token Record relative to the current source.
 * @return Borrowed raw span; empty for EOF or invalid bounds.
 */
std::string_view Lexer::GetText(const LexToken& token) const noexcept {
    if (!token.length_ || token.offset_ > source_.size() ||
        token.length_ > source_.size() - token.offset_) {
        return {};
    }

    return {source_.data() + token.offset_, token.length_};
}

/**
 * @brief Copies a spelling without a temporary allocation or recursive continuation deletion.
 * @param token Source record whose physical span is validated before reading.
 * @param destination Caller buffer, or null for a size-only query.
 * @param capacity Writable bytes; the result has no implicit NUL terminator.
 * @return Full required logical length, including bytes that did not fit in the buffer.
 */
std::size_t Lexer::CopySpelling(const LexToken& token, char* destination, std::size_t capacity)
    const noexcept {
    const auto  text   = GetText(token);
    std::size_t length = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (SplicesEnabled() && text[i] == '\\' && i + 1 < text.size() &&
            (text[i + 1] == '\r' || text[i + 1] == '\n')) {
            ++i;
            if (i + 1 < text.size() && (text[i + 1] == '\r' || text[i + 1] == '\n') &&
                text[i + 1] != text[i]) {
                ++i;
            }
            continue;
        }

        if (destination && length < capacity) {
            destination[length] = text[i];
        }
        ++length;
    }

    return length;
}

/**
 * @brief Returns the number of reported malformed, unsupported or reserved tokens.
 * @return Error count since Reset; repeated EOF calls do not change it.
 */
std::uint32_t Lexer::GetErrorCount() const noexcept {
    return error_count_;
}

/**
 * @brief Returns the effective version and options without exposing implementation state.
 * @return Resolved configuration, copied by value without allocation.
 */
LexOptions Lexer::GetOptions() const noexcept {
    return options_;
}

}
