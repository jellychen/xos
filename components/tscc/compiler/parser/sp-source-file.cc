/**
 * @file sp-source-file.cc
 * @brief SourceFile recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "../lexical/lex-cursor.h"
#include "sp-documentation.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the SourceFile production.
 * @code
 * <SourceFile> ::= <Statements> <EndOfFile>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::SourceFile() {
    auto* root   = Begin(K::SOURCE_FILE);
    root->first_ = root->origin_ = 0;
    size_t     width             = 0;
    const bool binary = At(K::UNKNOWN) && Detail::Cursor(Peek().text_).Scalar(width) == 0xfffd;
    if (binary) {
        errors_.push_back({1490, 0, 0, 0});
        pending_error_ = true;
        index_         = tokens_.size() - 1;
        root->start_   = 0;
    } else {
        Statements(root, false);
    }
    auto* eof = Leaf();
    if (jsx_ && !root->Children().empty() &&
        (root->Children().back()->end_ == eof->end_ || Peek().conflict_)) {
        eof->pos_ = eof->end_;
    }
    if (binary) {
        eof->pos_ = eof->start_;
    } else if (Peek().js_doc_) {
        eof->flags_ |= Flags::kHasJsDoc;
        if (flags_ & Flags::kJavaScriptFile) {
            Documentation(*this, index_).Apply(*eof, root);
        }
    }
    Add(root, eof);
    if (!binary && tokens_.front().byte_) {
        References();
    }
    root->flags_ |= source_flags_;
    root->end_  = Peek().end_;
    root->last_ = root->limit_ = Peek().byte_;
    return root;
}

}
