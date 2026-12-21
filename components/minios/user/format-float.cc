/**
 * @file format-float.cc
 * @brief Integer-only binary64 formatting with exact digits and nearest-even rounding.
 */

#include "user/format.h"

#include "user/include/string.h"

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Significant digits and radix point, before padding to a specified precision.
 */
struct Number {
    /**
     * @brief Binary64 has at most 768 significant decimal digits after exact expansion.
     */
    char digits_[784];

    /**
     * @brief Significant bytes stored, including the leading digit.
     */
    int length_;

    /**
     * @brief Exponent of the first stored digit in decimal or binary notation.
     */
    int exponent_;
};

/**
 * @brief Scales a little-endian integer by at most 256 and adds one byte.
 * @details Seven decimal digits per limb keep every intermediate within uint32_t.
 */
void Multiply(uint32_t* parts, unsigned& size, unsigned factor, unsigned carry = 0) noexcept {
    for (unsigned i = 0; i < size; ++i) {
        const uint32_t value = parts[i] * factor + carry;
        parts[i]             = value % 10000000;
        carry                = value / 10000000;
    }
    if (carry) {
        parts[size++] = carry;
    }
}

/**
 * @brief Converts the integer significand times a power of two without intermediate rounding.
 */
void Expand(Number& number, uint64_t bits, int power) noexcept {
    if (!bits) {
        number.digits_[0] = '0';
        number.length_    = 1;
        number.exponent_  = 0;
        return;
    }
    while (power < 0 && !(bits & 1)) {
        bits >>= 1;
        ++power;
    }
    uint32_t parts[112];
    unsigned size = 0;
    for (int i = 0; i < 8; ++i) {
        Multiply(parts, size, 256, static_cast<unsigned>(bits >> 56));
        bits <<= 8;
    }
    const int shift = power < 0 ? power : 0;
    while (power >= 8) {
        Multiply(parts, size, 256);
        power -= 8;
    }
    while (power <= -3) {
        Multiply(parts, size, 125);
        power += 3;
    }
    if (power) {
        const unsigned factor = power < 0 ? (power == -1 ? 5 : 25) : (1u << power);
        Multiply(parts, size, factor);
    }

    int offset = 0;
    while (size) {
        unsigned part = parts[--size];
        for (int i = 6; i >= 0; --i) {
            number.digits_[offset + i] = static_cast<char>('0' + part % 10);
            part /= 10;
        }
        offset += 7;
    }
    int first = 0;
    while (number.digits_[first] == '0') {
        ++first;
    }
    number.length_   = offset - first;
    number.exponent_ = number.length_ - 1 + shift;
    if (first) {
        memmove(number.digits_, number.digits_ + first, number.length_);
    }
}

/**
 * @brief Rounds once at the requested significant digit, including carry across a power of ten.
 */
void Round(Number& number, int64_t keep) noexcept {
    if (keep >= number.length_) {
        return;
    }
    bool up = false;
    if (keep >= 0) {
        const char next = number.digits_[keep];
        up              = next > '5';
        if (next == '5') {
            up = keep && ((number.digits_[keep - 1] - '0') & 1);
            for (int index = static_cast<int>(keep) + 1; !up && index < number.length_; ++index) {
                up = number.digits_[index] != '0';
            }
        }
    }
    if (keep <= 0) {
        number.digits_[0] = up ? '1' : '0';
        number.exponent_  = up ? number.exponent_ + 1 : 0;
        number.length_    = 1;
        return;
    }
    number.length_ = static_cast<int>(keep);
    if (up) {
        for (int i = number.length_ - 1; i >= 0; --i) {
            if (number.digits_[i] != '9') {
                ++number.digits_[i];
                return;
            }
            number.digits_[i] = '0';
        }
        number.digits_[0] = '1';
        number.length_    = 1;
        ++number.exponent_;
    }
}

/**
 * @brief Retains a leading hexadecimal digit and rounds discarded nibbles directly.
 */
void Hexadecimal(Number& number, uint64_t bits, int power, bool upper, int precision) noexcept {
    const int      places  = precision < 0 || precision > 13 ? 13 : precision;
    const unsigned discard = (13 - places) * 4;
    /*
     * Normalize even subnormal inputs. Limited precision then retains the leading bit
     * instead of consuming the requested places with zeros before the first one.
     */
    while (bits && !(bits & (uint64_t{1} << 52))) {
        bits <<= 1;
        --power;
    }
    number.exponent_ = bits ? power : 0;
    if (discard) {
        const uint64_t half = uint64_t{1} << (discard - 1);
        const uint64_t tail = bits & ((half << 1) - 1);
        bits >>= discard;
        if (tail > half || (tail == half && (bits & 1))) {
            ++bits;
        }
    }
    const char* alphabet = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    for (int i = places; i >= 0; --i) {
        number.digits_[i] = alphabet[bits & 15];
        bits >>= 4;
    }
    number.length_ = places + 1;
}

