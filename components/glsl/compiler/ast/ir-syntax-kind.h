/**
 * @file ir-syntax-kind.h
 * @brief Distinguishes syntax aggregates before semantic lowering.
 */

#ifndef GLSL_IR_SYNTAX_KIND_H
#define GLSL_IR_SYNTAX_KIND_H

namespace GLSL {

/**
 * @brief Grammar roles that share the existing aggregate node representation.
 */
enum class IrSyntaxKind {
    /**
     * @brief Semantic aggregate without a source production.
     */
    NONE,

    /**
     * @brief Ordered list of top-level source declarations.
     */
    TRANSLATION_UNIT,

    /**
     * @brief Explicit brace-delimited statement scope.
     */
    COMPOUND_STATEMENT,

    /**
     * @brief Explicit semicolon without an expression.
     */
    EMPTY_STATEMENT,

    /**
     * @brief One expression followed by a semicolon.
     */
    EXPRESSION_STATEMENT,

    /**
     * @brief Common type and an ordered declarator list.
     */
    VARIABLE_DECLARATION,

    /**
     * @brief Declared symbol and optional initializer.
     */
    DECLARATOR,

    /**
     * @brief Named or built-in type, qualifiers and optional fields.
     */
    TYPE_SPECIFIER,

    /**
     * @brief One array rank and its optional size expression.
     */
    ARRAY_DIMENSION,

    /**
     * @brief Ordered generic type and constant parameters.
     */
    TYPE_PARAMETERS,

    /**
     * @brief Brace-delimited list, including nested initializers.
     */
    INITIALIZER_LIST,

    /**
     * @brief Return type and parameter list, with no body.
     */
    FUNCTION_DECLARATION,

    /**
     * @brief Return type, parameter list and body.
     */
    FUNCTION_DEFINITION,

    /**
     * @brief Declared or unnamed parameters in order.
     */
    PARAMETER_LIST,

    /**
     * @brief One qualified parameter declaration.
     */
    PARAMETER,

    /**
     * @brief Callee followed by argument expressions.
     */
    CALL,

    /**
     * @brief Type specifier followed by argument expressions.
     */
    CONSTRUCTOR,

    /**
     * @brief For initializer followed by its loop node.
     */
    FOR_STATEMENT,

    /**
     * @brief Default precision for a type.
     */
    PRECISION_DECLARATION,

    /**
     * @brief Standalone layout or qualifier declaration.
     */
    QUALIFIER_DECLARATION,

    /**
     * @brief Preserved qualifier and optional argument list.
     */
    QUALIFIER,

    /**
     * @brief Block type with ordered fields and optional instance.
     */
    INTERFACE_BLOCK,

    /**
     * @brief Attributes followed by their controlled statement.
     */
    ATTRIBUTE_LIST,

    /**
     * @brief Source attribute and its argument list.
     */
    ATTRIBUTE,

    /**
     * @brief Retained preprocessor metadata.
     */
    DIRECTIVE,

    /**
     * @brief Constructor inserted by semantic analysis with only value children.
     */
    IMPLICIT_CONSTRUCTOR,
};

}

#endif
