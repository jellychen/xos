/**
 * @file program-declaration-iterator.cc
 * @brief Enumerates overloads, structure definitions, interface blocks and globals.
 */

#include "program-declaration-iterator.h"
#include "../ast/ir-aggregate.h"
#include "../ast/ir-symbol.h"

namespace GLSL {

namespace {

using S = IrSyntaxKind;
using K = Declaration::Kind;

/**
 * @brief Resolves a child-list position before inspecting its concrete node.
 * @tparam T Concrete AST node type.
 * @param entry Borrowed child-list position or null.
 * @return Semantic target of type T, or null.
 */
template <typename T>
const T* Resolve(const IrNode* entry) noexcept {
    const auto* target = entry == nullptr ? nullptr : entry->GetTarget();
    return target == nullptr ? nullptr : target->As<T>();
}

/**
 * @brief Distinguishes an inline struct definition from a reference to a known struct.
 * @param type Syntax node for the type used by a variable declaration.
 * @return True when this node contains source-ordered member declarations.
 */
bool DefinesStruct(const IrAggregate& type) noexcept {
    if (type.syntax_ != S::TYPE_SPECIFIER || type.type_.basic_type_ != IrBasicType::EbtStruct) {
        return false;
    }
    for (auto* entry = type.GetChild(); entry != nullptr; entry = entry->GetSibling()) {
        const auto* child = Resolve<IrAggregate>(entry);
        if (child != nullptr && child->syntax_ == S::VARIABLE_DECLARATION) {
            return true;
        }
    }
    return false;
}

}

/**
 * @brief Starts enumeration at the supplied top-level position.
 * @param first First entry on the translation unit's child list.
 */
DeclarationIterator::DeclarationIterator(const IrNode* first) noexcept : next_top_(first) {
    Advance();
}

/**
 * @brief Reads the next declaration after the current position.
 * @return Advanced iterator.
 */
DeclarationIterator& DeclarationIterator::operator++() noexcept {
    Advance();
    return *this;
}

/**
 * @brief Saves the old position before advancing.
 * @return Previous position.
 */
DeclarationIterator DeclarationIterator::operator++(int) noexcept {
    const auto before = *this;
    Advance();
    return before;
}

/**
 * @brief Traverses only declaration headers, leaving function bodies and local scopes untouched.
 */
void DeclarationIterator::Advance() noexcept {
    while (next_part_ != nullptr || next_top_ != nullptr) {
        if (next_part_ != nullptr) {
            const auto* entry = next_part_;
            next_part_        = entry->GetSibling();
            const auto* part  = Resolve<IrAggregate>(entry);
            if (part == nullptr) {
                continue;
            }
            if (part->syntax_ == S::DECLARATOR) {
                if (const auto* symbol = Resolve<IrSymbol>(part->GetChild()); symbol != nullptr) {
                    current_  = Declaration(K::VARIABLE, *part, symbol);
                    position_ = entry;
                    return;
                }
            } else if (DefinesStruct(*part)) {
                current_  = Declaration(K::STRUCTURE, *part);
                position_ = entry;
                return;
            }
            continue;
        }

        const auto* entry       = next_top_;
        next_top_               = entry->GetSibling();
        const auto* declaration = Resolve<IrAggregate>(entry);
        /*
         * Leading attributes wrap a complete function. The function is the final
         * child and must retain its own identity for overload and entry lookup.
         */
        while (declaration && declaration->syntax_ == S::ATTRIBUTE_LIST) {
            declaration = Resolve<IrAggregate>(declaration->GetLastChild());
        }
        if (declaration == nullptr) {
            continue;
        }
        switch (declaration->syntax_) {
        case S::FUNCTION_DEFINITION:  current_ = Declaration(K::FUNCTION, *declaration); break;
        case S::FUNCTION_DECLARATION: current_ = Declaration(K::PROTOTYPE, *declaration); break;
        case S::INTERFACE_BLOCK:      {
            const auto* type_entry = declaration->GetChild();
            const auto* type       = Resolve<IrAggregate>(type_entry);
            if (type == nullptr) {
                continue;
            }
            const auto* instance_entry = type_entry->GetSibling();
            const auto* declarator     = Resolve<IrAggregate>(instance_entry);
            const auto* instance = declarator != nullptr ? Resolve<IrSymbol>(declarator->GetChild())
                                                         : Resolve<IrSymbol>(instance_entry);
            current_             = Declaration(K::INTERFACE_BLOCK, *type, instance);
            break;
        }
        case S::VARIABLE_DECLARATION: next_part_ = declaration->GetChild(); continue;
        default:                      continue;
        }

        position_ = entry;
        return;
    }

    current_  = {};
    position_ = nullptr;
}

}
