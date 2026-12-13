/**
 * @file sp-jsx-element.cc
 * @brief JsxElement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "../lexical/lex-cursor.h"

namespace XOS::TSCC {

namespace {

/**
 * @brief Compare name components independently of whitespace around dots or colons.
 * @param left Opening tag name.
 * @param right Closing tag name.
 * @return True when the two tags identify the same JSX element.
 */
bool SameTag(const Node* left, const Node* right) {
    if (left->kind_ != right->kind_ ||
        (left->text_ != right->text_ &&
         !Detail::Cursor::MatchesIdentifier(left->text_, right->text_) &&
         !Detail::Cursor::MatchesIdentifier(right->text_, left->text_)) ||
        left->Children().size() != right->Children().size()) {
        return false;
    }
    for (size_t i = 0; i < left->Children().size(); ++i) {
        if (!SameTag(left->Child(i), right->Child(i))) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief The opening tag is complete. Read children until the matching closing tag.
 * @code
 * <JsxElement> ::= <JsxOpeningElement> <JsxChildren> <JsxClosingElement>
 * @endcode
 * @param open Completed opening tag.
 * @return Arena-owned subtree.
 */
Node* Parser::JsxElement(Node* open) {
    auto*       node   = Wrap(K::JSX_ELEMENT, open);
    const auto* parent = jsx_parent_;
    const auto* name   = open->Child(0);
    jsx_parent_        = name;
    JsxChildren(node);
    jsx_parent_ = parent;

    /*
     * JSX text includes trivia through EOF. Both missing nodes are located
     * after that trivia, even when the ordinary token cursor stops earlier.
     */
    if (At(K::END_OF_FILE)) {
        if (Peek().conflict_) {
            CheckToken();
            const auto boundary = tokens_[index_ - 1].byte_ + tokens_[index_ - 1].text_.size();
            errors_.push_back({1005, Peek().pos_, Peek().end_, boundary});
            pending_error_ = true;
            auto* close    = Begin(K::JSX_CLOSING_ELEMENT);
            Add(close, Finish(Begin(K::IDENTIFIER)));
            pending_error_ = true;
            Add(node, Finish(close));
            pending_error_ = true;
            return Finish(node);
        }
        if (errors_.empty() || errors_.back().start_ != name->start_) {
            errors_.push_back({17008, name->start_, name->end_, name->first_});
        }
        Error(1005);
        auto* close   = Begin(K::JSX_CLOSING_ELEMENT);
        close->pos_   = close->start_;
        auto* missing = Begin(K::IDENTIFIER);
        missing->pos_ = missing->start_;
        Add(close, Complete(missing));
        pending_error_ = true;
        Add(node, Complete(close));
        node->end_  = Peek().end_;
        node->last_ = node->limit_ = Peek().byte_;
        pending_error_             = name->end_ != name->start_;
        return Complete(node);
    }

    const auto  before = index_;
    auto*       close  = JsxClosingElement();
    const auto* actual = close->Child(0);
    if (actual && !(close->flags_ & Flags::kNodeError) && !SameTag(name, actual)) {
        if (parent && SameTag(actual, parent)) {
            /*
             * Hand the closing delimiter back to the parent. The synthetic
             * inner close has no width and owns no part of the parent's name.
             */
            index_ = before;
            errors_.push_back({17008, name->start_, name->end_, name->first_});
            close       = Begin(K::JSX_CLOSING_ELEMENT);
            close->pos_ = close->end_ = close->start_;
            close->last_ = close->limit_ = close->first_;
            auto* missing                = Begin(K::IDENTIFIER);
            missing->pos_ = missing->end_ = missing->start_;
            missing->last_ = missing->limit_ = missing->first_;
            Add(close, missing);
            Add(node, close);
            node->end_  = Peek().start_;
            node->last_ = node->limit_ = Peek().byte_;
            return Complete(node);
        } else if (actual->end_ > actual->start_) {
            errors_.push_back({17002, actual->start_, actual->end_, actual->first_});
            pending_error_ = true;
        }
    }
    Add(node, close);
    return Finish(node);
}

}
