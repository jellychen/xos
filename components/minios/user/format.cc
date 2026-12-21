/**
 * @file format.cc
 * @brief Shared format grammar, typed variadic arguments and byte-oriented conversions.
 */

#include "user/format.h"

#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/string.h"
#if defined(__x86_64__) && !defined(__SSE__) && !__STDC_HOSTED__
#include "arch/x64/format-arguments.h"
#endif

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Actual argument type after default promotions.
 */
enum class Kind : unsigned char {
    NONE,
    INT,
    UINT,
    LONG,
    ULONG,
    LLONG,
    ULLONG,
    STRING,
    WIDE,
    POINTER,
    DOUBLE,
    EXTENDED,
    COUNT_CHAR,
    COUNT_SHORT,
    COUNT_INT,
    COUNT_LONG,
    COUNT_LLONG
};

/**
 * @brief Stored representation of a numbered or sequential operand.
 */
union Operand {
    /**
     * @brief Sign-extended integers, unsigned magnitudes or raw floating bits.
     */
    uint64_t bits_;

    /**
     * @brief Borrowed character input including any terminator.
     */
    const char* text_;

    /**
     * @brief Borrowed wide input in the C locale.
     */
    const wchar_t* wide_;

    /**
     * @brief Object address or caller-owned count output.
     */
    void* pointer_;
};

/**
 * @brief Reads one typed value. Each argument is consumed at most once.
 */
Operand Fetch(va_list& list, Kind kind) noexcept {
    Operand value{};
    switch (kind) {
    case Kind::INT:         value.bits_ = va_arg(list, int); break;
    case Kind::UINT:        value.bits_ = va_arg(list, unsigned); break;
    case Kind::LONG:        value.bits_ = va_arg(list, long); break;
    case Kind::ULONG:       value.bits_ = va_arg(list, unsigned long); break;
    case Kind::LLONG:       value.bits_ = va_arg(list, long long); break;
    case Kind::ULLONG:      value.bits_ = va_arg(list, unsigned long long); break;
    case Kind::STRING:      value.text_ = va_arg(list, const char*); break;
    case Kind::WIDE:        value.wide_ = va_arg(list, const wchar_t*); break;
    case Kind::POINTER:     value.pointer_ = va_arg(list, void*); break;
    case Kind::COUNT_CHAR:  value.pointer_ = va_arg(list, signed char*); break;
    case Kind::COUNT_SHORT: value.pointer_ = va_arg(list, short*); break;
    case Kind::COUNT_INT:   value.pointer_ = va_arg(list, int*); break;
    case Kind::COUNT_LONG:  value.pointer_ = va_arg(list, long*); break;
    case Kind::COUNT_LLONG: value.pointer_ = va_arg(list, long long*); break;
    case Kind::DOUBLE:
#if defined(__x86_64__) && !defined(__SSE__) && !__STDC_HOSTED__
        value.bits_ = ReadBinary64(list);
#else
        value.bits_ = __builtin_bit_cast(uint64_t, va_arg(list, double));
#endif
        break;
    case Kind::EXTENDED:
#if __LDBL_MANT_DIG__ == 53
        value.bits_ = __builtin_bit_cast(uint64_t, va_arg(list, long double));
#endif
        break;
    case Kind::NONE: break;
    }
    return value;
}

/**
 * @brief Maps the ABI's fundamental signed type to its promoted integer or count form.
 */
template <typename T>
constexpr Kind IntegerKind(bool count, bool sign) noexcept {
    if constexpr (__is_same(T, long long)) {
        return count ? Kind::COUNT_LLONG : sign ? Kind::LLONG : Kind::ULLONG;
    } else if constexpr (__is_same(T, long)) {
        return count ? Kind::COUNT_LONG : sign ? Kind::LONG : Kind::ULONG;
    }
    return count ? Kind::COUNT_INT : sign ? Kind::INT : Kind::UINT;
}

/**
 * @brief Resolves the promoted input or exact %n pointer for a conversion.
 */
