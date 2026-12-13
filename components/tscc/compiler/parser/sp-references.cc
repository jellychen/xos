/**
 * @file sp-references.cc
 * @brief Triple-slash reference diagnostics.
 */

#include "sp-parser.h"
#include "../compiler-strings.h"
#include "../lexical/lex-cursor.h"

namespace XOS::TSCC {

/**
 * @brief Validate quoted reference attributes in leading trivia without allocating strings.
 */
void Parser::References() {
    const auto leading = source_.substr(0, tokens_.front().byte_);
    if (leading.find(Strings::kTripleSlash) == View::npos) {
        return;
    }
    Detail::Cursor cursor(leading);
    size_t         position = 0;
    auto           offset   = [&](size_t byte) {
        while (cursor.offset_ < byte) {
            size_t width = 0;
            position += cursor.Scalar(width) > 0xffff ? 2 : 1;
            cursor.offset_ += width;
        }
        return position;
    };
    for (size_t begin = 0; begin < leading.size();) {
        auto end = leading.find_first_of(Strings::kRefLines, begin);
        if (end == View::npos) {
            end = leading.size();
        }
        const auto first =
            leading.substr(begin, end - begin).find_first_not_of(Strings::kRefWhitespace);
        const auto start = begin + first;
        begin            = end + 1;
        if (first == View::npos || !leading.substr(start).starts_with(Strings::kTripleSlash)) {
            continue;
        }
        auto       line = leading.substr(start + 3, end - start - 3);
        const auto tag  = line.find_first_not_of(Strings::kRefWhitespace);
        if (tag == View::npos || !line.substr(tag).starts_with(Strings::kReference)) {
            continue;
        }
        line.remove_prefix(tag + Strings::kReference.size());
        bool valid = false;
        bool types = false;
        View mode;
        while (!line.empty()) {
            const auto key = line.find_first_not_of(Strings::kRefWhitespace);
            const auto eq  = line.find('=');
            if (key == View::npos || eq == View::npos || key >= eq) {
                break;
            }
            auto name        = line.substr(key, eq - key);
            name             = name.substr(0, name.find_last_not_of(Strings::kRefWhitespace) + 1);
            const auto quote = line.find_first_not_of(Strings::kRefWhitespace, eq + 1);
            if (quote == View::npos || (line[quote] != '"' && line[quote] != '\'')) {
                break;
            }
            const auto close = line.find(line[quote], quote + 1);
            if (close == View::npos) {
                break;
            }
            types |= name == Strings::kRefTypes;
            valid |= types || name == Strings::kRefPath || name == Strings::kRefLib ||
                     name == Strings::kRefDefault;
            if (name == Strings::kRefResolution) {
                mode = line.substr(quote + 1, close - quote - 1);
            }
            line.remove_prefix(close + 1);
        }
        if (!valid) {
            errors_.push_back({1084, offset(start), offset(end), start});
        } else if (
            types && mode.data() && mode != Strings::kRefImport && mode != Strings::kRefRequire) {
            const auto byte = static_cast<size_t>(mode.data() - source_.data());
            errors_.push_back({1453, offset(byte), offset(byte + mode.size()), byte});
        }
    }
}

}
