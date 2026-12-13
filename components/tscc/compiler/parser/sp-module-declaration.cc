/**
 * @file sp-module-declaration.cc
 * @brief ModuleDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Modifiers are already attached. The cursor points at the declaration keyword.
 * @code
 * <ModuleDeclaration> ::= <Modifiers> <ModuleIntroducer> <Entity> <ModuleBlock>
 *     | <Modifiers> "global" <ModuleBlock>
 *     | <Modifiers> "module" <StringLiteral> <ModuleBlock>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ModuleDeclaration(Node* node) {
    arena_.Resolve(node, K::MODULE_DECLARATION);
    if (node->Children().empty() || !(node->Children().front()->flags_ & Flags::kReparsed)) {
        if (!At(K::GLOBAL_KEYWORD)) {
            ModuleIntroducer();
        }
    }
    Add(node, Name());
    if (Take(K::DOT_TOKEN)) {
        /*
         * A.B declares A with an implicitly exported nested namespace B.
         */
        auto* nested     = Begin(K::MODULE_DECLARATION);
        auto* modifier   = Begin(K::EXPORT_KEYWORD);
        modifier->flags_ = Flags::kReparsed;
        modifier->start_ = modifier->end_ = modifier->pos_;
        modifier->last_                   = modifier->first_;
        Add(nested, modifier);
        Add(node, ModuleDeclaration(nested));
    } else if (At(K::OPEN_BRACE_TOKEN)) {
        auto* body = ModuleBlock();
        Add(node, body);
    } else {
        Semi();
    }
    return Finish(node);
}

}
