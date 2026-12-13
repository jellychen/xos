/**
 * @file sp-declaration.cc
 * @brief Declaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Declaration production.
 * @code
 * <Declaration> ::= <FunctionDeclaration>
 *     | <InterfaceDeclaration>
 *     | <ClassDeclaration>
 *     | <ModuleDeclaration>
 *     | <TypeAliasDeclaration>
 *     | <EnumDeclaration>
 *     | <ImportDeclaration>
 *     | <ExportDeclaration>
 *     | <ExportAssignment>
 *     | <ImportEqualsDeclaration>
 *     | <NamespaceExportDeclaration>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::Declaration(Node* node) {
    if (node->Children().empty() && Peek(1).newline_ &&
        (At(K::INTERFACE_KEYWORD) || At(K::MODULE_KEYWORD) || At(K::NAMESPACE_KEYWORD) ||
         At(K::TYPE_KEYWORD))) {
        return ExpressionStatement(node);
    }
    switch (Peek().kind_) {
    case K::MODULE_KEYWORD:
    case K::NAMESPACE_KEYWORD:
        if (Peek(1).kind_ == K::IDENTIFIER || Peek(1).kind_ >= K::IMPLEMENTS_KEYWORD ||
            Peek(1).kind_ == K::STRING_LITERAL) {
            return ModuleDeclaration(node);
        }
        break;
    case K::GLOBAL_KEYWORD:
        if (Peek(1).kind_ == K::OPEN_BRACE_TOKEN ||
            (!Peek(1).newline_ && Peek(1).kind_ == K::IDENTIFIER)) {
            return ModuleDeclaration(node);
        }
        break;
    case K::FUNCTION_KEYWORD: return FunctionDeclaration(node);
    case K::CLASS_KEYWORD:    return ClassDeclaration(node);
    case K::INTERFACE_KEYWORD:
        if (Peek(1).kind_ == K::IDENTIFIER || Peek(1).kind_ >= K::IMPLEMENTS_KEYWORD) {
            return InterfaceDeclaration(node);
        }
        break;
    case K::ENUM_KEYWORD: return EnumDeclaration(node);
    case K::TYPE_KEYWORD:
        if (Peek(1).kind_ == K::IDENTIFIER || Peek(1).kind_ >= K::IMPLEMENTS_KEYWORD) {
            return TypeAliasDeclaration(node);
        }
        break;
    default: break;
    }
    if (!node->Children().empty() && node->Child(0)->kind_ == K::DECORATOR) {
        return MissingDeclaration(node, 1146);
    }
    return ExpressionStatement(node);
}

}
