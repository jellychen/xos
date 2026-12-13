/**
 * @file sp-consume-keyword.cc
 * @brief Validate Unicode escapes only after resolving contextual keywords.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Report escaped spellings on a keyword without rejecting identifier names.
 */
void Parser::ConsumeKeyword() {
    if (Peek().text_.find('\\') != View::npos) {
        Error(1260);
    }
    ++index_;
}

}
