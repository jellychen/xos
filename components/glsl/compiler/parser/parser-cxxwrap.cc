/**
 * @file parser-cxxwrap.cc
 * @brief Implements the public reusable parser without exposing its grammar state.
 */

#include "parser-cxxwrap.h"
#include "sp-state.h"

namespace GLSL {

/**
 * @brief Creates the private parser state and defers AST page allocation to the first parse.
 */
Parser::Parser() : state_(std::make_unique<ParserState>()) {
}

/**
 * @brief Releases the implementation and its retained AST pages.
 */
Parser::~Parser() = default;

/**
 * @brief Stores an implementation-dependent limit in the reusable parser state.
 * @param name Exact GLSL spelling.
 * @param value Replacement value for later parses.
 * @return Whether the resource and value are supported.
 */
bool Parser::SetResourceLimit(std::string_view name, int value) noexcept {
    return state_->SetResourceLimit(name, value);
}

/**
 * @brief Stores the target environment used by subsequent parse requests.
 * @param target Client environment that produced the preprocessed source.
 */
void Parser::SetTarget(GLSLTarget target) noexcept {
    state_->target_ = target;
}

/**
 * @brief Stores the loop scope policy independently of the current tree.
 * @param enabled Whether a do-while condition excludes the body scope.
 */
void Parser::SetStandardDoWhileScope(bool enabled) noexcept {
    state_->standard_do_while_scope_ = enabled;
}

/**
 * @brief Streams preprocessed tokens into the arena-backed parser.
 * @param source Borrowed preprocessed bytes.
 * @param lexer Reader configured for this shader.
 * @param stage Shader stage.
 * @return Completed translation unit on success.
 */
const IrAggregate*
Parser::Parse(std::string_view source, LexicalAnalyzer& lexer, IrShaderStage stage) {
    return ParseMutable(source, lexer, stage);
}

/**
 * @brief Accepts a previously materialized token stream without copying it.
 * @param source Bytes referenced by the token array.
 * @param tokens Starts of the caller-owned records.
 * @param count Extent of the array including EOF.
 * @param stage Shader stage.
 * @return Completed translation unit on success.
 */
const IrAggregate* Parser::Parse(
    std::string_view source,
    const LexToken*  tokens,
    std::size_t      count,
    IrShaderStage    stage) {
    return ParseMutable(source, tokens, count, stage);
}

/**
 * @brief Rewinds the pooled AST and streams tokens into the new mutable tree.
 * @param source Borrowed preprocessed bytes.
 * @param lexer Configured token stream.
 * @param stage Shader stage.
 * @return Mutable translation unit or null on failure.
 */
IrAggregate*
Parser::ParseMutable(std::string_view source, LexicalAnalyzer& lexer, IrShaderStage stage) {
    return state_->Run(&lexer, source, nullptr, 0, stage);
}

/**
 * @brief Rewinds the pooled AST and uses an existing token buffer.
 * @param source Borrowed bytes referenced by tokens.
 * @param tokens First token, or null for invalid input.
 * @param count Number of tokens including the end token.
 * @param stage Shader stage.
 * @return Mutable translation unit or null on failure.
 */
IrAggregate* Parser::ParseMutable(
    std::string_view source,
    const LexToken*  tokens,
    std::size_t      count,
    IrShaderStage    stage) {
    return state_->Run(nullptr, source, tokens, count, stage);
}

/**
 * @brief Exposes the current object's pool without exposing parser internals.
 * @return Borrowed arena that also owns the mutable translation unit.
 */
IrArena& Parser::GetArena() noexcept {
    return state_->arena_;
}

/**
 * @brief Discards current output after a request that failed before parsing.
 */
void Parser::Clear() noexcept {
    state_->arena_.Reset();
    state_->directives_                = nullptr;
    state_->source_                    = {};
    state_->error_                     = {};
    state_->used_angle_shift_fallback_ = false;
    state_->used_negative_float_to_unsigned_fallback_ = false;
    state_->language_version_          = 0;
    state_->essl_                      = false;
}

/**
 * @brief Exposes the first error.
 * @return Borrowed request diagnostic.
 */
const ParserError& Parser::GetError() const noexcept {
    return state_->error_;
}

/**
 * @brief Reads the version selected by the parser's fallback or version directive.
 * @return Effective version, or zero when there is no successful parse result.
 */
int Parser::GetVersion() const noexcept {
    return state_->language_version_;
}

/**
 * @brief Reads the profile used for version-specific syntax and built-ins.
 * @return True for a successful GLSL ES parse.
 */
bool Parser::IsEssl() const noexcept {
    return state_->essl_;
}

/**
 * @brief Reports a compatibility fold independently of parse errors.
 * @return Whether an out-of-range constant ESSL shift was replaced with zero.
 */
bool Parser::UsedAngleShiftFallback() const noexcept {
    return state_->used_angle_shift_fallback_;
}

/**
 * @brief Exposes the reference-compatible fold for an undefined source conversion.
 * @return Whether a negative finite floating-point constant became unsigned zero.
 */
bool Parser::UsedNegativeFloatToUnsignedFallback() const noexcept {
    return state_->used_negative_float_to_unsigned_fallback_;
}

/**
 * @brief Exposes retained preprocessor metadata.
 * @return Borrowed directive aggregate.
 */
const IrAggregate* Parser::GetDirectives() const noexcept {
    return state_->directives_;
}

/**
 * @brief Reads an AST node's range.
 * @param node Node in the current parse.
 * @return Raw bytes.
 */
std::string_view Parser::GetText(const IrNode& node) const noexcept {
    const auto offset = node.span_.offset_;
    const auto length = node.span_.length_;
    const auto source = state_->source_;
    if (offset > source.size() || length > source.size() - offset) {
        return {};
    }

    return source.substr(offset, length);
}

/**
 * @brief Counts retained reusable pages.
 * @return Arena page count.
 */
std::size_t Parser::GetArenaPageCount() const noexcept {
    return state_->arena_.PageCount();
}

}
