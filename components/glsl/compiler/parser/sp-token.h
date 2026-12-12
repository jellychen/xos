/**
 * @file sp-token.h
 * @brief Pairs lexical coordinates with logical #line source information.
 */

#ifndef GLSL_SP_TOKEN_H
#define GLSL_SP_TOKEN_H

#include "../ast/ir-source-location.h"
#include "../lexical/lex-token.h"
#include <cstdint>

namespace GLSL {

/**
 * @brief Extension activation snapshot carried by each parser lookahead token.
 */
using ParserExtensions = std::uint64_t;

/**
 * @brief Grammar rules, value-type rules and built-ins enabled by extension directives.
 */
enum ParserExtension : ParserExtensions {
    ESSL_IMPLICIT_CONVERSIONS          = 1u << 0,
    ARB_GPU_SHADER5                    = 1u << 1,
    ARB_GPU_SHADER_FP64                = 1u << 2,
    NV_GPU_SHADER5                     = 1u << 3,
    AMD_GPU_SHADER_HALF_FLOAT          = 1u << 4,
    AMD_GPU_SHADER_INT16               = 1u << 5,
    EXPLICIT_TYPE_FIRST                = 1u << 6,
    EXPLICIT_INT8                      = EXPLICIT_TYPE_FIRST << 1,
    EXPLICIT_INT16                     = EXPLICIT_TYPE_FIRST << 2,
    EXPLICIT_FLOAT16                   = EXPLICIT_TYPE_FIRST << 5,
    EXPLICIT_TYPES                     = 0xffu * EXPLICIT_TYPE_FIRST,
    EXT_SPEC_CONSTANT_COMPOSITES       = 1u << 14,
    EXT_INTEGER_DOT_PRODUCT            = 1u << 15,
    EXT_EXPECT_ASSUME                  = 1u << 16,
    ARB_FRAGMENT_SHADER_INTERLOCK      = 1u << 17,
    ARB_SHADER_GROUP_VOTE              = 1u << 18,
    ARB_SPARSE_TEXTURE2                = 1u << 19,
    ARB_SPARSE_TEXTURE_CLAMP           = 1u << 20,
    AMD_TEXTURE_GATHER_BIAS_LOD        = 1u << 21,
    AMD_GPU_SHADER_HALF_FLOAT_FETCH    = 1u << 22,
    AMD_SHADER_IMAGE_LOAD_STORE_LOD    = 1u << 23,
    NV_SHADER_ATOMIC_FP16_VECTOR       = 1u << 24,
    QCOM_IMAGE_PROCESSING              = 1u << 25,
    QCOM_IMAGE_PROCESSING2             = 1u << 26,
    ARM_TENSORS                        = 1u << 27,
    EXT_BUFFER_REFERENCE2              = 1u << 28,
    EXT_BUFFER_REFERENCE_UVEC2         = 1u << 29,
    EXT_DEMOTE_TO_HELPER_INVOCATION    = 1u << 30,
    EXT_DEBUG_PRINTF                   = 1u << 31,
    ARB_SHADING_LANGUAGE_420PACK       = ParserExtensions{1} << 32,
    EXT_NULL_INITIALIZER               = ParserExtensions{1} << 33,
    EXT_SHADER_TILE_IMAGE              = ParserExtensions{1} << 34,
    EXT_TEXTURE_ARRAY                  = ParserExtensions{1} << 35,
    NV_DISPLACEMENT_MICROMAP           = ParserExtensions{1} << 36,
    NV_LINEAR_SWEPT_SPHERES            = ParserExtensions{1} << 37,
    NV_CLUSTER_ACCELERATION_STRUCTURE  = ParserExtensions{1} << 38,
    NV_SHADER_INVOCATION_REORDER       = ParserExtensions{1} << 39,
    ARB_SHADER_BALLOT                  = ParserExtensions{1} << 40,
    AMD_SHADER_BALLOT                  = ParserExtensions{1} << 41,
    QCOM_COOPERATIVE_MATRIX_CONVERSION = ParserExtensions{1} << 42,
    NV_SHADER_TEXTURE_FOOTPRINT        = ParserExtensions{1} << 43,
    AMD_SHADER_FRAGMENT_MASK           = ParserExtensions{1} << 44,
    EXT_MESH_SHADER                    = ParserExtensions{1} << 45,
    ARB_BINDLESS_TEXTURE               = ParserExtensions{1} << 46,
    ARB_SEPARATE_SHADER_OBJECTS        = ParserExtensions{1} << 47,
    ARB_ENHANCED_LAYOUTS               = ParserExtensions{1} << 48,
    EXT_NON_CONSTANT_INITIALIZERS      = ParserExtensions{1} << 49,
    EXT_IO_BLOCKS                      = ParserExtensions{1} << 50,
    ARB_DERIVATIVE_CONTROL             = ParserExtensions{1} << 51,
    COMPUTE_DERIVATIVES                = ParserExtensions{1} << 52,
};

/**
 * @brief One fixed-size parser lookahead record, never retained per source token.
 */
struct ParserToken {
    /**
     * @brief Extension rules in effect at this token's position.
     */
    ParserExtensions extensions_ = 0;

    /**
     * @brief Borrowed logical filename provided by the current source mapping.
     */
    std::string* source_name_ = nullptr;

    /**
     * @brief Token span in the preprocessed byte stream.
     */
    LexToken lex_;

    /**
     * @brief Logical source-string number when the token was read.
     */
    int source_index_ = 0;

    /**
     * @brief Logical line after applying source mappings.
     */
    int line_ = 0;

    /**
     * @brief One-based logical byte column.
     */
    int column_ = 0;

    /**
     * @brief Returns the lexical kind without touching the source.
     */
    LexTokenKind Kind() const noexcept {
        return lex_.kind_;
    }

    /**
     * @brief Forms the source location used by an AST node.
     * @return The name, string index, line and column from this lookahead snapshot.
     */
    IrSourceLocation Location() const noexcept {
        return {source_name_, source_index_, line_, column_};
    }
};

static_assert(sizeof(ParserToken) <= 48, "Parser lookahead fields fit within 48 bytes");

}

#endif
