/**
 * @file sp-followed.cc
 * @brief Followed recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Look ahead across a balanced delimiter pair.
 * @param open Opening delimiter.
 * @param close Closing delimiter.
 * @param after Required token following the pair.
 * @return True on a match.
 */
bool Parser::Followed(K open, K close, K after) const {
    size_t depth = 0;
    for (size_t i = index_; i + 1 < tokens_.size(); ++i) {
        if (tokens_[i].kind_ == open) {
            ++depth;
        } else if (tokens_[i].kind_ == close && depth && !--depth) {
            return tokens_[i + 1].kind_ == after;
        }
    }
    return false;
}

}
