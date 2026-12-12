/**
 * @file sp-postfix-expression.cc
 * @brief Recognizes left-recursive calls, indexing, field selection and postfix operators.
 */

#include "sp-state.h"
#include "sp-expression-precision.h"

namespace GLSL {

/**
 * @brief Attaches each suffix to the complete expression to its left.
 * @param type_prefix Previously parsed type for a constructor in statement position, if any.
 * @return Complete postfix chain.
 */
IrTyped* ParserState::ParsePostfix(IrTyped* type_prefix) {
    using K                         = LexTokenKind;
    using O                         = IrOperatorKind;
    const bool           nonuniform = Kind() == K::KW_NONUNIFORM_EXT;
    const ParserBinding* binding    = nullptr;
    const bool           constructor =
        type_prefix != nullptr || (!nonuniform && NamesType(current_, &binding));
    IrTyped* expression = type_prefix;
    if (expression == nullptr) {
        if (nonuniform) {
            const auto depth = Enter();
            const auto token = Take();
            Require(K::LEFT_PAREN);
            auto* operand = ParseAssignment();
            Require(K::RIGHT_PAREN);
            auto* copy                          = Unary(token, O::EOpCopyObject, *operand, true);
            copy->type_                         = operand->type_;
            const auto precision                = copy->type_.qualifier_.precision_;
            copy->type_.qualifier_              = {};
            copy->type_.qualifier_.precision_   = precision;
            copy->type_.qualifier_.non_uniform_ = true;
            expression                          = copy;
        } else {
            expression = constructor ? ParseTypeSpecifier(false) : ParsePrimary(binding);
        }
    }

    const auto start = expression->span_.offset_;
    if (constructor && Kind() != K::LEFT_PAREN) {
        Fail("A type used in an expression requires constructor arguments", K::LEFT_PAREN);
    }

    for (bool first_suffix = true;; first_suffix = false) {
        switch (Kind()) {
        case K::LEFT_PAREN: {
            const auto open       = Take();
            const bool constructs = constructor && first_suffix;
            if (!constructs && expression->As<IrSymbol>() == nullptr &&
                expression->As<IrMethod>() == nullptr) {
                Fail("Expected a function or method name before arguments");
            }

            auto* call = Aggregate(
                open,
                constructs ? IrSyntaxKind::CONSTRUCTOR : IrSyntaxKind::CALL,
                O::EOpFunctionCall);
            call->span_.offset_ = start;
            if (constructs) {
                if (expression->type_.array_sizes_ && language_version_ < (essl_ ? 300 : 120)) {
                    Fail("Array constructors require GLSL 120 or ESSL 300");
                }
                call->type_ = expression->type_;
                // A constructor's precision comes from its value operands and use context.
                call->type_.qualifier_.precision_ = IrPrecisionQualifier::EpqNone;
            } else if (const auto* symbol = expression->As<IrSymbol>(); symbol != nullptr) {
                call->name_ = symbol->name_;
            }

            Attach(*call, expression);
            if (!Match(K::RIGHT_PAREN)) {
                if (Kind() == K::KW_VOID && NextKind() == K::RIGHT_PAREN) {
                    Take();
                } else {
                    std::size_t slot = 0;
                    do {
                        auto* argument = ParseAssignment();
                        if (constructs) {
                            argument = ConvertConstructorArgument(
                                *argument,
                                call->type_,
                                slot == 0 && Kind() == K::RIGHT_PAREN,
                                slot,
                                open.extensions_);
                            ++slot;
                        }
                        Attach(*call, argument);
                    } while (Match(K::COMMA));
                }

                Require(K::RIGHT_PAREN);
            }

            Finish(*call);
            if (constructs) {
                ResolveConstructor(*call, open.extensions_);
                expression = FoldConstructor(*call, open.extensions_);
                if (expression == call && (essl_ || target_ >= GLSL_TARGET_VULKAN_1_0)) {
                    SpResolveConstructorPrecision(*call);
                }
            } else {
                expression = ResolveCall(*call, open.extensions_);
            }
            break;
        }
        case K::LEFT_BRACKET: {
            const auto open  = Take();
            auto*      index = ParseExpression();
            Require(K::RIGHT_BRACKET);
            if (expression->type_.basic_type_ == IrBasicType::EbtReference &&
                expression->type_.array_sizes_ == nullptr) {
                if (auto* address = LowerBufferReferenceMath(open, O::EOpAdd, *expression, *index);
                    address != nullptr) {
                    expression = address;
                    break;
                }
            }
            if (auto* value = FoldSubscript(open, *expression, *index); value != nullptr) {
                expression = value;
                break;
            }

            const auto operation =
                index->As<IrConstantUnion>() != nullptr ? O::EOpIndexDirect : O::EOpIndexIndirect;
            auto* indexed = Binary(open, operation, *expression, *index);
            ResolveSubscript(*indexed, expression->type_);
            expression = indexed;
            break;
        }
        case K::DOT: {
            const auto dot   = Take();
            const auto field = Require(K::IDENTIFIER);
            expression       = ResolveMember(dot, field, *expression);
            break;
        }
        case K::INCREMENT:
        case K::DECREMENT: {
            const auto token = Take();
            const auto operation =
                token.Kind() == K::INCREMENT ? O::EOpPostIncrement : O::EOpPostDecrement;
            auto* unary  = Unary(token, operation, *expression, false);
            unary->type_ = expression->type_;
            expression   = unary;
            break;
        }
        default: return expression;
        }
    }
}

}
