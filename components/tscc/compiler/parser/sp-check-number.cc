/**
 * @file sp-check-number.cc
 * @brief Numeric literal diagnostics.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Validate the separator boundaries of each digit group without copying text.
 * @param token Source range and spelling of the numeric token.
 */
void Parser::CheckNumber(const Token& token) {
    const auto text   = token.text_;
    const char second = text.size() > 1 ? text[1] : 0;
    const bool hex    = text[0] == '0' && (second == 'x' || second == 'X');
    const bool base   = hex || (text[0] == '0' &&
                                (second == 'o' || second == 'O' || second == 'b' || second == 'B'));
    if (base && (text.size() == 2 || (text.size() == 3 && text.back() == 'n'))) {
        const int code = hex ? 1125 : (second == 'b' || second == 'B') ? 1177 : 1178;
        errors_.push_back({code, token.start_ + 2, token.start_ + 2, token.byte_ + 2});
    }
    if (text[0] == '0' && second >= '0' && second <= '9') {
        bool octal = true;
        for (const auto c : text) {
            octal &= c >= '0' && c <= '7';
        }
        const bool negative = octal && index_ >= 1 && tokens_[index_ - 1].kind_ == K::MINUS_TOKEN;
        errors_.push_back(
            {octal ? 1121 : 1489,
             negative ? tokens_[index_ - 1].start_ : token.start_,
             token.end_,
             negative ? tokens_[index_ - 1].byte_ : token.byte_});
    }
    auto digit = [hex](char c) {
        return (c >= '0' && c <= '9') ||
               (hex && ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')));
    };
    bool digits   = false;
    bool exponent = false;
    for (size_t i = base ? 2 : 0; i < text.size(); ++i) {
        if (text[i] == '_') {
            const bool adjacent = digits && i && text[i - 1] == '_';
            if (!digits || adjacent || (text[0] == '0' && i == 1) || i + 1 == text.size() ||
                (!digit(text[i + 1]) && text[i + 1] != '_')) {
                errors_.push_back(
                    {adjacent ? 6189 : 6188,
                     token.start_ + i,
                     token.start_ + i + 1,
                     token.byte_ + i});
            }
        } else {
            digits = digit(text[i]);
            if (!base && (text[i] == 'e' || text[i] == 'E')) {
                exponent = true;
            }
        }
    }
    if ((!exponent || digits) && !(text[0] == '0' && second >= '0' && second <= '9') &&
        Peek(1).kind_ >= K::IDENTIFIER && token.end_ == Peek(1).start_ &&
        !Peek(1).text_.starts_with('\\') &&
        !(jsx_ && index_ && tokens_[index_ - 1].kind_ == K::GREATER_THAN_TOKEN)) {
        errors_.push_back({1351, Peek(1).start_, Peek(1).end_, Peek(1).byte_});
    }
    if (!base && text.back() == 'n' && (exponent || text.find('.') != text.npos)) {
        if (exponent && text.size() > 1 && !digit(text[text.size() - 2])) {
            errors_.push_back(
                {1124, token.end_ - 1, token.end_ - 1, token.byte_ + text.size() - 1});
        }
        errors_.push_back({exponent ? 1352 : 1353, token.start_, token.end_, token.byte_});
    } else if (exponent && !digits) {
        errors_.push_back({1124, token.end_, token.end_, token.byte_ + text.size()});
    }
}

}