Kind ArgumentKind(const FormatField& field) noexcept {
    const char code = field.code_;
    if (code == 'c') {
        return field.length_ == 'l' && __is_same(__WINT_TYPE__, unsigned) ? Kind::UINT : Kind::INT;
    }
    if (code == 's') {
        return field.length_ == 'l' ? Kind::WIDE : Kind::STRING;
    }
    if (code == 'p') {
        return Kind::POINTER;
    }
    if (strchr("aAeEfFgG", code)) {
        return field.length_ == 'L' ? Kind::EXTENDED : Kind::DOUBLE;
    }
    const bool count = code == 'n';
    const bool sign  = code == 'i' || code == 'd';
    switch (field.length_) {
    case 'H': return count ? Kind::COUNT_CHAR : Kind::INT;
    case 'h': return count ? Kind::COUNT_SHORT : Kind::INT;
    case 'l': return IntegerKind<long>(count, sign);
    case 'Q': return IntegerKind<long long>(count, sign);
    case 'j': return IntegerKind<intmax_t>(count, sign);
    case 'z':
    case 't': return IntegerKind<ptrdiff_t>(count, sign);
    default:  return IntegerKind<int>(count, sign);
    }
}

/**
 * @brief Consumes decimal digits without wrapping the representable length.
 */
int Decimal(const char*& cursor) noexcept {
    int value = 0;
    while (*cursor >= '0' && *cursor <= '9') {
        const int digit = *cursor++ - '0';
        if (value > (INT_MAX - digit) / 10) {
            return -1;
        }
        value = value * 10 + digit;
    }
    return value;
}

/**
 * @brief Recognizes a numbered argument while leaving ordinary field widths intact.
 */
int Index(const char*& cursor) noexcept {
    const char* next   = cursor;
    const int   number = Decimal(next);
    if (*next != '$') {
        return 0;
    }
    cursor = next + 1;
    return number > 0 && number <= NL_ARGMAX ? number : -1;
}

/**
 * @brief Decodes a field without touching the variable arguments.
 * @return Zero on success or a positive error code.
 */
int Parse(const char*& cursor, FormatField& field, bool utility = false) noexcept {
    field.index_ = Index(cursor);
    if (field.index_ < 0) {
        return EINVAL;
    }
    for (; *cursor; ++cursor) {
        if (*cursor == '-') {
            field.left_ = true;
        } else if (*cursor == '+') {
            field.sign_ = '+';
        } else if (*cursor == ' ') {
            if (!field.sign_) {
                field.sign_ = ' ';
            }
        } else if (*cursor == '#') {
            field.alternate_ = true;
        } else if (*cursor == '0') {
            field.zero_ = true;
        } else if (*cursor != '\'') {
            break;
        }
    }
    if (*cursor == '*') {
        ++cursor;
        field.width_index_ = Index(cursor);
        if (field.width_index_ < 0) {
            return EINVAL;
        }
    } else if ((field.width_ = Decimal(cursor)) < 0) {
        return EOVERFLOW;
    }
    if (*cursor == '.') {
        ++cursor;
        if (*cursor == '*') {
            ++cursor;
            field.precision_index_ = Index(cursor);
            if (field.precision_index_ < 0) {
                return EINVAL;
            }
        } else if ((field.precision_ = Decimal(cursor)) < 0) {
            return EOVERFLOW;
        }
    }
    if (*cursor && strchr("hljztL", *cursor)) {
        field.length_ = *cursor++;
        if ((field.length_ == 'h' || field.length_ == 'l') && field.length_ == *cursor) {
            field.length_ = *cursor++ == 'h' ? 'H' : 'Q';
        }
    }
    if (!*cursor || !strchr(utility ? "diuoxXcsb" : "diuoxXcspnaAeEfFgG", *cursor)) {
        return EINVAL;
    }
    field.code_ = *cursor++;
    if (field.length_) {
        if (strchr("aAeEfFgG", field.code_)) {
            if (field.length_ != 'l' && field.length_ != 'L') {
                return EINVAL;
            }
#if __LDBL_MANT_DIG__ != 53
            if (field.length_ == 'L') {
                return ENOTSUP;
            }
#endif
        } else if (
            field.length_ == 'L' || field.code_ == 'p' ||
            (field.length_ != 'l' && (field.code_ == 's' || field.code_ == 'c'))) {
            return EINVAL;
        }
    }
    return 0;
}

/**
 * @brief Builds a positional argument map only when a dollar occurs in the format.
 */
