/**
 * @file sp-doc-namespace.cc
 * @brief Qualified JavaScript typedefs.
 */

#include "sp-documentation.h"
#include "../compiler-strings.h"

namespace XOS::TSCC {

/**
 * @brief Accumulate namespace declarations from the last qualifier outwards.
 * @param alias Alias with the terminal identifier.
 * @param name Full dotted name.
 * @return Root of the namespace chain.
 */
Node* Documentation::Qualify(Node* alias, std::string_view name) {
    const auto end   = static_cast<size_t>(name.data() - source_.data()) + name.size();
    Node*      child = alias;
    while (name.rfind('.') != name.npos) {
        name             = name.substr(0, name.rfind('.'));
        auto* identifier = Name(name);
        auto* scope      = Make(Kind::MODULE_DECLARATION, identifier->first_, end);
        auto* body       = Make(Kind::MODULE_BLOCK, identifier->first_, end);
        child->Insert(0, *Make(Kind::EXPORT_KEYWORD, child->first_, child->last_));
        body->Append(*child);
        scope->Append(*identifier);
        scope->Append(*body);
        child = scope;
    }
    return child;
}

}
