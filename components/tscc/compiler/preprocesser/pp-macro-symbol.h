/**
 * @file pp-macro-symbol.h
 * @brief Stores one macro parameter list, replacement stream and expansion flags.
 */

#ifndef TSCC_PP_MACRO_SYMBOL_H
#define TSCC_PP_MACRO_SYMBOL_H

#include "pp-stream-token.h"
#include "pp-token-stream.h"

namespace XOS::TSCC::PP {

/**
 * @brief Stores one macro parameter list, replacement stream and expansion flags.
 */
struct TPPContext::MacroSymbol {
    /**
     * @brief Creates an object-like macro with no parameters or replacement tokens.
     */
    MacroSymbol() : function_like_(0), busy_(0), undef_(0) {
    }

    /**
     * @brief Interned formal parameter-name atoms, in declaration order.
     */
    TVector<int> args_;

    /**
     * @brief Recorded replacement-list tokens for this macro definition.
     */
    TokenStream body_;

    /**
     * @brief Whether invocation requires a parenthesized argument list. Stored as a one-bit flag.
     */
    unsigned function_like_ : 1;

    /**
     * @brief Whether the macro is being expanded and must be protected from recursive expansion.
     */
    unsigned busy_ : 1;

    /**
     * @brief Whether the stored macro definition has been explicitly undefined.
     */
    unsigned undef_ : 1;

    /**
     * @brief Whether this is the initial host definition, replaceable without GLSL redefinition
     * diagnostics when its override policy permits it. Source replacement clears this flag.
     */
    bool external_ = false;
};

}  // namespace XOS::TSCC::PP

#endif
