/**
 * @file ir-jsx-namespaced-name.h
 * @brief Generated JsxNamespacedName production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_NAMESPACED_NAME_H
#define TSCC_AST_NODES_IR_JSX_NAMESPACED_NAME_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Separates the namespace prefix from the local JSX name.
 */
class JsxNamespacedName final : public SyntaxNode<Kind::JSX_NAMESPACED_NAME> {
public:

    using SyntaxNode<Kind::JSX_NAMESPACED_NAME>::SyntaxNode;

    /**
     * @brief Inspect the namespace child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Namespace() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the local name child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* LocalName() const noexcept {
        return Child(1);
    }
};

}

#endif