int Collect(const char* format, va_list& list, Operand* values) noexcept {
    Kind       types[NL_ARGMAX]{};
    bool       sequential = false;
    int        maximum    = 0;
    const auto add        = [&](int index, Kind type) {
        if (!index) {
            sequential = true;
            return true;
        }
        auto& previous = types[index - 1];
        if (previous != Kind::NONE && previous != type) {
            return false;
        }
        previous = type;
        if (index > maximum) {
            maximum = index;
        }
        return true;
    };
    while ((format = strchr(format, '%'))) {
        ++format;
        if (*format == '%') {
            ++format;
            continue;
        }
        FormatField field;
        if (int error = Parse(format, field)) {
            return error;
        }
        if ((field.width_index_ >= 0 && !add(field.width_index_, Kind::INT)) ||
            (field.precision_index_ >= 0 && !add(field.precision_index_, Kind::INT)) ||
            !add(field.index_, ArgumentKind(field))) {
            return EINVAL;
        }
    }
    if (maximum && sequential) {
        return EINVAL;
    }
    for (int i = 0; i < maximum; ++i) {
        if (types[i] == Kind::NONE) {
            return EINVAL;
        }
    }
    for (int i = 0; i < maximum; ++i) {
        values[i] = Fetch(list, types[i]);
    }
    return 0;
}

/**
 * @brief Divides by ten using two 32-bit halves, including on targets without a division ABI.
 */
unsigned PopDigit(uint64_t& value) noexcept {
    const uint32_t high   = value >> 32;
    const uint32_t low    = static_cast<uint32_t>(value);
    const uint32_t carry  = high % 10;
    const uint32_t middle = (carry << 16) | (low >> 16);
    const uint32_t last   = (middle % 10 << 16) | (low & 65535);
    value = (static_cast<uint64_t>(high / 10) << 32) | (middle / 10 << 16) | (last / 10);
    return last % 10;
}

/**
 * @brief Handles signs, alternate prefixes, precision zeros and field justification.
 */
bool Integer(FormatOutput& out, const FormatField& field, uint64_t value) noexcept {
    const char code = field.code_;
    const bool sign = code == 'i' || code == 'd';
    char       prefix[2];
    size_t     head = 0;
    if (field.length_ == 'h') {
        value = sign ? static_cast<short>(value) : static_cast<unsigned short>(value);
    } else if (field.length_ == 'H') {
        value = sign ? static_cast<signed char>(value) : static_cast<unsigned char>(value);
    }

    const bool octal = code == 'o';
    const bool hex   = code == 'x' || code == 'X' || code == 'p';
    if (sign && static_cast<int64_t>(value) < 0) {
        prefix[head++] = '-';
        value          = 0 - value;
    } else if (sign && field.sign_) {
        prefix[head++] = field.sign_;
    } else if (code == 'p' || (field.alternate_ && hex && value)) {
        prefix[head++] = '0';
        prefix[head++] = code == 'X' ? 'X' : 'x';
    }

    char  storage[24];
    char* end   = storage + sizeof(storage);
    char* begin = end;
    if (value || field.precision_ != 0 || code == 'p') {
        const char* alphabet = code == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
        do {
            if (hex || octal) {
                *--begin = alphabet[value & (hex ? 15 : 7)];
                value >>= hex ? 4 : 3;
            } else {
                *--begin = static_cast<char>('0' + PopDigit(value));
            }
        } while (value);
    }

    const int length = static_cast<int>(end - begin);
    size_t    zeros  = field.precision_ > length ? field.precision_ - length : 0;
    if (octal && field.alternate_ && !zeros && (begin == end || *begin != '0')) {
        ++zeros;
    }
    const size_t used   = head + length + zeros;
    const size_t width  = field.width_;
    size_t       spaces = width > used ? width - used : 0;
    if (field.zero_ && !field.left_ && field.precision_ < 0) {
        zeros += spaces;
        spaces = 0;
    }
    return out.Reserve(used + spaces) && (field.left_ || out.Pad(' ', spaces)) &&
           out.Append(prefix, head) && out.Pad('0', zeros) && out.Append(begin, length) &&
           (!field.left_ || out.Pad(' ', spaces));
}

/**
 * @brief Converts narrow text or the single-byte C locale subset of wide characters.
 */
