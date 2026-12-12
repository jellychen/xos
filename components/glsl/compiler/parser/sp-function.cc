/**
 * @file sp-function.cc
 * @brief Parses function prototypes and definitions after the common type and name.
 */

#include "sp-state.h"
#include "sp-value-type.h"

namespace GLSL {

/**
 * @brief Preserves the first declaration's return precision without replacing the AST definition.
 * @param function Function whose overload identity is already known.
 * @param earlier Earlier bindings in its name's bucket.
 * @param scope The overload's lexical scope.
 * @return Return type used by executable calls and statements.
 */
const IrType& ParserState::DeclaredReturnType(
    const IrAggregate&   function,
    const ParserBinding* earlier,
    unsigned             scope) noexcept {
    const auto first_param = [](const IrAggregate& declaration) {
        const auto* node = declaration.GetChild()->GetSibling()->GetChild();
        if (node != nullptr &&
            node->As<IrAggregate>()->type_.basic_type_ == IrBasicType::EbtVoid) {
            return static_cast<const IrNode*>(nullptr);
        }
        return node;
    };
    const auto* result = &function.type_;
    for (auto* entry = earlier; entry != nullptr && entry->scope_level_ >= scope;
         entry       = entry->bucket_previous_) {
        if (entry->scope_level_ != scope || entry->name_ != function.name_) {
            continue;
        }
        const auto* declaration = entry->declaration_->As<IrAggregate>();
        if (declaration == nullptr || declaration->op_ != IrOperatorKind::EOpFunction ||
            declaration->type_.qualifier_.precision_ == result->qualifier_.precision_) {
            continue;
        }

        auto* a = first_param(function);
        auto* b = first_param(*declaration);
        while (a != nullptr && b != nullptr &&
               SpSameValueType(a->As<IrAggregate>()->type_, b->As<IrAggregate>()->type_)) {
            a = a->GetSibling();
            b = b->GetSibling();
        }
        if (a == nullptr && b == nullptr) {
            result = &declaration->type_;
        }
    }
    return *result;
}

/**
 * @brief Preserves a prototype even when there is no executable body to lower.
 * @param declaration Destination aggregate for the function.
 * @param type Return type syntax, already attached to the declaration.
 * @param name Function identifier.
 * @param allow_definition Whether this scope admits a function definition.
 * @return Function aggregate containing its return type, parameters and optional body.
 */
IrAggregate* ParserState::ParseFunction(
    IrAggregate&       declaration,
    IrAggregate&       type,
    const ParserToken& name,
    bool               allow_definition) {
    using K                   = LexTokenKind;
    declaration.op_           = IrOperatorKind::EOpFunction;
    declaration.name_         = Text(name);
    declaration.type_         = type.type_;
    declaration.spirv_inst_   = type.spirv_inst_;
    declaration.user_defined_ = true;
    Bind(Text(name), declaration, false);
    const auto* earlier = binding_top_->bucket_previous_;
    auto*      scope              = PushScope();
    const bool enclosing_function = function_scope_;
    function_scope_               = true;

    const auto open  = Require(K::LEFT_PAREN);
    auto* parameters = Aggregate(open, IrSyntaxKind::PARAMETER_LIST, IrOperatorKind::EOpParameters);
    if (Kind() == K::KW_VOID && NextKind() == K::RIGHT_PAREN) {
        Attach(*parameters, ParseParameter());
    } else if (Kind() != K::RIGHT_PAREN) {
        do {
            if (Kind() == K::KW_VOID) {
                Fail("void must be the only parameter");
            }

            Attach(*parameters, ParseParameter());
        } while (Match(K::COMMA));
    }

    Require(K::RIGHT_PAREN);
    Finish(*parameters);
    Attach(declaration, parameters);

    if (Kind() == K::LEFT_BRACKET && NextKind() == K::LEFT_BRACKET) {
        Attach(declaration, ParseAttributeList());
    }

    if (Match(K::SEMICOLON)) {
        declaration.syntax_ = IrSyntaxKind::FUNCTION_DECLARATION;
    } else {
        if (!allow_definition) {
            Fail("Function definitions are only permitted at global scope", K::SEMICOLON);
        }

        declaration.syntax_              = IrSyntaxKind::FUNCTION_DEFINITION;
        const auto* previous_return_type = return_type_;
        return_type_ = earlier == nullptr
                           ? &declaration.type_
                           : &DeclaredReturnType(declaration, earlier, scope_level_ - 1);
        auto* body                       = ParseCompoundStatement(false);
        return_type_                     = previous_return_type;
        Attach(declaration, body);
        declaration.end_location_ = previous_.Location();
    }

    RestoreScope(scope);
    function_scope_ = enclosing_function;
    Finish(declaration);
    return &declaration;
}

}