/**
 * @brief Writes a signed exponent with at least two decimal digits or one hexadecimal-style digit.
 */
size_t Exponent(char* text, int value, bool hex, bool upper) noexcept {
    text[0]                = hex ? (upper ? 'P' : 'p') : (upper ? 'E' : 'e');
    text[1]                = value < 0 ? '-' : '+';
    unsigned     magnitude = value < 0 ? -value : value;
    const size_t digits    = magnitude >= 1000         ? 4
                             : magnitude >= 100        ? 3
                             : magnitude >= 10 || !hex ? 2
                                                       : 1;
    for (size_t i = digits; i; --i) {
        text[i + 1] = static_cast<char>('0' + magnitude % 10);
        magnitude /= 10;
    }
    return digits + 2;
}

/**
 * @brief Splits padding, prefix, significant digits and exponent without a precision-sized buffer.
 */
bool Emit(
    FormatOutput&      out,
    const FormatField& field,
    const Number&      number,
    char               sign,
    bool               exponential,
    bool               hex,
    bool               special,
    size_t             places) noexcept {
    const bool   upper = field.code_ < 'a';
    char         suffix[6];
    const size_t tail   = exponential ? Exponent(suffix, number.exponent_, hex, upper) : 0;
    const int    point  = exponential ? 1 : number.exponent_ + 1;
    const size_t whole  = point > 0 ? point : 1;
    const size_t stored = number.length_;
    const bool   dot    = !special && (places || field.alternate_);
    const size_t needed = (sign != 0) + 2 * hex + whole + dot + places + tail;
    const size_t width  = field.width_;
    const size_t gap    = width > needed ? width - needed : 0;
    const bool   zeros  = !special && field.zero_ && !field.left_;
    if (!out.Reserve(needed + gap) || (!field.left_ && !zeros && !out.Pad(' ', gap)) ||
        (sign && !out.Append(&sign, 1)) || (hex && !out.Append(upper ? "0X" : "0x", 2)) ||
        (zeros && !out.Pad('0', gap))) {
        return false;
    }
    const size_t integral = point <= 0 ? 0 : whole < stored ? whole : stored;
    if (!out.Append(number.digits_, integral) || !out.Pad('0', whole - integral) ||
        (dot && !out.Append(".", 1))) {
        return false;
    }
    const size_t leading   = point < 0 ? static_cast<size_t>(-point) : 0;
    const size_t skipped   = leading < places ? leading : places;
    const size_t left      = places - skipped;
    const size_t available = stored - integral;
    const size_t fraction  = left < available ? left : available;
    return out.Pad('0', skipped) && out.Append(number.digits_ + integral, fraction) &&
           out.Pad('0', left - fraction) && out.Append(suffix, tail) &&
           (!field.left_ || out.Pad(' ', gap));
}

}  // namespace

bool FormatFloat(FormatOutput& out, const FormatField& field, uint64_t bits) noexcept {
    const char     sign    = (bits >> 63) ? '-' : field.sign_;
    const int      biased  = static_cast<int>((bits >> 52) & 2047);
    const bool     upper   = field.code_ < 'a';
    const char     code    = static_cast<char>(field.code_ | 32);
    const uint64_t leading = uint64_t{1} << 52;
    bits &= leading - 1;
    Number number;
    if (biased == 2047) {
        const char* text = bits ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf");
        memcpy(number.digits_, text, 3);
        number.length_   = 3;
        number.exponent_ = 2;
        return Emit(out, field, number, sign, false, false, true, 0);
    }

    if (biased) {
        bits |= leading;
    }
    const int  power       = biased ? biased - 1023 : -1022;
    const bool hex         = code == 'a';
    bool       exponential = code == 'e' || hex;
    int        precision   = field.precision_ < 0 ? 6 : field.precision_;
    if (hex) {
        Hexadecimal(number, bits, power, upper, field.precision_);
    } else {
        Expand(number, bits, power - 52);
        if (code == 'g' && !precision) {
            precision = 1;
        }
        const int offset = code == 'g' ? 0 : exponential ? 1 : number.exponent_ + 1;
        Round(number, static_cast<int64_t>(precision) + offset);
    }
    while (number.length_ > 1 && number.digits_[number.length_ - 1] == '0') {
        --number.length_;
    }
    size_t places = precision;
    if (code == 'g') {
        exponential           = number.exponent_ < -4 || number.exponent_ >= precision;
        const int point       = exponential ? 1 : number.exponent_ + 1;
        const int significant = field.alternate_ ? precision : number.length_;
        places                = significant > point
                                    ? static_cast<size_t>(static_cast<int64_t>(significant) - point)
                                    : 0;
    } else if (hex && field.precision_ < 0) {
        places = number.length_ - 1;
    }

    return Emit(out, field, number, sign, exponential, hex, false, places);
}

}  // namespace XOS::MiniOS::Detail
