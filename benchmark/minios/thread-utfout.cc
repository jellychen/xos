/**
 * @file thread-utfout.cc
 * @brief Byte precision, field padding and error reporting for wide output.
 */

#include "thread-timing.h"

#include "user/include/errno.h"
#include "user/include/locale.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/wchar.h"

namespace {

constexpr wchar_t kText[]  = {0x4e2d, 0x1f600, L'!', 0};
constexpr char    kBytes[] = "\xe4\xb8\xad\xf0\x9f\x98\x80";

/**
 * @brief Exercises byte widths and precision boundaries in a single format.
 */
void Cycle() noexcept {
    char bytes[24]{};
    int  count = -1;
    if (snprintf(
            bytes, sizeof(bytes), "%4lc|%-5.6ls%n", static_cast<wint_t>(0x4e2d), kText, &count) !=
            10 ||
        count != 10 || strcmp(bytes, " \xe4\xb8\xad|\xe4\xb8\xad  ") ||
        snprintf(bytes, sizeof(bytes), "%.2ls", kText) || bytes[0] ||
        snprintf(bytes, sizeof(bytes), "%.7ls", kText) != 7 || strcmp(bytes, kBytes)) {
        _exit(176);
    }
}

}  // namespace

/**
 * @brief Checks byte-buffer truncation, embedded NUL, allocation and invalid scalars.
 */
extern "C" [[noreturn]] void _start() noexcept {
    char          bytes[8]{};
    char*         allocated = nullptr;
    const wchar_t invalid[] = {L'X', 0xd800, 0};
    if (!setlocale(LC_CTYPE, "C.UTF-8") || snprintf(bytes, 3, "%ls", kText) != 8 ||
        memcmp(bytes, "\xe4\xb8", 3) ||
        snprintf(bytes, sizeof(bytes), "x%lcy", static_cast<wint_t>(0)) != 3 ||
        memcmp(bytes, "x\0y", 4) || asprintf(&allocated, "%.7ls", kText) != 7 || !allocated ||
        strcmp(allocated, kBytes)) {
        _exit(177);
    }
    free(allocated);
    errno = 0;
    if (snprintf(bytes, sizeof(bytes), "%ls", invalid) != -1 || errno != EILSEQ ||
        snprintf(bytes, sizeof(bytes), "%.1ls", invalid) != 1 || strcmp(bytes, "X") ||
        snprintf(bytes, sizeof(bytes), "%lc", static_cast<wint_t>(0x110000)) != -1 ||
        errno != EILSEQ) {
        _exit(178);
    }
#if MINIOS_MODULE_memstream
    char*  result = nullptr;
    size_t size   = 0;
    auto*  file   = open_memstream(&result, &size);
    if (!file || fprintf(file, "%-8.7ls%d", kText, 42) != 10 || fclose(file) || size != 10 ||
        memcmp(result, kBytes, 7) || strcmp(result + 7, " 42")) {
        _exit(187);
    }
    free(result);
#endif
    MeasureCycles("utfout", Cycle);
    _exit(79);
}
