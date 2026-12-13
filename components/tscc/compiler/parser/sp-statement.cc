/**
 * @file sp-statement.cc
 * @brief Statement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Dispatch by leading token before resolving contextual declarations and expressions.
 * @code
 * <Statement> ::= <Block>
 *     | <VariableStatement>
 *     | <ExpressionStatement>
 *     | <IfStatement>
 *     | <WhileStatement>
 *     | <DoStatement>
 *     | <ForLoop>
 *     | <Jump>
 *     | <Declaration>
 *     | <SwitchStatement>
 *     | <TryStatement>
 *     | <WithStatement>
 *     | <LabeledStatement>
 *     | <EmptyStatement>
 *     | <DebuggerStatement>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Statement() {
    if (At(K::COLON_TOKEN) && !StatementStart()) {
        return LabeledStatement();
    }
    if (auto* statement = PredictiveStatement()) {
        return statement;
    }

    switch (Peek().kind_) {
    case K::OPEN_BRACE_TOKEN: return Block();
    case K::RETURN_KEYWORD:
    case K::CONTINUE_KEYWORD:
    case K::BREAK_KEYWORD:    return Jump();
    case K::FOR_KEYWORD:      return ForLoop();
    case K::CATCH_KEYWORD:
    case K::FINALLY_KEYWORD:
    case K::TRY_KEYWORD:      return TryStatement();
    case K::SWITCH_KEYWORD:   return SwitchStatement();
    case K::IDENTIFIER:
        if (Peek(1).kind_ == K::COLON_TOKEN) {
            return LabeledStatement();
        }
        break;
    default: break;
    }

    /*
     * A shared prefix keeps decorators and modifiers attached to their final owner.
     */
    auto* node = Begin(K::EXPRESSION_STATEMENT);
    if (At(K::IMPORT_KEYWORD) && Peek(1).kind_ != K::LESS_THAN_TOKEN &&
        Peek(1).kind_ != K::OPEN_PAREN_TOKEN && Peek(1).kind_ != K::DOT_TOKEN) {
        const auto first     = Peek(1).kind_;
        const auto next      = Peek(2).kind_;
        const bool typeOnly  = first == K::TYPE_KEYWORD && next >= K::IDENTIFIER &&
                               (next != K::FROM_KEYWORD || Peek(3).kind_ == K::EQUALS_TOKEN);
        const auto afterName = typeOnly ? Peek(3).kind_ : next;
        const bool named =
            first == K::TYPE_KEYWORD && (next == K::OPEN_BRACE_TOKEN || next == K::ASTERISK_TOKEN);
        if ((first == K::IDENTIFIER || first >= K::IMPLEMENTS_KEYWORD) && !named &&
            (first != K::DEFER_KEYWORD || next == K::EQUALS_TOKEN) &&
            afterName != K::FROM_KEYWORD && afterName != K::COMMA_TOKEN) {
            return ImportEqualsDeclaration(node);
        }
        return ImportDeclaration(node);
    }
    if (At(K::EXPORT_KEYWORD)) {
        if (Peek(1).kind_ == K::OPEN_BRACE_TOKEN || Peek(1).kind_ == K::ASTERISK_TOKEN ||
            (Peek(1).kind_ == K::TYPE_KEYWORD &&
             (Peek(2).kind_ == K::OPEN_BRACE_TOKEN || Peek(2).kind_ == K::ASTERISK_TOKEN))) {
            return ExportDeclaration(node);
        }
        if (Peek(1).kind_ == K::AS_KEYWORD) {
            return NamespaceExportDeclaration(node);
        }
        if (Peek(1).kind_ == K::EQUALS_TOKEN ||
            (Peek(1).kind_ == K::DEFAULT_KEYWORD && Peek(2).kind_ != K::CLASS_KEYWORD &&
             Peek(2).kind_ != K::FUNCTION_KEYWORD &&
             !(Peek(2).kind_ == K::ASYNC_KEYWORD && Peek(3).kind_ == K::FUNCTION_KEYWORD) &&
             Peek(2).kind_ != K::AT_TOKEN &&
             (Peek(2).kind_ != K::ABSTRACT_KEYWORD || Peek(3).kind_ != K::CLASS_KEYWORD) &&
             Peek(2).kind_ != K::INTERFACE_KEYWORD)) {
            return ExportAssignment(node);
        }
    }
    if (At(K::DECLARE_KEYWORD) && Peek(1).kind_ == K::IDENTIFIER) {
        return ExpressionStatement(node);
    }
    if (At(K::DECLARE_KEYWORD) &&
        (Peek(1).kind_ == K::MODULE_KEYWORD || Peek(1).kind_ == K::NAMESPACE_KEYWORD) &&
        Peek(2).kind_ < K::IMPLEMENTS_KEYWORD && Peek(2).kind_ != K::IDENTIFIER &&
        Peek(2).kind_ != K::STRING_LITERAL) {
        return ExpressionStatement(node);
    }
    if (Peek(1).kind_ != K::OPEN_BRACKET_TOKEN) {
        Modifiers(node);
    }
    /*
     * A declare modifier applies to the entire declaration, including any
     * modifiers preceding it. Sibling statements retain their outer context.
     */
    const auto outer = flags_;
    for (const auto* modifier : node->Children()) {
        if (modifier->kind_ == K::DECLARE_KEYWORD) {
            flags_ |= Flags::kAmbient;
            node->flags_ |= Flags::kAmbient;
            for (auto* child : node->Children()) {
                child->flags_ |= Flags::kAmbient;
            }
            break;
        }
    }

    Node* result;
    if (At(K::EXPORT_KEYWORD) && Peek(1).kind_ == K::AS_KEYWORD) {
        result = NamespaceExportDeclaration(node);
    } else if (
        At(K::EXPORT_KEYWORD) &&
        (Peek(1).kind_ == K::OPEN_BRACE_TOKEN || Peek(1).kind_ == K::ASTERISK_TOKEN)) {
        result = ExportDeclaration(node);
    } else if (
        At(K::EXPORT_KEYWORD) &&
        (Peek(1).kind_ == K::EQUALS_TOKEN || Peek(1).kind_ == K::DEFAULT_KEYWORD)) {
        result = ExportAssignment(node);
    } else if (
        At(K::IMPORT_KEYWORD) && !node->Children().empty() &&
        Peek(1).kind_ != K::OPEN_PAREN_TOKEN && Peek(1).kind_ != K::DOT_TOKEN) {
        const bool alias = Peek(2).kind_ == K::EQUALS_TOKEN ||
                           (Peek(1).kind_ == K::TYPE_KEYWORD && Peek(3).kind_ == K::EQUALS_TOKEN);
        result           = alias ? ImportEqualsDeclaration(node) : ImportDeclaration(node);
    } else {
        result = (IsVariableStart() || (!node->Children().empty() && At(K::USING_KEYWORD)))
                     ? VariableStatement(node)
                     : Declaration(node);
    }
    flags_ = outer;
    return result;
}

}
