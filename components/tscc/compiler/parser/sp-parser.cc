/**
 * @file sp-parser.cc
 * @brief Shared token cursor, diagnostics and source range construction.
 */

#include "sp-parser.h"

#include <algorithm>

namespace XOS::TSCC {

/**
 * @brief Inspect a token without advancing past EOF.
 * @param ahead Number of tokens to skip.
 * @return Borrowed token or the EOF sentinel.
 */
const Token& Parser::Peek(size_t ahead) const {
    return tokens_[std::min(index_ + ahead, tokens_.size() - 1)];
}

/**
 * @brief Test the current token kind.
 * @param kind Expected token category.
 * @return True on a match.
 */
bool Parser::At(K kind) const {
    return Peek().kind_ == kind;
}

/**
 * @brief Consume a matching nonempty token.
 * @param kind Expected token category.
 * @return True on a match.
 */
bool Parser::Take(K kind) {
    if (!At(kind) || At(K::END_OF_FILE)) {
        return false;
    }
    ++index_;
    return true;
}

/**
 * @brief Record the first syntax error at the current position.
 * @param code TypeScript diagnostic number.
 */
void Parser::Error(int code) {
    if (At(K::UNKNOWN) || At(K::HASH_TOKEN)) {
        CheckToken();
    }
    pending_error_ = true;
    if (errors_.empty() || errors_.back().start_ != Peek().start_) {
        const auto end =
            At(K::TEMPLATE_MIDDLE) || At(K::TEMPLATE_TAIL) ? Peek().start_ + 1 : Peek().end_;
        errors_.push_back({code, Peek().start_, end, Peek().byte_});
    }
}

/**
 * @brief Require a delimiter and recover by inserting it when absent.
 * @param kind Expected token category.
 */
void Parser::Expect(K kind) {
    if (!Take(kind)) {
        while (At(K::UNKNOWN)) {
            CheckToken();
            pending_error_ = true;
            ++index_;
        }
        if (Take(kind)) {
            return;
        }
        Error(1005);
    }
}

/**
 * @brief Allocate an unfinished node at the current token.
 * @param kind Syntax category for the new node.
 * @return Borrowed node owned by the program arena.
 */
Node* Parser::Begin(K kind) {
    const auto& t = Peek();
    auto*       n = arena_.Make(kind);
    n->flags_     = flags_;
    n->pos_       = t.pos_;
    n->start_     = t.start_;
    n->end_       = t.end_;
    n->origin_ = n->first_ = t.byte_;
    n->limit_ = n->last_ = t.byte_ + t.text_.size();
    return n;
}

/**
 * @brief Close the source range at the most recently consumed token.
 * @param node Arena-owned node being populated.
 * @return Borrowed node owned by the program arena.
 */
Node* Parser::Finish(Node* node) {
    if (node->pos_ == Peek().pos_ && node->first_ == Peek().byte_) {
        node->start_ = node->end_ = node->pos_;
        node->limit_ = node->last_ = node->first_;
    } else if (index_) {
        const auto& t = tokens_[index_ - 1];
        node->end_    = std::max(node->start_, t.end_);
        node->limit_ = node->last_ = std::max(node->first_, t.byte_ + t.text_.size());
    }
    if (jsx_ && (At(K::END_OF_FILE) || node->kind_ == K::JSX_ATTRIBUTES) &&
        !node->Children().empty()) {
        const auto* child = node->Children().back();
        if (child->end_ > node->end_) {
            node->end_  = child->end_;
            node->last_ = node->limit_ = child->last_;
        }
    }
    return Complete(node);
}

/**
 * @brief Attach a child in traversal order before binding.
 * @param node Arena-owned node being populated.
 * @param child Borrowed subtree to attach.
 */
void Parser::Add(Node* node, Node* child) {
    if (child) {
        node->Append(*child);
    }
}

/**
 * @brief Start a composite expression with an already parsed operand.
 * @param kind Syntax category for the new node.
 * @param left Previously parsed left operand.
 * @return Borrowed node owned by the program arena.
 */
Node* Parser::Wrap(K kind, Node* left) {
    auto* node = Begin(kind);
    node->pos_ = left->pos_;
    node->start_ =
        left->end_ == left->pos_ && left->pos_ == Peek().pos_ ? Peek().start_ : left->start_;
    node->origin_ = node->first_ = left->first_;
    Add(node, left);
    return node;
}

/**
 * @brief Consume one token as a syntax leaf.
 * @param kind Syntax category for the new node.
 * @return Borrowed node owned by the program arena.
 */
Node* Parser::Leaf(K kind) {
    auto* n  = Begin(kind == K::UNKNOWN ? Peek().kind_ : kind);
    n->text_ = Peek().text_;
    if ((flags_ & Flags::kJsDoc) && Peek().doc_margin_ &&
        (kind == K::IDENTIFIER || At(K::IDENTIFIER))) {
        n->pos_ = n->start_;
    }

    if ((checked_ != index_ || ((At(K::NO_SUBSTITUTION_TEMPLATE_LITERAL) || At(K::TEMPLATE_TAIL)) &&
                                !errors_.empty() && errors_.back().start_ == Peek().end_)) &&
        CheckToken()) {
        pending_error_ = true;
    }
    if (!At(K::END_OF_FILE)) {
        ++index_;
    }
    return Complete(n);
}

/**
 * @brief Insert a zero-width identifier for recovery.
 * @param code TypeScript diagnostic number.
 * @return Borrowed node owned by the program arena.
 */
Node* Parser::Missing(int code) {
    if (Peek().conflict_) {
        CheckToken();
    }
    if (code == 1011 || code == 1146 ||
        (code == 1003 && Peek().newline_ && Peek().kind_ >= K::IDENTIFIER) ||
        ((code == 1003 || code == 1109 || code == 1110) && At(K::END_OF_FILE))) {
        if (errors_.empty() || errors_.back().start_ != Peek().pos_) {
            errors_.push_back({code, Peek().pos_, Peek().pos_, Peek().byte_});
        }
    } else {
        Error(code);
    }
    pending_error_ = false;
    auto* n        = Begin(K::IDENTIFIER);
    n->flags_ |= Flags::kNodeError;
    n->start_ = n->end_ = n->pos_;
    n->last_ = n->limit_ = n->first_;
    return n;
}

/**
 * @brief Advance on unsuccessful recovery to prevent repeated diagnostics.
 * @param before Token index before attempting a production.
 */
void Parser::Progress(size_t before) {
    if (index_ == before && !At(K::END_OF_FILE)) {
        Error(1128);
        ++index_;
    }
}

/**
 * @brief Parse the entire source file.
 * @return Arena-owned root including EOF and any recovery nodes.
 */
Node* Parser::Parse() {
    return SourceFile();
}

}
