/**
 * @file program-declaration.h
 * @brief Low-cost semantic view of one top-level shader declaration.
 */

#ifndef GLSL_PROGRAM_DECLARATION_H
#define GLSL_PROGRAM_DECLARATION_H

#include <string_view>

namespace GLSL {

class DeclarationIterator;
class IrAggregate;
class IrSymbol;
struct IrType;

/**
 * @brief Borrowed name, type and syntax for a global declaration.
 *
 * Views have the same lifetime as their AST. Names use source spelling and overloads
 * have separate records. A default-constructed view represents an absent declaration.
 */
class Declaration final {
public:

    /**
     * @brief Distinguishes the visible declarations represented by the program view.
     */
    enum class Kind {
        /**
         * @brief Empty or unmatched declaration.
         */
        NONE,

        /**
         * @brief Function definition with an executable body.
         */
        FUNCTION,

        /**
         * @brief Function prototype without a body.
         */
        PROTOTYPE,

        /**
         * @brief One top-level variable declarator.
         */
        VARIABLE,

        /**
         * @brief Named or anonymous structure definition.
         */
        STRUCTURE,

        /**
         * @brief Interface block type, optionally paired with an instance.
         */
        INTERFACE_BLOCK,
    };

    /**
     * @brief Constructs an absent declaration.
     */
    Declaration() noexcept = default;

    /**
     * @return True when this view describes a declaration.
     */
    explicit operator bool() const noexcept {
        return node_ != nullptr;
    }

    /**
     * @return Declaration category, or NONE for an absent record.
     */
    Kind GetKind() const noexcept {
        return kind_;
    }

    /**
     * @return Original name, or an empty view for an anonymous or absent declaration.
     */
    std::string_view GetName() const noexcept;

    /**
     * @return Final variable type, function return type, structure type or block type.
     */
    const IrType* GetType() const noexcept;

    /**
     * @return Borrowed declaration node, including source span, or null when absent.
     */
    const IrAggregate* GetNode() const noexcept {
        return node_;
    }

    /**
     * @return Declared variable or block instance symbol, if present.
     */
    const IrSymbol* GetSymbol() const noexcept {
        return symbol_;
    }

    /**
     * @return Source-ordered parameter list for a function or prototype, if present.
     */
    const IrAggregate* GetParameters() const noexcept;

    /**
     * @return Compound body of a function definition, or null when one is absent.
     */
    const IrAggregate* GetBody() const noexcept;

private:

    friend class DeclarationIterator;

    /**
     * @brief Builds a view without copying syntax or type data.
     * @param kind Record category.
     * @param node Original declaration node.
     * @param symbol Optional variable or interface instance.
     */
    Declaration(Kind kind, const IrAggregate& node, const IrSymbol* symbol = nullptr) noexcept
        : kind_(kind), node_(&node), symbol_(symbol) {
    }

    /**
     * @brief Semantic category used by the accessors.
     */
    Kind kind_ = Kind::NONE;

    /**
     * @brief Borrowed declaration syntax.
     */
    const IrAggregate* node_ = nullptr;

    /**
     * @brief Borrowed declared symbol, when applicable.
     */
    const IrSymbol* symbol_ = nullptr;
};

}

#endif
