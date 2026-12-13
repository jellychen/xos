/**
 * @file string-check.cc
 * @brief Native SDK byte string checks shared by all eight user targets.
 */

#include "user/include/ctype.h"
#include "user/include/errno.h"
#include "user/include/signal.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/strings.h"
#include "user/include/unistd.h"

namespace {

/**
 * @brief Exercises both directions of overlap and binary search across zero bytes.
 * @return True when the bytes, guards and returned pointers all match.
 */
bool Binary() noexcept {
    unsigned char data[] = {0x81, 0, 2, 3, 0x81, 0, 4, 0xfe};
    unsigned char copy[10]{};
    if (memset(copy, 0x1ff, sizeof(copy)) != copy || memcpy(copy + 1, data, 8) != copy + 1 ||
        copy[0] != 255 || copy[9] != 255 || memcmp(data, copy + 1, 8) ||
        memcmp(data, data + 1, 1) <= 0 || memchr(data, 0x181, 8) != data || memchr(data, 0, 1) ||
        memmem(data, 8, data + 4, 3) != data + 4 || memmem(data, 8, data + 4, 2) != data ||
        memmem(data, 8, data, 0) != data || memmem(data, 1, data, 2)) {
        return false;
    }

    /*
     * Check the byte beyond the delimiter before reusing the same buffer.
     */
    copy[3] = 42;
    if (memccpy(copy + 1, data, 0, 8) != copy + 3 || copy[3] != 42 ||
        memccpy(copy, data, 0x42, 2) || copy[0] != 0x81 || copy[1] != 0) {
        return false;
    }
    char chars[] = "0123456789";
    return memmove(chars + 2, chars, 8) == chars + 2 && !memcmp(chars, "0101234567", 11) &&
           memmove(chars, chars + 2, 8) == chars && !memcmp(chars, "0123456767", 11) &&
           memmove(chars, chars, 10) == chars && memmove(chars, data, 0) == chars &&
           !memcmp(chars, "0123456767", 11);
}

/**
 * @brief Checks bounded fields, zero padding, truncation and result lengths.
 * @return True when all non-terminated inputs and output limits are respected.
 */
bool Copies() noexcept {
    const char field[] = {'a', 'b', 'c'};
    char       buffer[16]{};
    if (strnlen(field, 3) != 3 || strnlen(field, 0) || stpncpy(buffer, field, 3) != buffer + 3 ||
        memcmp(buffer, field, 3) || stpcpy(buffer, "xyz") != buffer + 3 || strlen(buffer) != 3) {
        return false;
    }
    memset(buffer, '!', sizeof(buffer));
    if (strncpy(buffer, "a", 4) != buffer || memcmp(buffer, "a\0\0\0!", 5) ||
        stpncpy(buffer, "bc", 4) != buffer + 2 || memcmp(buffer, "bc\0\0!", 5) ||
        strcpy(buffer, "ab") != buffer || strcat(buffer, "cd") != buffer ||
        strncat(buffer, field, 2) != buffer || strcmp(buffer, "abcdab")) {
        return false;
    }

    /*
     * A destination without a terminator inside the bound cannot be extended.
     */
    if (strlcat(buffer, "xy", 4) != 6 || strcmp(buffer, "abcdab") ||
        strlcpy(buffer, "wxyz", 0) != 4 || buffer[0] != 'a' || strlcpy(buffer, "wxyz", 3) != 4 ||
        memcmp(buffer, "wx\0d", 4) || strlcat(buffer, "yz", 4) != 4 ||
        memcmp(buffer, "wxy\0a", 5)) {
        return false;
    }
    return strxfrm(nullptr, "abc", 0) == 3 && strxfrm(buffer, "abc", 4) == 3 &&
           !strcmp(buffer, "abc") && strcoll("A", "a") < 0;
}

/**
 * @brief Tests unsigned byte order, delimiter changes and independent token cursors.
 * @return True on exact match, including the trailing NUL and empty searches.
 */
bool Searches() noexcept {
    const char value[] = "ababa";
    if (strcmp("\xff", "a") <= 0 || strncmp("abX", "abY", 2) || strncmp("abX", "abY", 3) >= 0 ||
        strcasecmp("AbC", "aBc") || strncasecmp("AbX", "aBy", 2) || strchr(value, 'a') != value ||
        strrchr(value, 'a') != value + 4 || strchr(value, 0) != value + 5 ||
        strrchr(value, 0) != value + 5 || strstr(value, "bab") != value + 1 ||
        strstr(value, "ababab") || strstr(value, "") != value || strspn(value, "ba") != 5 ||
        strcspn(value, "b") != 1 || strpbrk(value, "xb") != value + 1 || strpbrk(value, "") ||
        strspn("\xff!", "\xff") != 1) {
        return false;
    }

    char  left[] = ",,a,b:c", right[] = "d!e", simple[] = "  one two ";
    char* a = nullptr;
    char* b = nullptr;
    return strtok_r(left, ",", &a) == left + 2 && strtok_r(right, "!", &b) == right &&
           strtok_r(nullptr, ":", &a) == left + 4 && strtok_r(nullptr, "", &b) == right + 2 &&
           strtok_r(nullptr, ":", &a) == left + 6 && !strtok_r(nullptr, ":", &a) &&
           !strtok_r(nullptr, "", &b) && strtok(simple, " ") == simple + 2 &&
           !strcmp(simple + 2, "one") && strtok(nullptr, " ") == simple + 6 &&
           !strcmp(simple + 6, "two") && !strtok(nullptr, " ");
}

/**
 * @brief Checks exact capacity, error numbers and independent message buffers.
 * @return True if failed copies preserve the output and successful calls preserve errno.
 */
bool Messages() noexcept {
    char         message[64]{'!'};
    const char*  expected = strerror(ENOENT);
    const size_t length   = strlen(expected);
    if (!length || length >= sizeof(message) || strerror_r(ENOENT, message, length) != ERANGE ||
        message[0] != '!' || strerror_r(-1, message, sizeof(message)) != EINVAL ||
        message[0] != '!' || strerror_r(ENOENT, message, length + 1) || strcmp(expected, message) ||
        !strcmp(strerror(EBADF), message)) {
        return false;
    }
    return *strsignal(SIGTERM) && strcmp(strsignal(SIGTERM), strsignal(SIGINT)) &&
           *strsignal(SIGRTMIN) && *strsignal(-1) && errno == EBUSY;
}

/**
 * @brief Checks every byte and EOF against independent character sets.
 * @return True for exact C locale membership and case mappings.
 */
bool Characters() noexcept {
    for (int c = -1; c < 256; ++c) {
        const bool lower   = c >= 97 && c <= 122;
        const bool upper   = c >= 65 && c <= 90;
        const bool alpha   = lower || upper;
        const bool digit   = c >= 48 && c <= 57;
        const bool visible = c > 32 && c < 127;
        const bool space   = c == 32 || (c >= 9 && c <= 13);
        const bool hex     = digit || (lower && c <= 102) || (upper && c <= 70);
        if (!!isupper(c) != upper || !!islower(c) != lower || !!isalpha(c) != alpha ||
            !!isdigit(c) != digit || !!isxdigit(c) != hex || !!isalnum(c) != (alpha || digit) ||
            !!isblank(c) != (c == 32 || c == 9) || !!isspace(c) != space ||
            !!isgraph(c) != visible || !!isprint(c) != (visible || c == 32) ||
            !!ispunct(c) != (visible && !digit && !alpha) ||
            !!iscntrl(c) != ((c >= 0 && c < 32) || c == 127) ||
            tolower(c) != (upper ? c + 32 : c) || toupper(c) != (lower ? c - 32 : c)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Verifies radix, prefix and digit boundaries without consuming trailing bytes.
 * @return True when valid conversions leave errno intact.
 */
bool Radices() noexcept {
    const char alphabet[] = "0123456789abcdefghijklmnopqrstuvwxyz!";
    char*      end        = nullptr;
    for (int base = 2; base <= 36; ++base) {
        char text[]          = " +1??";
        text[3]              = alphabet[base - 1];
        text[4]              = alphabet[base];
        const unsigned value = 2 * base - 1;
        if (strtol(text, &end, base) != static_cast<long>(value) || end != text + 4 ||
            strtoull(text, &end, base) != value || end != text + 4) {
            return false;
        }
    }

    const char empty[]  = "  -";
    const char prefix[] = "0X!";
    const char binary[] = "0b11";
    const char octal[]  = "  +0779";
    return !strtol(empty, &end, 10) && end == empty && !strtoull(prefix, &end, 16) &&
           end == prefix + 1 && !strtoul(binary, &end, 0) && end == binary + 1 &&
           strtoll(octal, &end, 0) == 63 && end == octal + 6 &&
           strtoll("\t\n\r\v\f -0XAa", nullptr, 0) == -170 && atoi("-42!") == -42 &&
           atol("010") == 10 && atoll("+4294967296") == 4294967296LL && errno == EBUSY;
}

/**
 * @brief Checks the full unsigned range and saturation in both data models.
 * @return True when range errors preserve the correct end position.
 */
bool Boundaries() noexcept {
    const char* maxLong       = sizeof(long) == 4 ? "2147483647" : "9223372036854775807";
    const char* minLong       = sizeof(long) == 4 ? "-2147483648" : "-9223372036854775808";
    const char* above         = sizeof(long) == 4 ? "2147483648" : "9223372036854775808";
    const char* below         = sizeof(long) == 4 ? "-2147483649" : "-9223372036854775809";
    const char* aboveUnsigned = sizeof(long) == 4 ? "4294967296" : "18446744073709551616";
    if (strtol(maxLong, nullptr, 10) != __LONG_MAX__ ||
        strtol(minLong, nullptr, 10) != -__LONG_MAX__ - 1 || strtoul("-1", nullptr, 0) != ~0UL ||
        strtoll("-9223372036854775808", nullptr, 10) != -__LONG_LONG_MAX__ - 1 ||
        strtoull("18446744073709551615", nullptr, 10) != ~0ULL ||
        strtoull("-18446744073709551615", nullptr, 10) != 1 || errno != EBUSY) {
        return false;
    }

    constexpr int invalid[] = {-1, 1, 37};
    for (int base : invalid) {
        errno = 0;
        if (strtol("1", nullptr, base) || errno != EINVAL) {
            return false;
        }
    }

    errno = 0;
    if (strtol(above, nullptr, 10) != __LONG_MAX__ || errno != ERANGE) {
        return false;
    }
    errno = 0;
    if (strtol(below, nullptr, 10) != -__LONG_MAX__ - 1 || errno != ERANGE) {
        return false;
    }
    errno = 0;
    if (strtoul(aboveUnsigned, nullptr, 10) != ~0UL || errno != ERANGE) {
        return false;
    }

    char*      end     = nullptr;
    const char large[] = "-184467440737095516160000!";
    errno              = 0;
    if (strtoull(large, &end, 10) != ~0ULL || end != large + sizeof(large) - 2 || errno != ERANGE) {
        return false;
    }
    errno = 0;
    if (strtoll("0x8000000000000000", nullptr, 0) != __LONG_LONG_MAX__ || errno != ERANGE) {
        return false;
    }
    errno = EBUSY;
    return true;
}

}  // namespace

/**
 * @brief Reports a failed interface family through the process exit status.
 */
extern "C" [[noreturn]] void _start() noexcept {
    errno = EBUSY;
    for (unsigned round = 0; round < 32; ++round) {
        if (!Characters() || !Radices() || !Boundaries()) {
            _exit(5);
        }
        if (!Binary()) {
            _exit(1);
        }
        if (!Copies()) {
            _exit(2);
        }
        if (!Searches() || !Messages() || errno != EBUSY) {
            _exit(3);
        }
    }
    /*
     * All native targets now own heap-backed duplicates independent of the literals.
     */
    char* full = strdup("native");
    char* part = strndup("bounded", 3);
    if (!full || !part || strcmp(full, "native") || strcmp(part, "bou")) {
        _exit(4);
    }
    free(part);
    free(full);
    _exit(0);
}
