/**
 * @file step-cursor.h
 * @brief Scans Part 21 tokens and balanced lists without copying entity records.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_STEP_CURSOR_H
#define TS_SOLID_IO_STEP_CURSOR_H

#include "codec.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief A forward-only scanner over borrowed STEP text with explicit syntax checks.
 */
class StepCursor {
public:

    /**
     * @brief Attaches to a record or list.
     * @param input Text to consume without owning it.
     */
    explicit StepCursor(std::string_view input) noexcept : rest_(input) {
    }

    /**
     * @brief Skips separators and returns one token, keeping quoted strings intact.
     * @return Current token or an empty view at end or failure.
     */
    [[nodiscard]] std::string_view Next() noexcept {
        if (!Space() || rest_.empty()) {
            return {};
        }
        std::size_t size = 1;
        if (rest_.front() == '\'') {
            while (true) {
                size = rest_.find('\'', size);
                if (size == rest_.npos) {
                    valid_ = false;
                    return {};
                }
                ++size;
                if (size == rest_.size() || rest_[size] != '\'') {
                    break;
                }
                ++size;
            }
        } else if (std::string_view("(),;=").find(rest_.front()) == rest_.npos) {
            size = std::min(rest_.size(), rest_.find_first_of(" \t\r\n(),;=/'"));
            if (!size) {
                valid_ = false;
                return {};
            }
        }
        const auto token = rest_.substr(0, size);
        rest_.remove_prefix(size);
        return token;
    }

    /**
     * @brief Consumes a specific token only when it matches.
     * @param value Required token.
     * @return True on consumption.
     */
    [[nodiscard]] bool Take(std::string_view value) noexcept {
        const auto before = rest_;
        if (Next() == value) {
            return true;
        }
        rest_ = before;
        return false;
    }

    /**
     * @brief Reads a positive entity reference.
     * @param id Parsed identifier.
     * @return False on a missing marker or invalid number.
     */
    [[nodiscard]] bool Reference(unsigned& id) noexcept {
        const auto token = Next();
        return token.starts_with('#') && Number(token.substr(1), id) && id > 0;
    }

    /**
     * @brief Consumes an entity's quoted label and the following comma.
     * @return True when another attribute follows a complete label.
     */
    [[nodiscard]] bool Label() noexcept {
        return Next().starts_with('\'') && Take(",");
    }

    /**
     * @brief Reads a STEP boolean without accepting an unknown logical value.
     * @param value Parsed boolean.
     * @return True for .T. or .F.
     */
    [[nodiscard]] bool Flag(bool& value) noexcept {
        const auto token = Next();
        value            = token == ".T.";
        return value || token == ".F.";
    }

    /**
     * @brief Consumes a required reference after a comma.
     * @param id Positive reference.
     * @return True on a complete attribute.
     */
    [[nodiscard]] bool Link(unsigned& id) noexcept {
        return Take(",") && Reference(id);
    }

    /**
     * @brief Reads the interior of one balanced list, respecting comments and strings.
     * @param content Text between the matching parentheses.
     * @return False if the nesting budget or the available text is exhausted.
     */
    [[nodiscard]] bool Group(std::string_view& content) noexcept {
        if (!Take("(")) {
            return false;
        }
        unsigned depth = 1;
        for (std::size_t i = 0; i < rest_.size(); ++i) {
            const char c = rest_[i];
            if (c == '(') {
                if (++depth > 32) {
                    return false;
                }
            } else if (c == ')') {
                if (!--depth) {
                    content = rest_.substr(0, i);
                    rest_.remove_prefix(i + 1);
                    return true;
                }
            } else if (c == '\'') {
                /*
                 * Doubled apostrophes terminate one quoted span and start the next.
                 * Parentheses and comment markers in either span are ordinary data.
                 */
                i = rest_.find('\'', i + 1);
                if (i == rest_.npos) {
                    return false;
                }
            } else if (c == '/') {
                if (!rest_.substr(i).starts_with("/*")) {
                    return false;
                }
                i = rest_.find("*/", i + 2);
                if (i == rest_.npos) {
                    return false;
                }
                ++i;
            }
        }
        return false;
    }

    /**
     * @brief Checks whether all non-comment content was consumed.
     * @return True on clean end of input.
     */
    [[nodiscard]] bool Done() noexcept {
        return Space() && rest_.empty();
    }

    /**
     * @brief Measures parse progress without rescanning the borrowed text.
     * @return Number of unconsumed bytes.
     */
    [[nodiscard]] std::size_t Remaining() const noexcept {
        return rest_.size();
    }

private:

    /**
     * @brief Skips whitespace and C-style comments.
     * @return False on an unterminated comment or an earlier syntax error.
     */
    [[nodiscard]] bool Space() noexcept {
        while (valid_) {
            const auto pos = rest_.find_first_not_of(" \r\n\t");
            rest_.remove_prefix(std::min(pos, rest_.size()));
            if (!rest_.starts_with("/*")) {
                return true;
            }
            const auto end = rest_.find("*/", 2);
            if (end == rest_.npos) {
                valid_ = false;
                break;
            }
            rest_.remove_prefix(end + 2);
        }
        return false;
    }

    /**
     * @brief Unconsumed source and sticky scanner validity.
     */
    std::string_view rest_;
    bool             valid_ = true;
};
}

}

#endif
