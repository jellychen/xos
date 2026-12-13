/**
 * @file sp-recover-list.cc
 * @brief Synchronize invalid list elements with the surrounding syntax.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Preserve a token accepted by an outer context and discard other invalid tokens.
 * @param list List that failed to recognize the current element.
 * @return True when the caller should close the current list.
 */
bool Parser::RecoverList(List list) {
    if (At(K::UNKNOWN)) {
        CheckToken();
        pending_error_ = true;
        ++index_;
        return false;
    }
    switch (list) {
    case List::ARGUMENTS:       Error(1135); break;
    case List::PARAMETERS:      Error(Peek().kind_ >= K::BREAK_KEYWORD ? 1390 : 1138); break;
    case List::VARIABLES:       Error(Peek().kind_ >= K::BREAK_KEYWORD ? 1389 : 1134); break;
    case List::ARRAY:           Error(1137); break;
    case List::ARRAY_BINDINGS:  Error(1181); break;
    case List::OBJECT_BINDINGS: Error(1180); break;
    case List::ENUM_MEMBERS:    Error(1132); break;
    case List::PROPERTIES:      Error(1136); break;
    default:                    Error(At(K::FROM_KEYWORD) ? 1005 : 1003); break;
    }

    for (unsigned i = 0; i < static_cast<unsigned>(List::COUNT); ++i) {
        if (lists_ & (1u << i)) {
            const auto context = static_cast<List>(i);
            if (ListEnd(context) || ListStart(context)) {
                return true;
            }
        }
    }
    if (list == List::PROPERTIES && At(K::OPEN_BRACE_TOKEN) && index_ &&
        tokens_[index_ - 1].kind_ == K::CLOSE_PAREN_TOKEN) {
        ++index_;
        return false;
    }
    if ((StatementStart() && !At(K::SEMICOLON_TOKEN)) ||
        (At(K::CLOSE_BRACE_TOKEN) &&
         (class_members_ || (statements_ && statements_->kind_ != K::SOURCE_FILE)))) {
        return true;
    }
    ++index_;
    return false;
}

}
