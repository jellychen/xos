/**
 * @file sp-primary.cc
 * @brief Primary recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Primary production.
 * @code
 * <Primary> ::= <Identifier>
 *     | <Literal>
 *     | <ArrayLiteralExpression>
 *     | <ObjectLiteralExpression>
 *     | <NewExpression>
 *     | <TypeAssertionExpression>
 *     | <ParenthesizedExpression>
 *     | <FunctionExpression>
 *     | <ClassExpression>
 *     | <DeleteExpression>
 *     | <TypeOfExpression>
 *     | <VoidExpression>
 *     | <AwaitExpression>
 *     | <PrefixUnaryExpression>
 *     | <TemplateExpression>
 *     | <MetaProperty>
 *     | <Jsx>
 *     | "this"
 *     | "super"
 *     | <ArrowFunction>
 *     | <YieldExpression>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Primary() {
    const auto kind = Peek().kind_;
    if (kind == K::TEMPLATE_HEAD) {
        return TemplateExpression();
    }
    if ((kind >= K::NUMERIC_LITERAL && kind <= K::NO_SUBSTITUTION_TEMPLATE_LITERAL) ||
        At(K::TRUE_KEYWORD) || At(K::FALSE_KEYWORD) || At(K::NULL_KEYWORD)) {
        return Literal();
    }
    if (At(K::ASYNC_KEYWORD) && !Peek(1).newline_) {
        if (Peek(1).kind_ == K::FUNCTION_KEYWORD) {
            return FunctionExpression();
        }
        if ((Peek(1).kind_ >= K::IDENTIFIER && Peek(2).kind_ == K::EQUALS_GREATER_THAN_TOKEN) ||
            ArrowStart(1)) {
            return ArrowFunction();
        }
    }

    if (ArrowStart(0) || ((kind == K::IDENTIFIER || kind >= K::IMPLEMENTS_KEYWORD) &&
                          !(At(K::AWAIT_KEYWORD) && (flags_ & Flags::kAwaitContext)) &&
                          !(At(K::YIELD_KEYWORD) && (flags_ & Flags::kYieldContext)) &&
                          Peek(1).kind_ == K::EQUALS_GREATER_THAN_TOKEN)) {
        return ArrowFunction();
    }

    switch (kind) {
    case K::SLASH_TOKEN:
        if (Peek(1).kind_ == K::END_OF_FILE || (jsx_ && Peek(1).kind_ == K::GREATER_THAN_TOKEN)) {
            auto* literal = Begin(K::REGULAR_EXPRESSION_LITERAL);
            ++index_;
            if (jsx_ && At(K::GREATER_THAN_TOKEN)) {
                ++index_;
            }
            const auto& last = tokens_[index_ - 1];
            if (errors_.empty() || errors_.back().start_ != literal->start_) {
                errors_.push_back({1161, literal->start_, last.end_, literal->first_});
            }
            pending_error_ = true;
            if (!source_.empty()) {
                literal->text_ = source_.substr(
                    literal->first_, last.byte_ + last.text_.size() - literal->first_);
            }
            return Finish(literal);
        }
        break;
    case K::THIS_KEYWORD:  return Leaf();
    case K::SUPER_KEYWORD: {
        auto* receiver = Leaf();
        if (At(K::LESS_THAN_TOKEN)) {
            const auto next = InstantiationStart();
            if (next == K::TEMPLATE_HEAD || next == K::NO_SUBSTITUTION_TEMPLATE_LITERAL) {
                const auto& token     = Peek();
                auto*       access    = Wrap(K::PROPERTY_ACCESS_EXPRESSION, receiver);
                auto*       arguments = Begin(K::EXPRESSION_WITH_TYPE_ARGUMENTS);
                TypeArguments(arguments);
                errors_.push_back({2754, token.start_, Peek().pos_, token.byte_});
                Add(access, Missing(1034));
                return Finish(access);
            }
        }
        if (At(K::DOT_TOKEN) || At(K::OPEN_BRACKET_TOKEN) || At(K::OPEN_PAREN_TOKEN) ||
            At(K::LESS_THAN_TOKEN) || At(K::QUESTION_DOT_TOKEN)) {
            return receiver;
        }
        auto* access = Wrap(K::PROPERTY_ACCESS_EXPRESSION, receiver);
        Add(access, Missing(1034));
        return Finish(access);
    }
    case K::LESS_THAN_TOKEN:
        if (!jsx_) {
            return TypeAssertionExpression();
        }
        if (Peek(1).kind_ < K::IDENTIFIER && Peek(1).kind_ != K::GREATER_THAN_TOKEN) {
            return Missing(1109);
        }
        return JsxRoots(Peek());
    case K::OPEN_PAREN_TOKEN:   return ParenthesizedExpression();
    case K::OPEN_BRACKET_TOKEN: return ArrayLiteralExpression();
    case K::OPEN_BRACE_TOKEN:   return ObjectLiteralExpression();
    case K::NEW_KEYWORD: return Peek(1).kind_ == K::DOT_TOKEN ? MetaProperty() : NewExpression();
    case K::IMPORT_KEYWORD:
        if (Peek(1).kind_ == K::DOT_TOKEN) {
            return MetaProperty();
        }
        if (Peek(1).kind_ != K::OPEN_PAREN_TOKEN && Peek(1).kind_ != K::LESS_THAN_TOKEN) {
            return Missing(1109);
        }
        source_flags_ |= Flags::kPossiblyContainsDynamicImport;
        return Leaf();
    case K::FUNCTION_KEYWORD: return FunctionExpression();
    case K::AT_TOKEN:
    case K::CLASS_KEYWORD:    return ClassExpression();
    case K::TYPE_OF_KEYWORD:  return TypeOfExpression();
    case K::VOID_KEYWORD:     return VoidExpression();
    case K::DELETE_KEYWORD:   return DeleteExpression();
    case K::AWAIT_KEYWORD:
        if (flags_ & Flags::kDecoratorContext || Peek(1).kind_ == K::CLOSE_PAREN_TOKEN) {
            possible_await_ = true;
        }
        if (!(flags_ & Flags::kAwaitContext) &&
            (Peek(1).newline_ || Peek(1).kind_ == K::OPEN_BRACE_TOKEN ||
             Peek(1).kind_ == K::OPEN_PAREN_TOKEN || Peek(1).kind_ == K::LESS_THAN_TOKEN ||
             Peek(1).kind_ == K::OPEN_BRACKET_TOKEN ||
             Peek(1).kind_ == K::NO_SUBSTITUTION_TEMPLATE_LITERAL)) {
            possible_await_ = true;
        }
        if (!(flags_ & Flags::kAwaitContext) &&
            (Peek(1).kind_ != K::OPEN_BRACE_TOKEN || (flags_ & Flags::kAmbient)) &&
            (Peek(1).newline_ ||
             (Peek(1).kind_ < K::IDENTIFIER && Peek(1).kind_ != K::NUMERIC_LITERAL &&
              Peek(1).kind_ != K::STRING_LITERAL))) {
            return Name();
        }
        return AwaitExpression();
    case K::YIELD_KEYWORD:
        if (!(flags_ & Flags::kYieldContext) &&
            (Peek(1).newline_ ||
             (Peek(1).kind_ < K::IDENTIFIER && Peek(1).kind_ != K::NUMERIC_LITERAL &&
              Peek(1).kind_ != K::STRING_LITERAL))) {
            return Name();
        }
        return YieldExpression();
    default: break;
    }
    if (UnaryOperator()) {
        return PrefixUnaryExpression();
    }
    if (kind == K::IDENTIFIER || kind == K::PRIVATE_IDENTIFIER || kind >= K::IMPLEMENTS_KEYWORD) {
        return Name();
    }
    return Missing(1109);
}

}
