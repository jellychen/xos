/**
 * @file sp-interface-block.cc
 * @brief Binds interface instances and lowers directly visible fields to typed block accesses.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Shares an interface block's storage and memory qualifiers with its fields.
 * @param declaration External declaration containing the block type.
 * @param type Parsed block with field declarations in source order.
 */
void ParserState::ParseInterfaceBlock(IrAggregate& declaration, IrAggregate& type) {
    declaration.syntax_ = IrSyntaxKind::INTERFACE_BLOCK;
    if (type.type_.basic_type_ == IrBasicType::EbtReference) {
        // An explicit forward declaration only establishes the type binding.
        return;
    }

    NormalizeBlockLayout(type.type_);
    declaration.type_            = type.type_;
    const auto& qualifier        = type.type_.qualifier_;
    const bool  named            = Kind() == LexTokenKind::IDENTIFIER;
    const bool  unnamed_instance = !named && !qualifier.layout_buffer_reference_;
    for (auto* entry = type.GetChild(); entry != nullptr; entry = entry->GetSibling()) {
        const auto* fields = entry->As<IrAggregate>();
        if (fields == nullptr || fields->syntax_ != IrSyntaxKind::VARIABLE_DECLARATION) {
            continue;
        }

        for (auto* field = entry->GetChild()->GetSibling(); field != nullptr;
             field       = field->GetSibling()) {
            auto* symbol    = field->GetChild()->As<IrSymbol>();
            auto& member    = symbol->type_.qualifier_;
            member.storage_ = qualifier.storage_;
            member.coherent_ |= qualifier.coherent_;
            member.volatil_ |= qualifier.volatil_;
            member.nontemporal_ |= qualifier.nontemporal_;
            member.restrict_ |= qualifier.restrict_;
            member.readonly_ |= qualifier.readonly_;
            member.writeonly_ |= qualifier.writeonly_;
            member.per_primitive_nv_ |= qualifier.per_primitive_nv_;
            member.per_view_nv_ |= qualifier.per_view_nv_;
            member.per_task_nv_ |= qualifier.per_task_nv_;
            if (member.per_view_nv_) {
                ResolveMeshViewArray(symbol->type_, true);
            }
            field->As<IrAggregate>()->type_ = symbol->type_;
            if (unnamed_instance) {
                Bind(symbol->name_, *symbol, false);
            }
        }
    }

    if (type.name_.compare(0, 3, "gl_") == 0) {
        ResolveBuiltinBlockRedeclaration(type, named);
    }

    if (qualifier.layout_buffer_reference_) {
        const auto* prior = Find(type.name_);
        if (prior != nullptr && prior->type_name_ &&
            prior->declaration_->type_.basic_type_ == IrBasicType::EbtReference) {
            // Existing field types already point to the original forward declaration's referent.
            *prior->declaration_->type_.referent_type_ = type.type_;
        } else {
            auto* reference                 = Aggregate(previous_, IrSyntaxKind::TYPE_SPECIFIER);
            reference->type_.basic_type_    = IrBasicType::EbtReference;
            reference->type_.type_name_     = &type.name_;
            reference->type_.referent_type_ = &type.type_;
            Bind(type.name_, *reference, true);
        }
    }

    if (named) {
        Attach(declaration, ParseDeclarator(Take(), type.type_, false));
    } else if (unnamed_instance) {
        // An unnamed instance has one identity shared by all of its visible members.
        auto* instance      = arena_.Make<IrSymbol>();
        instance->id_       = next_symbol_++;
        instance->stage_    = stage_;
        instance->type_     = type.type_;
        instance->location_ = type.location_;
        instance->span_     = type.span_;
        Attach(declaration, instance);
    }
}

/**
 * @brief Reconstructs the owning interface instance from the retained field declaration.
 * @param name Source token naming the member.
 * @param member Visible binding carrying the field's source declaration.
 * @return Typed member access, or null for fields of another kind of type.
 */
IrTyped* ParserState::ResolveInterfaceMember(const ParserToken& name, const IrSymbol& member) {
    const auto* field = member.GetParent();
    const auto* list  = field == nullptr ? nullptr : field->GetParent();
    const auto* type  = list == nullptr || list->GetParent() == nullptr
                            ? nullptr
                            : list->GetParent()->As<IrAggregate>();
    if (type == nullptr || type->syntax_ != IrSyntaxKind::INTERFACE_BLOCK ||
        type->GetSibling() == nullptr) {
        return nullptr;
    }

    const auto* instance = type->GetSibling()->As<IrSymbol>();
    if (instance == nullptr || !instance->name_.empty()) {
        return nullptr;
    }

    auto* receiver   = arena_.Make<IrSymbol>();
    receiver->id_    = instance->id_;
    receiver->stage_ = instance->stage_;
    receiver->type_  = instance->type_;
    Locate(*receiver, name);
    return ResolveMember(name, name, *receiver, true);
}

}