bool Text(FormatOutput& out, const FormatField& field, Operand value) noexcept {
    const bool   wide   = field.length_ == 'l';
    const bool   single = field.code_ == 'c';
    const size_t limit  = field.precision_ < 0 ? SIZE_MAX : static_cast<size_t>(field.precision_);
    size_t       length = 1;
    char         byte;
    const char*  text = &byte;
    if (single) {
        if (wide && value.bits_ > 127) {
            return out.Fail(EILSEQ);
        }
        byte = static_cast<char>(value.bits_);
    } else if (wide) {
        length = 0;
        while (length < limit && value.wide_[length]) {
            if (static_cast<uint32_t>(value.wide_[length]) > 127) {
                return out.Fail(EILSEQ);
            }
            ++length;
        }
    } else {
        text   = value.text_;
        length = strnlen(text, limit);
    }
    const size_t width  = field.width_;
    const size_t spaces = width > length ? width - length : 0;
    if (!out.Reserve(spaces + length) || (!field.left_ && !out.Pad(' ', spaces))) {
        return false;
    }
    if (wide && !single) {
        for (size_t i = 0; i < length; ++i) {
            byte = static_cast<char>(value.wide_[i]);
            if (!out.Append(&byte, 1)) {
                return false;
            }
        }
    } else if (!out.Append(text, length)) {
        return false;
    }
    return !field.left_ || out.Pad(' ', spaces);
}

/**
 * @brief Stores the logical byte count even when a destination has truncated it.
 */
void StoreCount(Kind kind, void* pointer, int count) noexcept {
    switch (kind) {
    case Kind::COUNT_CHAR:
        *static_cast<signed char*>(pointer) = static_cast<signed char>(count);
        break;
    case Kind::COUNT_SHORT: *static_cast<short*>(pointer) = static_cast<short>(count); break;
    case Kind::COUNT_LONG:  *static_cast<long*>(pointer) = count; break;
    case Kind::COUNT_LLONG: *static_cast<long long*>(pointer) = count; break;
    default:                *static_cast<int*>(pointer) = count; break;
    }
}

/**
 * @brief Walks the format once for sequential arguments, or uses the typed positional table.
 */
bool Render(FormatOutput& out, const char* cursor, va_list& list, const Operand* values) noexcept {
    const auto get = [&](int index, Kind type) {
        return index ? values[index - 1] : Fetch(list, type);
    };
    while (*cursor) {
        const char* begin = cursor;
        while (*cursor && *cursor != '%') {
            ++cursor;
        }
        if (!out.Append(begin, cursor - begin)) {
            return false;
        }
        if (!*cursor) {
            break;
        }
        ++cursor;
        if (*cursor == '%') {
            if (!out.Append(cursor++, 1)) {
                return false;
            }
            continue;
        }
        FormatField field;
        if (const int error = Parse(cursor, field)) {
            return out.Fail(error);
        }
        if (field.width_index_ >= 0) {
            const int width = static_cast<int>(get(field.width_index_, Kind::INT).bits_);
            if (width == INT_MIN) {
                return out.Fail(EOVERFLOW);
            }
            field.left_ |= width < 0;
            field.width_ = width < 0 ? -width : width;
        }
        if (field.precision_index_ >= 0) {
            field.precision_ = static_cast<int>(get(field.precision_index_, Kind::INT).bits_);
        }
        const Kind kind  = ArgumentKind(field);
        const auto value = get(field.index_, kind);
        if (field.code_ == 'n') {
            StoreCount(kind, value.pointer_, out.count_);
        } else if (field.code_ == 's' || field.code_ == 'c') {
            if (!Text(out, field, value)) {
                return false;
            }
        } else if (kind == Kind::DOUBLE || kind == Kind::EXTENDED) {
            if (!FormatFloat(out, field, value.bits_)) {
                return false;
            }
        } else if (!Integer(
                       out,
                       field,
                       kind == Kind::POINTER ? reinterpret_cast<uintptr_t>(value.pointer_)
                                             : value.bits_)) {
            return false;
        }
    }

    return true;
}

}  // namespace

int ParseUtilityField(const char*& cursor, FormatField& field) noexcept {
    const int error = Parse(cursor, field, true);
    if (field.length_ || field.width_index_ >= 0 || field.precision_index_ >= 0) {
        return EINVAL;
    }
    return error;
}

bool WriteUtilityInteger(FormatOutput& out, const FormatField& field, uint64_t value) noexcept {
    return Integer(out, field, value);
}

int RenderFormat(FormatOutput& out, const char* format, va_list arguments) noexcept {
    va_list list;
    va_copy(list, arguments);
    Operand    values[NL_ARGMAX];
    const int  error   = strchr(format, '$') ? Collect(format, list, values) : 0;
    const bool success = error ? out.Fail(error) : Render(out, format, list, values);
    va_end(list);
    return success ? out.count_ : -1;
}

}  // namespace XOS::MiniOS::Detail
