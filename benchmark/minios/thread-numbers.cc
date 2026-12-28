/**
 * @file thread-numbers.cc
 * @brief Maximum-width conversions, signed division and per-thread error isolation.
 */

#include "thread-timing.h"

#include "user/include/errno.h"
#include "user/include/inttypes.h"
#include "user/include/limits.h"
#include "user/include/pthread.h"
#include "user/include/stdlib.h"

namespace {

/**
 * @brief Checks the arithmetic record using independent constant-expression results.
 * @param divide Function returning a signed quotient and remainder.
 */
template <typename Pair, typename Signed>
void Division(Pair (*divide)(Signed, Signed) noexcept) noexcept {
    /*
     * The constant evaluator provides the oracle even on 32-bit targets that
     * cannot emit a native long long divide or link a compiler runtime.
     */
    constexpr Signed kMinimum = static_cast<Signed>(uintmax_t(1) << (sizeof(Signed) * 8 - 1));
    constexpr Signed kMaximum = -(kMinimum + 1);
    constexpr Signed kWide    = kMaximum / 5;
    const Pair       lower    = divide(kMinimum, 1);
    const Pair       opposite = divide(kMaximum, kMinimum);
    const Pair       partial  = divide(kMinimum, -7);
    const Pair       upper    = divide(kMaximum, -kWide);
    if (lower.quot != kMinimum || lower.rem || opposite.quot || opposite.rem != kMaximum ||
        partial.quot != kMinimum / -7 || partial.rem != kMinimum % -7 ||
        upper.quot != kMaximum / -kWide || upper.rem != kMaximum % -kWide) {
        _exit(171);
    }
    for (int i = -33; i <= 33; ++i) {
        for (int j = -11; j <= 11; ++j) {
            if (j == 0) {
                continue;
            }
            const auto pair      = divide(i, j);
            const auto rem       = pair.rem;
            const int  magnitude = j < 0 ? -j : j;
            if (pair.quot * j + rem != i || rem <= -magnitude || rem >= magnitude ||
                (rem && ((rem < 0) != (i < 0)))) {
                _exit(172);
            }
        }
    }
}

/**
 * @brief Requires exact end pointers, unchanged success errno and full overflow consumption.
 */
void Boundaries() noexcept {
    constexpr char    kEmpty[]    = "\t+!42";
    constexpr wchar_t kNonAscii[] = L"\u0120\u0131";
    char*             end         = nullptr;
    wchar_t*          wide        = nullptr;
    errno                         = EAGAIN;
    if (strtoimax(kEmpty, &end, 10) || end != kEmpty || wcstoumax(kNonAscii, &wide, 10) ||
        wide != kNonAscii || wcstoimax(L"7\u0131", &wide, 10) != 7 || *wide != 0x131 ||
        strtoumax("  0x!", &end, 0) != 0 || *end != 'x' || strtoimax("08", &end, 0) != 0 ||
        *end != '8' || errno != EAGAIN) {
        _exit(173);
    }

    for (int base = 2; base <= 36; ++base) {
        char    digits[] = {'1', "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[base - 1], '?', 0};
        wchar_t input[]  = {L'-', L'1', static_cast<wchar_t>(digits[1]), L'!', 0};
        if (strtoumax(digits, &end, base) != static_cast<unsigned>(2 * base - 1) ||
            end != digits + 2 || wcstoimax(input, &wide, base) != 1 - 2 * base ||
            wide != input + 3 || errno != EAGAIN) {
            _exit(174);
        }
    }

    if (strtoimax("9223372036854775808!", &end, 10) != INTMAX_MAX || *end != '!' ||
        errno != ERANGE) {
        _exit(175);
    }
    errno = 0;
    if (wcstoimax(L"-0x800000000000000100000000!", &wide, 0) != INTMAX_MIN || *wide != L'!' ||
        errno != ERANGE) {
        _exit(176);
    }
    errno = 0;
    if (strtoumax("-18446744073709551616000a", &end, 10) != UINTMAX_MAX || *end != 'a' ||
        errno != ERANGE) {
        _exit(177);
    }
    errno = 0;
    if (wcstoumax(L"18446744073709551616", nullptr, 10) != UINTMAX_MAX || errno != ERANGE ||
        strtoimax("7", nullptr, 1) || errno != EINVAL) {
        _exit(178);
    }
    errno = 0;
    if (wcstoumax(L"7", nullptr, 37) || errno != EINVAL) {
        _exit(179);
    }
}

/**
 * @brief Checks four absolute values, four divisions and four conversions per cycle.
 */
void Cycle() noexcept {
    const auto first  = div(-17, 5);
    const auto second = ldiv(17, -5);
    const auto third  = lldiv(LLONG_MIN, 3);
    const auto fourth = imaxdiv(INTMAX_MAX, -23);
    if (abs(-INT_MAX) != INT_MAX || labs(-LONG_MAX) != LONG_MAX || llabs(-LLONG_MAX) != LLONG_MAX ||
        imaxabs(-INTMAX_MAX) != INTMAX_MAX || first.quot != -3 || first.rem != -2 ||
        second.quot != -3 || second.rem != 2 || third.quot != LLONG_MIN / 3 ||
        third.rem != LLONG_MIN % 3 || fourth.quot != INTMAX_MAX / -23 ||
        fourth.rem != INTMAX_MAX % -23) {
        _exit(180);
    }

    char*    end  = nullptr;
    wchar_t* wide = nullptr;
    errno         = EBUSY;
    if (strtoimax("\f-9223372036854775808Z", &end, 10) != INTMAX_MIN || *end != 'Z' ||
        strtoumax("+0xFFFFFFFFFFFFFFFF", &end, 0) != UINTMAX_MAX || *end ||
        wcstoimax(L" \v+077#", &wide, 0) != 63 || *wide != L'#' ||
        wcstoumax(L"-1", nullptr, 10) != UINTMAX_MAX || errno != EBUSY) {
        _exit(181);
    }
}

/**
 * @brief Interleaves failing and successful conversions on separate thread stacks.
 * @param token Unique caller-owned value for validating the join.
 * @return Original token after all checks pass.
 */
void* Convert(void* token) noexcept {
    for (int i = 0; i < 8; ++i) {
        Boundaries();
        Cycle();
    }
    return token;
}

}  // namespace

/**
 * @brief Exercises native SDK arithmetic and conversions with concurrent callers.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Division(div);
    Division(ldiv);
    Division(lldiv);
    Division(imaxdiv);
    Boundaries();

    pthread_t workers[3]{};
    errno = EINTR;
    for (auto& worker : workers) {
        if (pthread_create(&worker, nullptr, Convert, &worker)) {
            _exit(182);
        }
    }
    for (auto& worker : workers) {
        void* result = nullptr;
        if (pthread_join(worker, &result) || result != &worker || errno != EINTR) {
            _exit(183);
        }
    }
    MeasureCycles("numbers", Cycle);
    _exit(73);
}
