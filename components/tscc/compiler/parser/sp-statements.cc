/**
 * @file sp-statements.cc
 * @brief Statements recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "../lexical/lex-cursor.h"
#include "sp-documentation.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Statements production.
 * @code
 * <Statements> ::= <Statement> <Statements>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 * @param clause Whether a case label ends this statement list.
 */
void Parser::Statements(Node* node, bool clause) {
    /*
     * Stop before the next clause label. A stray brace at file scope needs recovery.
     */
    auto* outer     = statements_;
    statements_     = node;
    const bool file = node->kind_ == K::SOURCE_FILE;

    while (!At(K::END_OF_FILE) && (file || !At(K::CLOSE_BRACE_TOKEN))) {
        if (clause && (At(K::CASE_KEYWORD) || At(K::DEFAULT_KEYWORD))) {
            break;
        }
        if (!(file && index_ < reparse_end_) && !StatementStart()) {
            if (At(K::HASH_TOKEN) && Peek(1).kind_ == K::EXCLAMATION_TOKEN &&
                Peek().end_ == Peek(1).start_) {
                CheckToken();
            } else if (At(K::UNKNOWN)) {
                size_t width = 0;
                if (Detail::Cursor(Peek().text_).Scalar(width) == 0xfffd) {
                    errors_.push_back({1490, 0, 0, 0});
                    errors_.push_back({1128, Peek().start_, tokens_.back().end_, Peek().byte_});
                    index_         = tokens_.size() - 1;
                    pending_error_ = true;
                    break;
                }
                CheckToken();
            } else {
                const bool assignment = At(K::EQUALS_TOKEN) && index_ &&
                                        tokens_[index_ - 1].kind_ == K::CLOSE_BRACE_TOKEN;
                Error(
                    assignment                       ? 2809
                    : clause                         ? 1129
                    : file && At(K::DEFAULT_KEYWORD) ? 1005
                                                     : 1128);
                if (!file && class_members_ && ClassMemberStart()) {
                    break;
                }
            }
            pending_error_ = true;
            ++index_;
            continue;
        }
        const auto before    = index_;
        auto*      statement = file ? TopLevelStatement() : Statement();
        if (tokens_[before].js_doc_) {
            if (flags_ & Flags::kJavaScriptFile) {
                Documentation documentation(*this, before, true);
                if (documentation.HasComment()) {
                    statement->flags_ |= Flags::kHasJsDoc;
                    documentation.Apply(*statement, node);
                }
            } else {
                statement->flags_ |= Flags::kHasJsDoc;
            }
            if (tokens_[before].deprecated_) {
                statement->flags_ |= Flags::kPossiblyDeprecated;
            }
        }
        Add(node, statement);
        Progress(before);
    }
    statements_ = outer;
}

}
