/**
 * @file sp-delimited-list.cc
 * @brief Share separator insertion and recovery across comma-separated productions.
 */

#include "sp-parser.h"
#include "sp-documentation.h"

namespace XOS::TSCC {

/**
 * @brief Parse elements, retaining missing separators as diagnostics on the next completed node.
 * @param node Arena-owned parent.
 * @param list Grammar context selecting the element production.
 */
void Parser::DelimitedList(Node* node, List list) {
    const auto outer = lists_;
    lists_ |= 1u << static_cast<unsigned>(list);
    while (!At(K::END_OF_FILE)) {
        if (!ListStart(list)) {
            if (ListEnd(list) || RecoverList(list)) {
                break;
            }
            continue;
        }

        const auto before = index_;
        Node*      child  = nullptr;
        switch (list) {
        case List::ARGUMENTS:
        case List::ARRAY:           child = Element(); break;
        case List::PARAMETERS:      child = Parameter(); break;
        case List::OBJECT_BINDINGS:
        case List::ARRAY_BINDINGS:  child = BindingElement(list == List::OBJECT_BINDINGS); break;
        case List::VARIABLES:       child = VariableDeclaration(); break;
        case List::ENUM_MEMBERS:    child = EnumMember(); break;
        case List::IMPORTS:         child = ImportSpecifier(); break;
        case List::EXPORTS:         child = ExportSpecifier(); break;
        case List::PROPERTIES:
            child = Property();
            if (tokens_[before].js_doc_) {
                child->flags_ |= Flags::kHasJsDoc;
                if (flags_ & Flags::kJavaScriptFile) {
                    Documentation(*this, before).Apply(*child);
                }
            }
            break;
        case List::COUNT: break;
        }
        Add(node, child);
        if (Take(K::COMMA_TOKEN)) {
            continue;
        }
        if (ListEnd(list)) {
            break;
        }

        if (list == List::PARAMETERS && before == index_ && At(K::EXCLAMATION_TOKEN)) {
            ++index_;
            continue;
        }
        Error(list == List::ENUM_MEMBERS ? 1357 : 1005);
        if (list == List::PROPERTIES && !Peek().newline_) {
            Take(K::SEMICOLON_TOKEN);
        }
        if (before == index_ && !At(K::END_OF_FILE)) {
            ++index_;
        }
    }
    lists_ = outer;
}

}
