/**
 * @file sp-jsx-children.cc
 * @brief JsxChildren recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxChildren production.
 * @code
 * <JsxChildren> ::= <JsxChild> <JsxChildren>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::JsxChildren(Node* node) {
    for (;;) {
        if (At(K::END_OF_FILE) && Peek().conflict_) {
            break;
        }
        /*
         * Whitespace before a tag or embedded expression belongs to a JSX text node.
         */
        if (node->Children().back()->kind_ != K::JSX_TEXT &&
            node->Children().back()->end_ < Peek().start_ && Peek().pos_ < Peek().start_ &&
            (At(K::LESS_THAN_SLASH_TOKEN) || At(K::LESS_THAN_TOKEN) || At(K::OPEN_BRACE_TOKEN) ||
             At(K::END_OF_FILE))) {
            auto* text          = Begin(K::JSX_TEXT);
            text->first_        = tokens_[index_ - 1].byte_ + tokens_[index_ - 1].text_.size();
            text->last_         = Peek().byte_;
            const auto previous = text->first_;
            while (text->first_ < text->last_ && !source_.empty()) {
                const auto c = source_[text->first_];
                if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                    break;
                }
                ++text->first_;
            }
            if (!source_.empty()) {
                text->start_ = text->pos_ + text->first_ - previous;
            }
            text->end_ = Peek().start_;
            Add(node, text);
        }
        if (At(K::LESS_THAN_SLASH_TOKEN) || At(K::END_OF_FILE)) {
            break;
        }
        const auto before = index_;
        auto*      child  = JsxChild();
        if (child->kind_ == K::JSX_TEXT && (child->flags_ & Flags::kNodeError)) {
            auto* previous = node->Children().back();
            if (previous->kind_ == K::JSX_ELEMENT) {
                previous = previous->Children().back();
            }
            previous->flags_ |= Flags::kNodeError;
        }
        Add(node, child);
        Progress(before);
    }
}

}
