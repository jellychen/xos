/**
 * @file thread-scan.cc
 * @brief Formatted input, assignment ownership and byte-stream locking on every user ABI.
 */

#include "thread-timing.h"

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/inttypes.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/mman.h"

namespace {

/**
 * @brief Uses a caller-supplied argument list with the selected source.
 * @param stream Stream input when non-null, otherwise select text or standard input.
 * @param text Null-terminated source, null for descriptor input.
 * @param format Format with destinations in the trailing arguments.
 * @return The underlying scanner's assignment count or EOF.
 */
[[nodiscard]] int ReadList(FILE* stream, const char* text, const char* format, ...) noexcept {
    va_list list;
    va_start(list, format);
    const int result = stream ? vfscanf(stream, format, list)
                       : text ? vsscanf(text, format, list)
                              : vscanf(format, list);
    va_end(list);
    return result;
}

/**
 * @brief Exercises mixed field widths, suppression, scansets and non-counted stores.
 */
void Cycle() noexcept {
    int8_t         first    = 0;
    uint16_t       second   = 0;
    int32_t        third    = 0;
    uint64_t       fourth   = 0;
    intmax_t       last     = 0;
    char           token[6] = "!!!!!";
    int            count    = -1;
    constexpr char kLine[]  = " -128:ffff 017 18446744073709551615 -9223372036854775808 Skip abc9%";
    if (sscanf(
            kLine,
            "%" SCNd8 ":%" SCNx16 " %" SCNi32 " %" SCNu64 " %" SCNdMAX " %*s %4[a-z0-9]%%%n",
            &first,
            &second,
            &third,
            &fourth,
            &last,
            token,
            &count) != 6 ||
        first != INT8_MIN || second != UINT16_MAX || third != 15 || fourth != UINT64_MAX ||
        last != INTMAX_MIN || memcmp(token, "abc9\0", 5) || count != sizeof(kLine) - 1) {
        _exit(190);
    }
    int left  = 0;
    int right = 0;
    if (ReadList(nullptr, "2-9 7", "%2$d%1$d %2$d", &left, &right) != 3 || left != -9 ||
        right != 7) {
        _exit(191);
    }
}

/**
 * @brief Checks prefixes, exact destination widths, array delimiters and end conditions.
 */
void Fields() noexcept {
#if !MINIOS_MODULE_float_input
    float value;
    errno = 0;
    if (sscanf("1.5", "%f", &value) != EOF || errno != ENOTSUP) {
        _exit(209);
    }
#endif

    signed char small    = -1;
    short       narrow   = -1;
    long        native   = -1;
    long long   large    = -1;
    intmax_t    maximum  = -1;
    size_t      length   = 0;
    ptrdiff_t   distance = 0;
    if (sscanf(
            "xy 45 +7",
            "xy%hhn %hn%zu%ln %td%lln%jn",
            &small,
            &narrow,
            &length,
            &native,
            &distance,
            &large,
            &maximum) != 2 ||
        small != 2 || narrow != 3 || length != 45 || native != 5 || distance != 7 || large != 8 ||
        maximum != 8) {
        _exit(192);
    }

    int          number   = 42;
    char         bytes[6] = "!!!!!";
    unsigned int octal    = 0;
    void*        pointer  = nullptr;
    if (sscanf("0xFF 77 ]-aX", "%p %o %3[]a-]%c", &pointer, &octal, bytes, bytes + 4) != 4 ||
        reinterpret_cast<uintptr_t>(pointer) != 255 || octal != 63 || memcmp(bytes, "]-a\0X", 5) ||
        sscanf("12345", "%3d%2c", &number, bytes) != 2 || number != 123 ||
        memcmp(bytes, "45a", 3) || sscanf("078!", "%i%1[^!]", &number, bytes) != 2 || number != 7 ||
        strcmp(bytes, "8")) {
        _exit(193);
    }
    if (sscanf("   ", "%d", &number) != EOF || sscanf("", "%c", bytes) != EOF ||
        sscanf("a", "%d", &number) != 0 || sscanf("+!", "%d", &number) != 0 ||
        sscanf("0xG", "%i", &number) != 0 || sscanf("0xA", "%2i", &number) != 0 ||
        sscanf("!", "%[a-z]", bytes) != 0 || number != 7 || sscanf("12", "%*d%d", &number) != 0 ||
        sscanf("3", "%d%d", &number, &number) != 1 || number != 3 ||
        sscanf("", "%n%d", &number, &number) != 0 || number != 0) {
        _exit(194);
    }

    wchar_t word[6]{};
    wchar_t letter = 0;
    errno          = 0;
    if (sscanf("   name!", "%4ls%lc", word, &letter) != 2 ||
        memcmp(word, L"name", sizeof(L"name")) || letter != L'!' ||
        sscanf("\xff", "%lc", &letter) != 1 || letter != 255) {
        _exit(195);
    }
}

/**
 * @brief Transfers dynamic arrays only for completed conversions, then releases each one.
 */
void Allocation() noexcept {
    char*          word      = nullptr;
    char*          array     = nullptr;
    wchar_t*       wide      = nullptr;
    constexpr char kString[] = "123456789012345678901234567890123456789 abc END";
    if (sscanf(kString, "%ms %3mc %ml[A-Z]", &word, &array, &wide) != 3 || !word || !array ||
        !wide || strlen(word) != 39 || memcmp(word, kString, 39) || memcmp(array, "abc", 3) ||
        memcmp(wide, L"END", sizeof(L"END"))) {
        _exit(196);
    }
    free(word);
    free(array);
    free(wide);
    word = nullptr;
    if (sscanf("x", "%2mc", &word) != 0 || word || sscanf("abc", "%m[0-9]", &word) || word) {
        _exit(197);
    }
}

/**
 * @brief Verifies ENOMEM leaves the caller's pointer untouched and supports a later retry.
 */
void Pressure() noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    MiniOSCollectHeap();
    void*    pages[32]{};
    unsigned count = 0;
    while (count < 32) {
        void* page =
            mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED) {
            break;
        }
        pages[count++] = page;
    }
    char* word = nullptr;
    errno      = 0;
    if (!count || count == 32 || sscanf("word", "%ms", &word) != EOF || errno != ENOMEM || word) {
        _exit(198);
    }
    while (count) {
        if (munmap(pages[--count], 4096)) {
            _exit(199);
        }
    }
