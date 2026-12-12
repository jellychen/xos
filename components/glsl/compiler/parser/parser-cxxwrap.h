/**
 * @file parser-cxxwrap.h
 * @brief Parses a preprocessed GLSL or ESSL token stream into arena-owned IR nodes.
 */

#ifndef GLSL_PARSER_CXXWRAP_H
#define GLSL_PARSER_CXXWRAP_H

#include <cstddef>
#include <memory>
#include <string_view>
#include "../ast/ir-shader-stage.h"
#include "../common/glsl-target.h"
#include "sp-error.h"

namespace GLSL {

class IrAggregate;
class IrArena;
class IrNode;
class LexicalAnalyzer;
class ParserState;

/**
 * @brief Reusable syntax parser with stable node addresses and bounded lookahead.
 *
 * Keep the preprocessed bytes alive while reading source spans. The next Parse invalidates the
 * returned tree and all its metadata. Configure the lexer for the source profile and default
 * version before invoking Parse with a streaming lexer.
 */
class Parser final {
public:

    /**
     * @brief Initializes a reusable parser with no allocated AST pages.
     */
    Parser();

    /**
     * @brief Destroys the current tree and its arena.
     */
    ~Parser();

    Parser(const Parser&)            = delete;
    Parser& operator=(const Parser&) = delete;

    /**
     * @brief Configures a GLSL resource limit for subsequent parses.
     * @param name Scalar source spelling or a compute workgroup limit suffixed by X, Y or Z.
     * @param value Device limit to use in constant expressions and built-in types.
     * @return Whether the name and value are supported.
     */
    [[nodiscard]] bool SetResourceLimit(std::string_view name, int value) noexcept;

    /**
     * @brief Selects the client environment for subsequent parses.
     * @param target Same client environment used for preprocessing and tokenization.
     */
    void SetTarget(GLSLTarget target) noexcept;

    /**
     * @brief Selects the Khronos scope rule for subsequent do-while parses.
     * @param enabled True to close the body scope before the test. False matches glslang 16.0.0.
     */
    void SetStandardDoWhileScope(bool enabled) noexcept;

    /**
     * @brief Parses with streaming lexical lookahead and no intermediate token array.
     * @param source Borrowed, already preprocessed bytes.
     * @param lexer Configured lexer. This call resets and advances it to parse the source.
     * @param stage Shader stage copied to source symbols.
     * @return Translation unit on success or null after reporting the first error.
     */
    const IrAggregate* Parse(
        std::string_view source,
        LexicalAnalyzer& lexer,
        IrShaderStage    stage = IrShaderStage::EShLangVertex);

    /**
     * @brief Parses an existing token buffer produced for the same source.
     * @param source Borrowed, already preprocessed bytes.
     * @param tokens Token array ending in one END_OF_INPUT token.
     * @param count Extent of the token array, including EOF.
     * @param stage Shader stage copied to source symbols.
     * @return Translation unit on success or null after reporting the first error.
     */
    const IrAggregate* Parse(
        std::string_view source,
        const LexToken*  tokens,
        std::size_t      count,
        IrShaderStage    stage = IrShaderStage::EShLangVertex);

    /**
     * @brief Parses into a mutable tree suitable for in-place optimizer passes.
     * @param source Borrowed preprocessed bytes.
     * @param lexer Configured streaming lexer, reset by this call.
     * @param stage Shader stage.
     * @return Mutable translation unit, or null on failure. The next parse ends its lifetime.
     */
    IrAggregate* ParseMutable(
        std::string_view source,
        LexicalAnalyzer& lexer,
        IrShaderStage    stage = IrShaderStage::EShLangVertex);

    /**
     * @brief Parses a pre-tokenized input into a mutable tree.
     * @param source Borrowed bytes referenced by the tokens.
     * @param tokens Array ending with an END_OF_INPUT token.
     * @param count Number of records including the end token.
     * @param stage Shader stage.
     * @return Mutable translation unit, or null on failure. The next parse ends its lifetime.
     */
    IrAggregate* ParseMutable(
        std::string_view source,
        const LexToken*  tokens,
        std::size_t      count,
        IrShaderStage    stage = IrShaderStage::EShLangVertex);

    /**
     * @brief Shares the current AST storage with passes that need to allocate replacement nodes.
     * @return Arena reset by the next parse and released with this parser.
     *         Do not reset or release it while using the current AST or directives.
     */
    IrArena& GetArena() noexcept;

    /**
     * @brief Ends the current tree's lifetime while retaining its pages for later parses.
     */
    void Clear() noexcept;

    /**
     * @brief Returns the first error from the last request.
     * @return Borrowed record with an empty message on success.
     */
    const ParserError& GetError() const noexcept;

    /**
     * @return Effective version of the last successful parse, or zero if unavailable.
     */
    int GetVersion() const noexcept;

    /**
     * @return True when the last successful parse used GLSL ES.
     */
    bool IsEssl() const noexcept;

    /**
     * @brief Reports whether the last parse folded an out-of-range ESSL int or uint shift to zero.
     * @return Whether the parser used ANGLE's fallback for at least one constant component.
     */
    bool UsedAngleShiftFallback() const noexcept;

    /**
     * @return Whether the last parse folded a negative finite floating-point value to unsigned
     * zero.
     */
    bool UsedNegativeFloatToUnsignedFallback() const noexcept;

    /**
     * @brief Returns retained version, extension, line and pragma syntax.
     * @return Arena-owned directive aggregate, or null when none were present.
     */
    const IrAggregate* GetDirectives() const noexcept;

    /**
     * @brief Views the preprocessed spelling covered by one node.
     * @param node Node from the current parse.
     * @return Range in the borrowed source, or empty for an invalid range.
     */
    std::string_view GetText(const IrNode& node) const noexcept;

    /**
     * @brief Counts allocated AST blocks for capacity and reuse measurements.
     * @return Number of pages retained in the arena.
     */
    std::size_t GetArenaPageCount() const noexcept;

private:

    /**
     * @brief Keeps grammar implementation and arena internals out of the public header.
     */
    std::unique_ptr<ParserState> state_;
};

}

#endif
