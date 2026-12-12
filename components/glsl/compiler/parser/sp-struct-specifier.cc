/**
 * @file sp-struct-specifier.cc
 * @brief Recognizes named and anonymous structure type definitions.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Registers the name only after the member list, matching source visibility rules.
 * @param type Destination type node with already parsed qualifiers.
 */
void ParserState::ParseStruct(IrAggregate& type) {
    using K = LexTokenKind;
    Require(K::KW_STRUCT);
    const bool named = Kind() == K::IDENTIFIER;
    const auto name  = named ? Take() : current_;
    if (named) {
        type.name_            = Text(name);
        type.type_.type_name_ = &type.name_;
    }

    type.type_.basic_type_ = IrBasicType::EbtStruct;
    ParseStructMembers(type);
    if (named) {
        if (Kind() == K::LEFT_BRACKET && NextKind() != K::LEFT_BRACKET) {
            // A trailing array qualifies this use of the type. Constructors and later
            // declarations still need the original, unqualified structure shape.
            auto* definition  = Aggregate(name, IrSyntaxKind::TYPE_SPECIFIER);
            definition->type_ = type.type_;
            Bind(Text(name), *definition, true);
        } else {
            Bind(Text(name), type, true);
        }
    }
}

}
