/**
 * @file ir-symbol.h
 * @brief Symbol reference; constant-subtree metadata is a graph edge rather than a syntax child.
 */

#ifndef GLSL_IR_SYMBOL_H
#define GLSL_IR_SYMBOL_H

#include <string>
#include "ir-constant.h"
#include "ir-shader-stage.h"
#include "ir-typed.h"

namespace GLSL {

/**
 * @brief Symbol reference; constant-subtree metadata is a graph edge rather than a syntax child.
 *
 * @par GLSL example
 * @code{.glsl}
 * uniform float gain;
 * color = inputColor * gain;
 * @endcode
 * The declared gain and its later occurrence carry the same resolved id_ and type_. The
 * surrounding declaration and arithmetic expression are represented by their own nodes. A symbol
 * occurrence is a leaf, even when it carries a constant value or a specialization subtree.
 */
class IrSymbol final : public IrTyped {
public:

    /**
     * @brief Concrete family tag used by IrNode::As.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::SYMBOL;

    /**
     * @brief Initializes a detached node with deterministic semantic defaults.
     */
    IrSymbol() noexcept : IrTyped(KIND) {
    }

    /**
     * @brief Internal mangling tag for parser-generated copy-out temporaries.
     * The marker cannot be spelled by a source identifier and survives AST serialization.
     */
    static constexpr auto kCopyTemporary = "@copy";

    /**
     * @brief Initializes a resolved symbol and copies the type while preserving shared type links.
     * @param id Unique symbol identity.
     * @param name Source spelling.
     * @param stage Stage that owns the symbol.
     * @param type Complete semantic type.
     * @param mangled_name Resolved name, or null to use the source spelling.
     */
    IrSymbol(
        long long          id,
        const std::string& name,
        IrShaderStage      stage,
        const IrType&      type,
        const std::string* mangled_name = nullptr)
        : IrTyped(KIND, type),
          id_(id),
          name_(name),
          stage_(stage),
          mangled_name_(mangled_name == nullptr ? name : *mangled_name) {
    }

    /**
     * @brief Unique symbol identity; names alone do not identify overloads or scoped symbols.
     */
    long long id_ = 0;

    /**
     * @brief Flattened dereference depth; -1 denotes the complete object.
     */
    int flatten_subset_ = -1;

    /**
     * @brief Owned source symbol name.
     */
    std::string name_ = {};

    /**
     * @brief Shader stage that owns the referenced symbol.
     */
    IrShaderStage stage_ = IrShaderStage::EShLangVertex;

    /**
     * @brief True for a syntax declaration completing an array's existing binding.
     */
    bool redeclaration_ = false;

    /**
     * @brief Owned resolved name. The symbol constructor uses name_ when a mangled name is absent.
     */
    std::string mangled_name_ = {};

    /**
     * @brief Frontend compile-time constant value, including composite components.
     */
    IrConstantArray const_array_ = {};

    /**
     * @brief Borrowed constant-expression graph, including specialization expressions.
     */
    IrTyped* const_subtree_ = nullptr;
};

}  // namespace GLSL

#endif
