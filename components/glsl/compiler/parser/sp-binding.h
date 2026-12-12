/**
 * @file sp-binding.h
 * @brief Keeps lexical scope bindings in the same arena as the AST.
 */

#ifndef GLSL_SP_BINDING_H
#define GLSL_SP_BINDING_H

#include <cstddef>
#include <string_view>

namespace GLSL {

class IrTyped;

/**
 * @brief A lexical binding linked into one hash bucket and the current scope stack.
 */
struct ParserBinding {
    /**
     * @brief Borrowed spelling from the parsed source.
     */
    std::string_view name_;

    /**
     * @brief Type or value declared by this binding.
     */
    IrTyped* declaration_;

    /**
     * @brief Next older binding in the same hash bucket.
     */
    ParserBinding* bucket_previous_;

    /**
     * @brief Previous binding in declaration order.
     */
    ParserBinding* scope_previous_;

    /**
     * @brief Bucket index used when unwinding a scope.
     */
    std::size_t bucket_;

    /**
     * @brief True for a user-defined type instead of an ordinary value.
     */
    bool type_name_;

    /**
     * @brief Precise qualification added after the declaration, for subsequent occurrences.
     */
    bool precise_;

    /**
     * @brief Lexical scope level at which this name was declared.
     */
    unsigned scope_level_;
};

}

#endif
