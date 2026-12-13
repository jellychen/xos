/**
 * @file sp-arrow-start.cc
 * @brief Look ahead for a complete arrow function signature.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Balance generic parameters and formal parameters independently.
 * @param offset First token after any async modifier.
 * @return True when the signature ends with an arrow.
 */
bool Parser::ArrowStart(size_t offset) const {
    const bool async = offset != 0;
    if (Peek(offset).kind_ == K::LESS_THAN_TOKEN) {
        if (jsx_ && (Peek(offset + 2).kind_ == K::GREATER_THAN_TOKEN ||
                     (Peek(offset + 2).kind_ == K::EXTENDS_KEYWORD &&
                      (Peek(offset + 3).kind_ == K::EQUALS_TOKEN ||
                       Peek(offset + 3).kind_ == K::GREATER_THAN_TOKEN)))) {
            return false;
        }
        size_t depth = 1;
        while (depth) {
            const auto kind = Peek(++offset).kind_;
            if (kind == K::END_OF_FILE) {
                return false;
            }
            if (kind == K::LESS_THAN_TOKEN) {
                ++depth;
            } else if (kind == K::GREATER_THAN_TOKEN) {
                --depth;
            }
        }
        ++offset;
    }
    if (Peek(offset).kind_ != K::OPEN_PAREN_TOKEN || Peek(offset + 1).kind_ == K::NUMERIC_LITERAL ||
        Peek(offset + 1).kind_ == K::STRING_LITERAL ||
        Peek(offset + 1).kind_ == K::OPEN_PAREN_TOKEN) {
        return false;
    }

    if ((flags_ & Flags::kAwaitContext) && Peek(offset + 1).kind_ == K::AWAIT_KEYWORD) {
        return false;
    }
    const bool typed =
        Peek(offset + 1).kind_ == K::DOT_DOT_DOT_TOKEN ||
        ((Peek(offset + 1).kind_ == K::IDENTIFIER || Peek(offset + 1).kind_ == K::THIS_KEYWORD) &&
         Peek(offset + 2).kind_ == K::COLON_TOKEN);
    const auto start = offset;
    size_t     depth = 1;
    while (depth) {
        if (typed && depth == 1 && Peek(offset + 1).kind_ == K::EQUALS_GREATER_THAN_TOKEN) {
            return true;
        }
        const auto kind = Peek(++offset).kind_;
        if (kind == K::END_OF_FILE) {
            return false;
        }
        if (depth == 1 &&
            ((kind == K::OPEN_PAREN_TOKEN && Peek(offset - 1).kind_ == K::COMMA_TOKEN) ||
             (async && kind == K::AWAIT_KEYWORD &&
              Peek(offset + 1).kind_ == K::EQUALS_GREATER_THAN_TOKEN))) {
            return false;
        }
        if (kind == K::OPEN_PAREN_TOKEN) {
            ++depth;
        } else if (kind == K::CLOSE_PAREN_TOKEN) {
            --depth;
        }
    }
    if (Peek(++offset).kind_ != K::COLON_TOKEN) {
        return typed || Peek(offset).kind_ == K::EQUALS_GREATER_THAN_TOKEN ||
               ((typed || offset == start + 2 ||
                 (offset == start + 3 && Peek(start + 1).kind_ == K::IDENTIFIER)) &&
                Peek(offset).kind_ == K::OPEN_BRACE_TOKEN && !Peek(offset).newline_);
    }

    /*
     * A return type can contain nested tuples, object types and signatures.
     * Stop at the boundary of the enclosing expression.
     */
    if (Peek(offset + 1).kind_ == K::EQUALS_GREATER_THAN_TOKEN) {
        return false;
    }
    if ((typed || offset == start + 2) && !conditional_operand_) {
        return true;
    }
    if ((typed || offset == start + 2) && Peek(offset + 1).kind_ >= K::IDENTIFIER &&
        Peek(offset + 2).kind_ == K::OPEN_BRACE_TOKEN) {
        return true;
    }
    size_t questions = 0;
    bool   arrow     = false;
    for (++offset; index_ + offset < tokens_.size(); ++offset) {
        const auto kind = Peek(offset).kind_;
        if (!depth) {
            if (kind == K::EQUALS_GREATER_THAN_TOKEN) {
                if (!conditional_operand_) {
                    return true;
                }
                arrow = true;
            }
            if (arrow && !questions && kind == K::COLON_TOKEN) {
                return true;
            }
            if (kind == K::QUESTION_TOKEN) {
                ++questions;
            } else if (kind == K::COLON_TOKEN && questions) {
                --questions;
                continue;
            }
            if (kind == K::EQUALS_TOKEN || kind == K::COMMA_TOKEN || kind == K::COLON_TOKEN ||
                kind == K::SEMICOLON_TOKEN) {
                return false;
            }
        }
        if (kind == K::OPEN_PAREN_TOKEN || kind == K::OPEN_BRACE_TOKEN ||
            kind == K::OPEN_BRACKET_TOKEN || kind == K::LESS_THAN_TOKEN) {
            ++depth;
        } else if (
            kind == K::CLOSE_PAREN_TOKEN || kind == K::CLOSE_BRACE_TOKEN ||
            kind == K::CLOSE_BRACKET_TOKEN || kind == K::GREATER_THAN_TOKEN) {
            if (!depth) {
                return false;
            }
            --depth;
        }
    }
    return false;
}

}