#endif
    Allocation();
}

/**
 * @brief Checks one-byte pushback, incomplete prefixes, embedded zero and EOF indicators.
 */
void File() noexcept {
    constexpr char kPath[] = "/scan-test";
    unlink(kPath);
    FILE*          file     = fopen(kPath, "w+b");
    constexpr char kBytes[] = "7#0xQ\0\xff";
    if (!file || fwrite(kBytes, 1, 7, file) != 7 || fseek(file, 0, SEEK_SET)) {
        _exit(200);
    }
    int  value = 0;
    char data[3]{};
    if (ReadList(file, nullptr, "%d", &value) != 1 || value != 7 || ftell(file) != 1 ||
        fscanf(file, "!") != 0 || fgetc(file) != '#' || fscanf(file, "%i", &value) || value != 7 ||
        ftell(file) != 4 || fscanf(file, "%3c", data) != 1 || memcmp(data, "Q\0\xff", 3) ||
        feof(file) || fscanf(file, "%d", &value) != EOF || !feof(file) || ferror(file) ||
        fclose(file) || unlink(kPath)) {
        _exit(201);
    }
}

/**
 * @brief Redirects standard input and verifies field widths avoid reading the next byte.
 */
void Standard() noexcept {
    const int saved = dup(0);
    int       ends[2];
    if (saved < 0 || pipe2(ends, O_NONBLOCK) || write(ends[1], "1234", 4) != 4 ||
        dup2(ends[0], 0) || close(ends[0])) {
        _exit(202);
    }
    int value = 0;
    if (scanf("%2d", &value) != 1 || value != 12 ||
        ReadList(nullptr, nullptr, "%2d", &value) != 1 || value != 34 || ferror(stdin) ||
        scanf("%d", &value) != EOF || errno != EAGAIN || !ferror(stdin) || feof(stdin)) {
        _exit(203);
    }
    clearerr(stdin);
    if (dup2(saved, 0) || close(saved) || close(ends[1])) {
        _exit(204);
    }
}

/**
 * @brief Reader owns the stream lock while waiting for the unfinished word.
 * @param arg Read end of a pipe holding one byte without a delimiter.
 * @return Null if cancellation unexpectedly fails to interrupt the read.
 */
void* Block(void* arg) noexcept {
    char* word = nullptr;
    static_cast<void>(fscanf(static_cast<FILE*>(arg), "%ms", &word));
    free(word);
    return nullptr;
}

/**
 * @brief Cancels a partial assignment and reacquires the stream from another thread.
 */
void Cancellation() noexcept {
    int ends[2];
    if (pipe(ends) || write(ends[1], "x", 1) != 1) {
        _exit(205);
    }
    FILE*     input = fdopen(ends[0], "r");
    pthread_t worker{};
    if (!input || pthread_create(&worker, nullptr, Block, input)) {
        _exit(206);
    }
    while (!ftrylockfile(input)) {
        funlockfile(input);
        sched_yield();
    }
    void* result = nullptr;
    if (pthread_cancel(worker) || pthread_join(worker, &result) || result != PTHREAD_CANCELED ||
        ftrylockfile(input)) {
        _exit(207);
    }
    funlockfile(input);
    if (close(ends[1]) || fclose(input)) {
        _exit(208);
    }
}

}  // namespace

/**
 * @brief Runs the same stream, string and standard input checks on each target.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Cycle();
    Fields();
    Pressure();
    File();
    Standard();
    Cancellation();
    MeasureCycles("scan", Cycle);
    _exit(74);
}
