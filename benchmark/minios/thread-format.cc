/**
 * @file thread-format.cc
 * @brief Checks formatted output across native argument ABIs and concurrent stream users.
 */

#include "user/include/errno.h"
#include "user/include/inttypes.h"
#include "user/include/limits.h"
#include "user/include/pthread.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

namespace {

/**
 * @brief Checks both the reported length and each stored byte against a known answer.
 */
void Expect(int error, const char* expected, const char* format, ...) noexcept {
    char    text[160];
    va_list list;
    va_start(list, format);
    const int result = vsnprintf(text, sizeof(text), format, list);
    va_end(list);
    if (result != static_cast<int>(strlen(expected)) || strcmp(text, expected)) {
        _exit(error);
    }
}

/**
 * @brief Exercises the count-only path and precision limits without large live buffers.
 */
void Bounds() noexcept {
    int  count   = -1;
    char data[7] = "!!!!!!";
    if (snprintf(nullptr, 0, "%08d:%s", -42, "end") != 12 || snprintf(data, 1, "%c", 'x') != 1 ||
        data[0] || data[1] != '!' || snprintf(data, 5, "A%c%05d%n", 0, -3, &count) != 7 ||
        count != 7 || memcmp(data, "A\0-0\0!", 6)) {
        _exit(66);
    }
    if (snprintf(data, 4, "%*s", INT_MAX, "") != INT_MAX || strcmp(data, "   ") ||
        snprintf(nullptr, 0, "%*sX", INT_MAX, "") != -1 || errno != EOVERFLOW ||
        snprintf(data, 4, "%*d", INT_MIN, 0) != -1 || errno != EOVERFLOW ||
        snprintf(nullptr, 0, "%2147483648d", 2) != -1 || errno != EOVERFLOW ||
        snprintf(nullptr, 0, "%.*f", INT_MAX, 0.5) != -1 || errno != EOVERFLOW) {
        _exit(67);
    }
    if (snprintf(data, sizeof(data), "%2$d", 3, 4) != -1 || errno != EINVAL ||
        snprintf(data, sizeof(data), "%1$d%d", 3, 4) != -1 || errno != EINVAL ||
        snprintf(data, sizeof(data), "%lc", 255u) != 1 || strcmp(data, "\xff") ||
        snprintf(data, sizeof(data), "%lc", 256u) != -1 || errno != EILSEQ) {
        _exit(68);
    }
    signed char small   = -1;
    short       medium  = -1;
    long        large   = -1;
    long long   biggest = -1;
    if (sprintf(data, "a%hhnb%hnc%lnd%lln", &small, &medium, &large, &biggest) != 4 ||
        strcmp(data, "abcd") || small != 1 || medium != 2 || large != 3 || biggest != 4) {
        _exit(69);
    }
}

/**
 * @brief Checks exact conversion across decimal and hexadecimal rounding boundaries.
 */
void Numbers() noexcept {
    Expect(70, "-9223372036854775808:18446744073709551615", "%lld:%llu", LLONG_MIN, ULLONG_MAX);
    Expect(71, "+0017 0X0000BE 007 0 []", "%+05d %#08X %#.3o %#.0o [%.0u]", 17, 190u, 7u, 0u, 0u);
    Expect(
        72,
        "-1:255:-1:65535:22:-13:7",
        "%hhd:%hhu:%hd:%hu:%zu:%td:%jd",
        255,
        -1,
        65535,
        -1,
        size_t{22},
        ptrdiff_t{-13},
        intmax_t{7});
    Expect(73, "  0031/31/%", "%3$*1$.*2$d/%3$d/%%", 6, 4, 31);
    Expect(
        74, "[one  ][-3][ab][Z]", "[%*.*s][%.*d][%.2ls][%lc]", -5, 3, "one!", -1, -3, L"abc", 'Z');
    Expect(75, "-0.00:2:4:0.12:0.38", "%.2f:%.0f:%.0f:%.2f:%.2f", -0.0, 2.5, 3.5, 0.125, 0.375);
    Expect(
        76,
        "1.25e+01 1.e+01 0.0001 1e+04 12.00",
        "%.2e %#.0e %.1g %.4g %#.4g",
        12.5,
        9.75,
        0.00009999,
        9999.75,
        12.0);
    Expect(77, "0x1.8p+0 0X1.80P-1 +0001.50", "%a %.2A %+08.2f", 1.5, 0.75, 1.5);
    Expect(
        78,
        "4.9406564584124654e-324:1.7976931348623157e+308",
        "%.17g:%.17g",
        __builtin_bit_cast(double, uint64_t{1}),
        __DBL_MAX__);
    Expect(
        79,
        "   +inf -INF nan",
        "%+07f %F %g",
        __builtin_inf(),
        -__builtin_inf(),
        __builtin_nan(""));
    Expect(80, "0.25 @ 5 / 0.25", "%2$.2f @ %1$d / %2$g", 5, 0.25);
    Expect(
        94,
        "0x1p-1074 0x1.16620p-1022 0x2p+0",
        "%a %.5a %.0a",
        __builtin_bit_cast(double, uint64_t{1}),
        __builtin_bit_cast(double, uint64_t{0x11661f8c98597f}),
        1.5);
    Expect(
        95,
        "1/2/3/4/5/6/7/8/9/10/11",
        "%.0f/%.0f/%.0f/%.0f/%.0f/%.0f/%.0f/%.0f/%.0f/%d/%u",
        1.0,
        2.0,
        3.0,
        4.0,
        5.0,
        6.0,
        7.0,
        8.0,
        9.0,
        10,
        11u);
#if __LDBL_MANT_DIG__ == 53
    Expect(96, "2.50", "%.2Lf", 2.5L);
#else
    if (snprintf(nullptr, 0, "%.2Lf", 2.5L) != -1 || errno != ENOTSUP) {
        _exit(96);
    }
#endif
}

/**
 * @brief Requires allocation rollback, including after a successfully emitted prefix.
 */
void Allocation() noexcept {
    char* result = nullptr;
    if (asprintf(&result, "") != 0 || !result || *result) {
        _exit(81);
    }
    free(result);
    result = nullptr;
    if (asprintf(&result, "left:%0256d:%c", 1, 0) != 263 || !result ||
        memcmp(result, "left:0", 6) || memcmp(result + 260, "1:\0", 4)) {
        _exit(82);
    }
    free(result);
    result = nullptr;
    if (asprintf(&result, "prefix%*d", INT_MAX - 7, 1) != -1 || errno != ENOMEM || result ||
        asprintf(&result, "%d", 12) != 2 || strcmp(result, "12")) {
        _exit(83);
    }
    free(result);
}

/**
 * @brief Ensures descriptor writes do not consume ownership and stream errors release the lock.
 */
void Descriptors() noexcept {
    int  pair[2];
    char data[10];
    if (pipe(pair) || dprintf(pair[1], "%s:%04u", "id", 23u) != 7 || write(pair[1], "!", 1) != 1 ||
        read(pair[0], data, sizeof(data)) != 8 || memcmp(data, "id:0023!", 8) || close(pair[1]) ||
        dprintf(pair[1], "%d", 2) != -1 || errno != EBADF) {
        _exit(84);
    }
    FILE* input = fdopen(pair[0], "r");
    if (!input || fprintf(input, "%u", 8u) != -1 || errno != EBADF || !ferror(input) ||
        ftrylockfile(input)) {
        _exit(85);
    }
    funlockfile(input);
    if (fclose(input)) {
        _exit(86);
    }
}

/**
 * @brief Competing calls each write a single record containing three related fields.
 */
void* Writer(void* argument) noexcept {
    auto*     file = static_cast<FILE*>(argument);
    const int id   = static_cast<int>('a' + pthread_self() % 16);
    for (int i = 0; i < 8; ++i) {
        if (fprintf(file, "%c%02d%c\n", id, i, id) != 5) {
            return nullptr;
        }
    }
    return file;
}

/**
 * @brief Forces internal flushes in the middle of formatted records.
 */
void Concurrent() noexcept {
    constexpr char kFile[] = "/format-test";
    FILE*          file    = fopen(kFile, "w+");
    char           buffer[7];
    if (!file || setvbuf(file, buffer, _IOFBF, sizeof(buffer))) {
        _exit(87);
    }
    pthread_t workers[3];
    for (auto& worker : workers) {
        if (pthread_create(&worker, nullptr, Writer, file)) {
            _exit(88);
        }
    }
    for (auto worker : workers) {
        void* result = nullptr;
        if (pthread_join(worker, &result) || result != file) {
            _exit(89);
        }
    }
    char     text[120];
    unsigned counts[8]{};
    if (fseek(file, 0, SEEK_SET) || fread(text, 1, sizeof(text), file) != sizeof(text) ||
        fgetc(file) != EOF || fclose(file) || unlink(kFile)) {
        _exit(90);
    }
    for (size_t i = 0; i < sizeof(text); i += 5) {
        const unsigned row = text[i + 2] - '0';
        if (text[i] != text[i + 3] || text[i + 1] != '0' || text[i + 4] != '\n' || row >= 8 ||
            ++counts[row] > 3) {
            _exit(91);
        }
    }
}

/**
 * @brief Measures an integer, text, hexadecimal and rounded decimal conversion with validation.
 */
void Measure() noexcept {
    timespec start{}, stop{};
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (int i = 0; i < 64; ++i) {
        char text[32];
        if (snprintf(text, sizeof(text), "%+05d:%s:%#x:%.2f", -42, "ok", 255u, 1.125) != 18 ||
            strcmp(text, "-0042:ok:0xff:1.12")) {
            _exit(92);
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &stop);
    const auto ns = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (ns < 64 || ns > UINT32_MAX ||
        printf("format %08x\n", static_cast<unsigned>(ns) / 64) != 16 || fflush(stdout)) {
        _exit(93);
    }
}

}  // namespace

/**
 * @brief Uses a distinct completion marker after all formatted-output cases pass.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Bounds();
    Numbers();
#if MINIOS_MODULE_inttypes
    Expect(
        220,
        "-128 ffff 18446744073709551615 -9223372036854775808",
        "%" PRId8 " %" PRIx16 " %" PRIu64 " %" PRIdMAX,
        static_cast<int8_t>(-128),
        static_cast<uint16_t>(65535),
        UINT64_MAX,
        INTMAX_MIN);
#endif
    Allocation();
    Descriptors();
    Concurrent();
    Measure();
    _exit(65);
}
