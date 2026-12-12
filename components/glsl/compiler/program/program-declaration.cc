/**
 * @file program-declaration.cc
 * @brief Reads declaration properties directly from typed AST nodes.
 */

#include "program-declaration.h"
#include "../ast/ir-aggregate.h"
#include "../ast/ir-symbol.h"

namespace GLSL {

namespace {

/**
 * @brief Finds one immediate syntax production without walking nested declarations.
 * @param node Declaration whose children are searched.
 * @param syntax Requested aggregate production.
 * @return Matching aggregate or null.
 */
const IrAggregate* FindChild(const IrAggregate& node, IrSyntaxKind syntax) noexcept {
    for (auto* entry = node.GetChild(); entry != nullptr; entry = entry->GetSibling()) {
        const auto* target = entry->GetTarget();
        const auto* child  = target == nullptr ? nullptr : target->As<IrAggregate>();
        if (child != nullptr && child->syntax_ == syntax) {
            return child;
        }
    }

    return nullptr;
}

}

/**
 * @brief Retrieves a name from the declared symbol or syntax node.
 * @return Borrowed source spelling.
 */
std::string_view Declaration::GetName() const noexcept {
    if (kind_ == Kind::VARIABLE && symbol_ != nullptr) {
        return symbol_->name_;
    }
    return node_ == nullptr ? std::string_view{} : std::string_view(node_->name_);
}

/**
 * @brief Preserves final declarator dimensions and qualifiers through the symbol.
 * @return Borrowed declared type or null for an empty view.
 */
const IrType* Declaration::GetType() const noexcept {
    if (kind_ == Kind::VARIABLE && symbol_ != nullptr) {
        return &symbol_->type_;
    }
    return node_ == nullptr ? nullptr : &node_->type_;
}

/**
 * @brief Reads the syntax list with named and unnamed parameters in source order.
 * @return Parameter list or null for a nonfunction declaration.
 */
const IrAggregate* Declaration::GetParameters() const noexcept {
    if (kind_ != Kind::FUNCTION && kind_ != Kind::PROTOTYPE) {
        return nullptr;
    }
    return FindChild(*node_, IrSyntaxKind::PARAMETER_LIST);
}

/**
 * @brief Reads the direct compound statement of a function definition.
 * @return Body node or null for other declarations.
 */
const IrAggregate* Declaration::GetBody() const noexcept {
    return kind_ == Kind::FUNCTION ? FindChild(*node_, IrSyntaxKind::COMPOUND_STATEMENT) : nullptr;
}

}
