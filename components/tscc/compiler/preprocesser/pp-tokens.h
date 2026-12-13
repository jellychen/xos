/**
 * @file pp-tokens.h
 * @brief Preprocessing token atom identifiers and fixed directive spellings.
 */

#ifndef TSCC_PP_TOKENS_H
#define TSCC_PP_TOKENS_H

namespace XOS::TSCC::PP {

/**
 * @brief Stable atoms above the ASCII punctuation range, including literals and directives.
 */
enum EFixedAtoms {
    /**
     * @brief Highest token code reserved for single-byte ASCII punctuation.
     */
    PP_ATOM_MAX_SINGLE = 127,

    /**
     * @brief Invalid or unrecognized token spelling.
     */
    PP_ATOM_BAD_TOKEN,

    /**
     * @brief Operator token for +=.
     */
    PP_ATOM_ADD_ASSIGN,

    /**
     * @brief Operator token for -=.
     */
    PP_ATOM_SUB_ASSIGN,

    /**
     * @brief Operator token for *=.
     */
    PP_ATOM_MUL_ASSIGN,

    /**
     * @brief Operator token for /=.
     */
    PP_ATOM_DIV_ASSIGN,

    /**
     * @brief Operator token for %=.
     */
    PP_ATOM_MOD_ASSIGN,

    /**
     * @brief Operator token for >>.
     */
    PP_ATOM_RIGHT,

    /**
     * @brief Operator token for <<.
     */
    PP_ATOM_LEFT,

    /**
     * @brief Operator token for >>=.
     */
    PP_ATOM_RIGHT_ASSIGN,

    /**
     * @brief Operator token for <<=.
     */
    PP_ATOM_LEFT_ASSIGN,

    /**
     * @brief Operator token for &=.
     */
    PP_ATOM_AND_ASSIGN,

    /**
     * @brief Operator token for |=.
     */
    PP_ATOM_OR_ASSIGN,

    /**
     * @brief Operator token for ^=.
     */
    PP_ATOM_XOR_ASSIGN,

    /**
     * @brief Operator token for &&.
     */
    PP_ATOM_AND,

    /**
     * @brief Operator token for ||.
     */
    PP_ATOM_OR,

    /**
     * @brief Operator token for ^^.
     */
    PP_ATOM_XOR,

    /**
     * @brief Operator token for ==.
     */
    PP_ATOM_EQ,

    /**
     * @brief Operator token for !=.
     */
    PP_ATOM_NE,

    /**
     * @brief Operator token for >=.
     */
    PP_ATOM_GE,

    /**
     * @brief Operator token for <=.
     */
    PP_ATOM_LE,

    /**
     * @brief Operator token for --.
     */
    PP_ATOM_DECREMENT,

    /**
     * @brief Operator token for ++.
     */
    PP_ATOM_INCREMENT,

    /**
     * @brief Operator token for ::.
     */
    PP_ATOM_COLON_COLON,

    /**
     * @brief Operator token for ##.
     */
    PP_ATOM_PASTE,

    /**
     * @brief Signed integer literal token.
     */
    PP_ATOM_CONST_INT,

    /**
     * @brief Unsigned integer literal token.
     */
    PP_ATOM_CONST_UINT,

    /**
     * @brief Signed 64-bit integer literal token.
     */
    PP_ATOM_CONST_INT64,

    /**
     * @brief Unsigned 64-bit integer literal token.
     */
    PP_ATOM_CONST_UINT64,

    /**
     * @brief Signed 16-bit integer literal token.
     */
    PP_ATOM_CONST_INT16,

    /**
     * @brief Unsigned 16-bit integer literal token.
     */
    PP_ATOM_CONST_UINT16,

    /**
     * @brief Single-precision floating-point literal token.
     */
    PP_ATOM_CONST_FLOAT,

    /**
     * @brief Double-precision floating-point literal token.
     */
    PP_ATOM_CONST_DOUBLE,

    /**
     * @brief Half-precision floating-point literal token.
     */
    PP_ATOM_CONST_FLOAT16,

    /**
     * @brief Quoted string literal token.
     */
    PP_ATOM_CONST_STRING,

    /**
     * @brief User identifier spelling, interned separately when needed.
     */
    PP_ATOM_IDENTIFIER,

    /**
     * @brief Fixed atom for the define keyword or directive.
     */
    PP_ATOM_DEFINE,

    /**
     * @brief Fixed atom for the undef keyword or directive.
     */
    PP_ATOM_UNDEF,

    /**
     * @brief Fixed atom for the if keyword or directive.
     */
    PP_ATOM_IF,

    /**
     * @brief Fixed atom for the ifdef keyword or directive.
     */
    PP_ATOM_IFDEF,

    /**
     * @brief Fixed atom for the ifndef keyword or directive.
     */
    PP_ATOM_IFNDEF,

    /**
     * @brief Fixed atom for the else keyword or directive.
     */
    PP_ATOM_ELSE,

    /**
     * @brief Fixed atom for the elif keyword or directive.
     */
    PP_ATOM_ELIF,

    /**
     * @brief Fixed atom for the endif keyword or directive.
     */
    PP_ATOM_ENDIF,

    /**
     * @brief Fixed atom for the line keyword or directive.
     */
    PP_ATOM_LINE,

    /**
     * @brief Fixed atom for the pragma keyword or directive.
     */
    PP_ATOM_PRAGMA,

    /**
     * @brief Fixed atom for the error keyword or directive.
     */
    PP_ATOM_ERROR,

    /**
     * @brief Fixed atom for the version keyword or directive.
     */
    PP_ATOM_VERSION,

    /**
     * @brief Fixed atom for the core keyword or directive.
     */
    PP_ATOM_CORE,

    /**
     * @brief Fixed atom for the compatibility keyword or directive.
     */
    PP_ATOM_COMPATIBILITY,

    /**
     * @brief Fixed atom for the es keyword or directive.
     */
    PP_ATOM_ES,

    /**
     * @brief Fixed atom for the extension keyword or directive.
     */
    PP_ATOM_EXTENSION,

    /**
     * @brief Built-in __LINE__ macro.
     */
    PP_ATOM_LINE_MACRO,

    /**
     * @brief Built-in __FILE__ macro.
     */
    PP_ATOM_FILE_MACRO,

    /**
     * @brief Built-in __VERSION__ macro.
     */
    PP_ATOM_VERSION_MACRO,

    /**
     * @brief Fixed atom for the include keyword or directive.
     */
    PP_ATOM_INCLUDE,

    /**
     * @brief Empty macro argument used as the identity element during token pasting.
     */
    PP_ATOM_PLACEMARKER,

    /**
     * @brief Preprocessing-number spelling retained for a downstream language lexer.
     */
    PP_ATOM_PP_NUMBER,

    /**
     * @brief First atom available after all fixed identifiers.
     */
    PP_ATOM_LAST,
};

}  // namespace XOS::TSCC::PP

#endif
