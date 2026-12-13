/**
 * @file sp-top-level-statement.cc
 * @brief Top-level await disambiguation.
 */

#include "sp-parser.h"

#include <algorithm>

namespace XOS::TSCC {

/**
 * @brief Locate module indicators outside nested blocks only when an await needs a decision.
 * @return Whether module syntax enables top-level await.
 */
bool Parser::ExternalModule() {
    if (!module_checked_) {
        module_checked_ = true;
        size_t braces   = 0;
        for (size_t i = 0; i + 1 < tokens_.size(); ++i) {
            const auto kind = tokens_[i].kind_;
            if (kind == K::OPEN_BRACE_TOKEN) {
                ++braces;
            } else if (kind == K::CLOSE_BRACE_TOKEN && braces) {
                --braces;
            } else if (
                !braces &&
                (!i || (tokens_[i - 1].kind_ != K::DOT_TOKEN &&
                        tokens_[i - 1].kind_ != K::QUESTION_DOT_TOKEN)) &&
                (kind == K::EXPORT_KEYWORD ||
                 (kind == K::IMPORT_KEYWORD && tokens_[i + 1].kind_ != K::OPEN_PAREN_TOKEN))) {
                external_module_ = true;
                break;
            }
        }
    }
    return external_module_;
}

/**
 * @brief Retry an ambiguous await expression only in a non-ambient external module.
 * @return Final statement including the appropriate context flags.
 */
Node* Parser::TopLevelStatement() {
    const auto before   = index_;
    const auto children = statements_->Children().size();
    const auto count    = errors_.size();
    if (index_ < reparse_end_) {
        flags_ |= Flags::kAwaitContext;
        auto* statement = Statement();
        flags_ &= ~Flags::kAwaitContext;
        return statement;
    }
    const auto source  = source_flags_;
    const auto binding = binding_flags_;
    possible_await_    = false;
    auto* node         = Statement();
    if (!possible_await_ || (node->flags_ & Flags::kAmbient) ||
        node->kind_ == K::EXPORT_ASSIGNMENT || node->kind_ == K::FUNCTION_DECLARATION ||
        !ExternalModule()) {
        return node;
    }

    while (statements_->Children().size() > children) {
        (void)statements_->Detach(statements_->Children().size() - 1);
    }
    const auto originalEnd = index_;
    index_                 = before;
    errors_.resize(count);
    pending_error_ = false;
    source_flags_  = source;
    binding_flags_ = binding;
    flags_ |= Flags::kAwaitContext;
    node         = Statement();
    reparse_end_ = originalEnd;
    /*
     * Recovery may have closed the statement at an inner brace. Extend the
     * await context through the matching delimiter of the original span.
     */
    if (errors_.size() > count && index_ && tokens_[index_ - 1].kind_ == K::CLOSE_BRACE_TOKEN) {
        size_t depth = 0;
        for (auto i = before; i < index_; ++i) {
            if (tokens_[i].kind_ == K::OPEN_BRACE_TOKEN) {
                ++depth;
            } else if (depth && tokens_[i].kind_ == K::CLOSE_BRACE_TOKEN) {
                --depth;
            }
        }
        for (auto i = index_; depth && i < tokens_.size(); ++i) {
            if (tokens_[i].kind_ == K::OPEN_BRACE_TOKEN) {
                ++depth;
            } else if (tokens_[i].kind_ == K::CLOSE_BRACE_TOKEN && !--depth) {
                reparse_end_ = std::max(reparse_end_, i + 1);
            }
        }
    }
    flags_ &= ~Flags::kAwaitContext;
    return node;
}

}
