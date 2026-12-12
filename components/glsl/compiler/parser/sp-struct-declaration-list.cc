/**
 * @file sp-struct-declaration-list.cc
 * @brief Parses ordered member declarations and builds reusable IR field metadata.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Gives field names a nested scope and retains each original declaration.
 * @param type Structure or interface block receiving ordered fields.
 */
void ParserState::ParseStructMembers(IrAggregate& type) {
    using K     = LexTokenKind;
    auto* scope = PushScope();
    Require(K::LEFT_BRACE);
    auto* fields = arena_.Make<std::pmr::vector<IrTypeLocation>>(arena_.Resource());
    do {
        auto* declaration = ParseDeclaration(false, true);
        if (declaration->syntax_ != IrSyntaxKind::VARIABLE_DECLARATION) {
            Fail("Expected a member declaration");
        }

        auto* entry = declaration->GetChild()->GetSibling();
        if (entry == nullptr) {
            Fail("A member declaration requires at least one field name");
        }

        for (; entry != nullptr; entry = entry->GetSibling()) {
            auto*      field   = entry->GetChild()->As<IrSymbol>();
            const auto storage = field->type_.qualifier_.storage_;
            using S            = IrStorageQualifier;
            if (field->type_.qualifier_.layout_packing_ != IrLayoutPacking::ElpNone) {
                Fail("Block packing cannot be specified on a member");
            }
            if ((storage == S::EvqUniform || storage == S::EvqBuffer || storage == S::EvqIn ||
                 storage == S::EvqOut) &&
                (type.type_.basic_type_ != IrBasicType::EbtBlock ||
                 storage != type.type_.qualifier_.storage_)) {
                Fail("Member storage must match its interface block");
            }
            field->type_.field_name_ = &field->name_;
            if (!function_scope_ &&
                field->type_.qualifier_.storage_ == IrStorageQualifier::EvqTemporary) {
                field->type_.qualifier_.storage_ = IrStorageQualifier::EvqGlobal;
                entry->As<IrAggregate>()->type_  = field->type_;
            }
            fields->push_back({&field->type_, field->location_});
        }
        Attach(type, declaration);
    } while (Kind() != K::RIGHT_BRACE);

    Require(K::RIGHT_BRACE);
    type.type_.structure_ = fields;
    RestoreScope(scope);
}

}
