/**
 * @file printf.cc
 * @brief Operand-driven formatted output, escape decoding and repeated format application.
 */

#include "user/format.h"

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"

namespace {

using XOS::MiniOS::Detail::FormatField;
using XOS::MiniOS::Detail::FormatOutput;

/**
 * @brief Decodes an escape after a backslash, including the distinct octal rules for %b.
 * @param cursor First byte following the backslash, advanced over a recognized sequence.
 * @param operand True for an escaped string operand.
 * @param stop Receives a request to stop the entire invocation.
 * @return One byte, possibly zero.
 */
char Escape(const char*& cursor, bool operand, bool& stop) noexcept {
    if (operand && *cursor == 'c') {
        stop = true;
        return '\0';
    }
    if (operand ? *cursor == '0' : *cursor >= '0' && *cursor <= '7') {
        cursor += operand;
        unsigned value = 0;
        for (unsigned i = 0; i < 3 && *cursor >= '0' && *cursor <= '7'; ++i) {
            value = value * 8 + (*cursor++ - '0');
        }
        return static_cast<char>(value);
    }
    constexpr char kLabels[] = "\\abfnrtv";
    constexpr char kCodes[]  = "\\\a\b\f\n\r\t\v";
    if (*cursor) {
        if (const char* position = strchr(kLabels, *cursor)) {
            ++cursor;
            return kCodes[position - kLabels];
        }
    }
    return '\\';
}

/**
 * @brief Expands a string operand without modifying argv, including on repeated references.
 */
bool String(FormatOutput& out, const FormatField& field, const char* text, bool& stop) noexcept {
    const auto  limit   = field.precision_ < 0 ? SIZE_MAX : static_cast<size_t>(field.precision_);
    const char* input   = text;
    size_t      size    = field.code_ == 'c' ? 1 : strnlen(text, limit);
    char*       decoded = nullptr;
    if (field.code_ == 'b' && size) {
        decoded = static_cast<char*>(malloc(size));
        if (!decoded) {
            return out.Fail(ENOMEM);
        }
        size = 0;
        while (*input && size < limit) {
            const char byte   = *input++;
            const char result = byte == '\\' ? Escape(input, true, stop) : byte;
            if (stop) {
                break;
            }
            decoded[size++] = result;
        }
        text = decoded;
    }
    const size_t width  = field.width_;
    const size_t spaces = width > size ? width - size : 0;
    const bool   ok     = (field.left_ || out.Pad(' ', spaces)) && out.Append(text, size) &&
                          (!field.left_ || stop || out.Pad(' ', spaces));
    free(decoded);
    return ok;
}

/**
 * @brief Converts a C integer constant or quoted character, reporting partial conversions.
 */
uint64_t Numeric(const char* text, bool sign, int& status) noexcept {
    if (!text) {
        return 0;
    }
    if (*text == '\'' || *text == '"') {
        return static_cast<unsigned char>(text[1]);
    }
    errno = 0;
    char*          end;
    const uint64_t value =
        sign ? static_cast<uint64_t>(strtoll(text, &end, 0)) : strtoull(text, &end, 0);
    if (errno || end == text || *end) {
        fprintf(stderr, "printf: invalid number '%s'\n", text);
        status = 1;
    }
    return value;
}

/**
 * @brief Reuses the format from the highest consumed argument until no operands remain.
 */
int Print(const char* format, int count, char** arguments) noexcept {
    int  status = 0;
    bool stop   = false;
    do {
        FormatOutput out{.stream_ = stdout};
        int          consumed = 0;
        const char*  cursor   = format;
        while (*cursor && !stop) {
            const char* begin = cursor;
            while (*cursor && *cursor != '%' && *cursor != '\\') {
                ++cursor;
            }
            if (!out.Append(begin, cursor - begin)) {
                return 1;
            }
            if (!*cursor) {
                break;
            }
            const char code = *cursor++;
            if (code == '\\' || *cursor == '%') {
                const char byte = code == '\\' ? Escape(cursor, false, stop) : *cursor++;
                if (!out.Append(&byte, 1)) {
                    return 1;
                }
                continue;
            }

            FormatField field;
            if (ParseUtilityField(cursor, field)) {
                fputs("printf: invalid conversion\n", stderr);
                return 1;
            }
            const int index = field.index_ ? field.index_ - 1 : consumed;
            if (index >= consumed) {
                consumed = index + 1;
            }
            const char* text = index < count ? arguments[index] : nullptr;
            if (strchr("bsc", field.code_)) {
                if (!String(out, field, text ? text : "", stop)) {
                    return 1;
                }
            } else {
                const bool sign = field.code_ == 'd' || field.code_ == 'i';
                if (!WriteUtilityInteger(out, field, Numeric(text, sign, status))) {
                    return 1;
                }
            }
        }
        if (!consumed || consumed >= count) {
            break;
        }
        count -= consumed;
        arguments += consumed;
    } while (!stop);

    return status;
}

}  // namespace

/**
 * @brief Returns nonzero on conversion failure or delayed output error.
 */
int UserMain(int argc, char** argv, char**) noexcept {
    int index = 1;
    if (index < argc && XOS::MiniOS::Detail::MatchesText(argv[index], "--")) {
        ++index;
    }
    if (index >= argc) {
        fputs("usage: printf FORMAT [ARGUMENT...]\n", stderr);
        return 1;
    }

    flockfile(stdout);
    const int status  = Print(argv[index], argc - index - 1, argv + index + 1);
    const int flushed = fflush(stdout);
    funlockfile(stdout);
    return flushed ? 1 : status;
}
