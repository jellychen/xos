/**
 * @file sp-expression-statement.cc
 * @brief ExpressionStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "../lexical/lex-spelling.h"

namespace XOS::TSCC {

namespace {

/**
 * @brief Check for a case-only keyword typo or a missing space after a keyword.
 * @param name Unrecognized statement identifier.
 * @return Diagnostic number for the most specific recovery.
 */
int KeywordDiagnostic(std::string_view name) {
    for (auto i = static_cast<size_t>(Kind::BREAK_KEYWORD);
         i <= static_cast<size_t>(Kind::DEFER_KEYWORD);
         ++i) {
        const auto word = Detail::kSpellings[i];
        if (word.size() <= 2) {
            continue;
        }
        if (name.size() > word.size() + 2 &&
            (name.starts_with(word) || name.ends_with(word) ||
             (name.front() >= 'a' && name.front() <= 'z' &&
              name[name.size() - word.size() - 1] == (word.front() - 32) &&
              name.substr(0, name.size() - 1).ends_with(word.substr(1))))) {
            return 1435;
        }
        if (word.size() >= 3 && name.size() == word.size() + 1 &&
            (name.starts_with(word) || name.ends_with(word))) {
            return 1435;
        }
        if (word.size() >= 4 && word.size() == name.size() && word != name &&
            word.substr(0, word.size() - 1) == name.substr(0, name.size() - 1)) {
            return 1435;
        }
        if (word.size() == name.size() && word != name) {
            size_t j = 0;
            while (j < name.size() && (name[j] | 0x20) == word[j]) {
                ++j;
            }
            if (j == name.size()) {
                return 1435;
            }
        }
    }
    return 1434;
}

}

/**
 * @brief Recognize the ExpressionStatement production.
 * @code
 * <ExpressionStatement> ::= <Expression> <Semi>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ExpressionStatement(Node* node) {
    Add(node, Expression());
    if (node->Children().back()->kind_ == K::TAGGED_TEMPLATE_EXPRESSION &&
        At(K::OPEN_BRACE_TOKEN) && !Peek().newline_) {
        const auto* literal = node->Children().back()->Children().back();
        errors_.push_back({1443, literal->start_, literal->end_, literal->first_});
        pending_error_ = true;
    } else if (
        At(K::UNKNOWN) && !Peek().newline_ &&
        (node->Children().back()->kind_ != K::IDENTIFIER ||
         node->Children().back()->text_.empty() || Peek(1).kind_ == K::SEMICOLON_TOKEN)) {
        pending_error_ = true;
    } else if (
        At(K::OPEN_BRACE_TOKEN) && node->Children().size() == 1 &&
        node->Child(0)->kind_ == K::IDENTIFIER && !Peek().newline_ &&
        (node->Child(0)->text_ == Detail::kSpellings[static_cast<size_t>(K::MODULE_KEYWORD)] ||
         node->Child(0)->text_ == Detail::kSpellings[static_cast<size_t>(K::NAMESPACE_KEYWORD)])) {
        Error(1437);
    } else if (
        node->Children().size() == 1 && node->Child(0)->kind_ == K::IDENTIFIER &&
        !At(K::SEMICOLON_TOKEN) && !At(K::END_OF_FILE) && !At(K::CLOSE_BRACE_TOKEN) &&
        !At(K::UNKNOWN) && !Peek().newline_ && !node->Child(0)->text_.empty()) {
        const auto* identifier = node->Child(0);
        if (!errors_.empty() && errors_.back().start_ == identifier->start_) {
            pending_error_ = true;
            return Finish(node);
        }
        if (identifier->text_ == Detail::kSpellings[static_cast<size_t>(K::DECLARE_KEYWORD)]) {
            return Finish(node);
        }
        if (identifier->text_ == Detail::kSpellings[static_cast<size_t>(K::VAR_KEYWORD)] ||
            identifier->text_ == Detail::kSpellings[static_cast<size_t>(K::CONST_KEYWORD)] ||
            identifier->text_ == Detail::kSpellings[static_cast<size_t>(K::LET_KEYWORD)]) {
            errors_.push_back({1440, identifier->start_, identifier->end_, identifier->first_});
            pending_error_ = true;
            return Finish(node);
        }
        if (identifier->text_ == Detail::kSpellings[static_cast<size_t>(K::NAMESPACE_KEYWORD)] ||
            identifier->text_ == Detail::kSpellings[static_cast<size_t>(K::MODULE_KEYWORD)]) {
            Error(2819);
            return Finish(node);
        }
        if (identifier->text_ == Detail::kSpellings[static_cast<size_t>(K::INTERFACE_KEYWORD)]) {
            Error(At(K::OPEN_BRACE_TOKEN) ? 1438 : 2427);
            return Finish(node);
        }
        if (identifier->text_ == Detail::kSpellings[static_cast<size_t>(K::TYPE_KEYWORD)]) {
            Error(At(K::EQUALS_TOKEN) ? 1439 : 2457);
            return Finish(node);
        }
        if (identifier->text_ == Detail::kSpellings[static_cast<size_t>(K::IS_KEYWORD)]) {
            errors_.push_back({1228, identifier->start_, Peek().start_, identifier->first_});
        } else {
            errors_.push_back(
                {KeywordDiagnostic(identifier->text_),
                 identifier->start_,
                 identifier->end_,
                 identifier->first_});
        }
        pending_error_ = true;
    } else {
        Semi();
    }
    return Finish(node);
}

}
