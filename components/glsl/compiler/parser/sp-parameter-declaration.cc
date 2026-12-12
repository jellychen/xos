/**
 * @file sp-parameter-declaration.cc
 * @brief Recognizes qualified, named and unnamed function parameters.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Creates a typed parameter, registering a source binding only when it has a name.
 * @return Parameter aggregate in the function's source-ordered parameter list.
 */
IrAggregate* ParserState::ParseParameter() {
    using K          = LexTokenKind;
    const auto first = current_;
    auto*      type  = ParseTypeSpecifier();
    if (type->syntax_ != IrSyntaxKind::TYPE_SPECIFIER) {
        Fail("Expected parameter type");
    }

    auto* argument  = Aggregate(first, IrSyntaxKind::PARAMETER);
    auto& qualifier = type->type_.qualifier_;
    if (qualifier.storage_ == IrStorageQualifier::EvqTemporary) {
        qualifier.storage_ = IrStorageQualifier::EvqIn;
    } else if (qualifier.storage_ == IrStorageQualifier::EvqConst) {
        qualifier.storage_ = IrStorageQualifier::EvqConstReadOnly;
    }

    argument->type_ = type->type_;
    Attach(*argument, type);
    if (Kind() == K::IDENTIFIER) {
        auto* declarator = ParseDeclarator(Take(), type->type_, false);
        argument->type_  = declarator->type_;
        Attach(*argument, declarator);
    } else if (argument->type_.basic_type_ != IrBasicType::EbtVoid) {
        auto* symbol   = arena_.Make<IrSymbol>();
        symbol->id_    = next_symbol_++;
        symbol->stage_ = stage_;
        symbol->type_  = argument->type_;
        Locate(*symbol, first);
        Attach(*argument, symbol);
    }

    Finish(*argument);
    return argument;
}

}
