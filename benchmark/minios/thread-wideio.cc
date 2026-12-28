/**
 * @file thread-wideio.cc
 * @brief Encoding capture, restartable wide file input and cancellation on every ABI.
 */

#include "thread-timing.h"

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/locale.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/stdio.h"
#include "user/include/string.h"
#include "user/include/wchar.h"

namespace {

constexpr char kPath[] = "/wide-stream";

/**
 * @brief Tests initial orientation, error preservation, redirection and reset on reopen.
 */
void Orientation() noexcept {
    auto* file = fopen(kPath, "w+");
    errno      = EINTR;
    if (!file || fwide(file, 0) || errno != EINTR || fwide(file, -7) >= 0 || fwide(file, 8) >= 0 ||
        fputc('A', file) != 'A' || !freopen(kPath, "r", file) || fwide(file, 0) ||
        getwc(file) != L'A' || fwide(file, -1) <= 0) {
        _exit(120);
    }
    if (getwc(file) != WEOF || !feof(file) || ferror(file) || ungetwc(WEOF, file) != WEOF ||
        !feof(file) || ungetwc(0xff, file) != 0xff || feof(file) || getwc(file) != 0xff ||
        ungetwc('z', file) != 'z' || fflush(file) || fgetwc(file) != WEOF || !feof(file)) {
        _exit(121);
    }
    rewind(file);
    if (fputwc('Z', file) != WEOF || !ferror(file) || errno != EBADF ||
        !freopen(kPath, "w", file) || fwide(file, 0) || ferror(file) || fwide(file, 1) <= 0 ||
        fputwc(256, file) != WEOF || errno != EILSEQ || !ferror(file)) {
        _exit(122);
    }
    clearerr(file);
    errno = EDOM;
    if (putwc(0xff, file) != 0xff || errno != EDOM || fclose(file)) {
        _exit(123);
    }
    file = fopen(kPath, "r");
    if (!file || fgetc(file) != 255 || fwide(file, 1) >= 0 || fclose(file)) {
        _exit(125);
    }
}

/**
 * @brief A pipe cannot rewind prefetch, but a successful flush must discard wide pushback.
 */
void PipeFlush() noexcept {
    int pair[2]{};
    if (pipe(pair) || write(pair[1], "ab", 2) != 2 || close(pair[1])) {
        _exit(162);
    }
    auto* file = fdopen(pair[0], "r");
    char  buffer[8]{};
    if (!file || setvbuf(file, buffer, _IOFBF, sizeof(buffer)) || getwc(file) != 'a' ||
        ungetwc('x', file) != 'x' || fflush(file) || getwc(file) != 'b' || getwc(file) != WEOF ||
        !feof(file) || fclose(file)) {
        _exit(163);
    }
}

/**
 * @brief Redirects both standard streams through one pipe without touching the console.
 */
void Standard() noexcept {
    const int input  = dup(0);
    const int output = dup(1);
    int       pair[2]{};
    if (input < 0 || output < 0 || pipe2(pair, O_NONBLOCK) || dup2(pair[0], 0) != 0 ||
        dup2(pair[1], 1) != 1 || close(pair[0]) || close(pair[1]) || putwchar(L'K') != L'K' ||
        fflush(stdout) || getwchar() != L'K' || fwide(stdin, 0) <= 0 || fwide(stdout, 0) <= 0 ||
        dup2(output, 1) != 1 || dup2(input, 0) != 0 || close(input) || close(output)) {
        _exit(126);
    }
}

#if MINIOS_MODULE_utf8
/**
 * @brief Preserves a split character across EAGAIN and diagnoses invalid and incomplete tails.
 */
void Nonblocking() noexcept {
    int pair[2]{};
    if (pipe2(pair, O_NONBLOCK) || !setlocale(LC_CTYPE, "C.UTF-8")) {
        _exit(127);
    }
    auto* file = fdopen(pair[0], "r");
    if (!file || fwide(file, 1) <= 0 || !setlocale(LC_CTYPE, "C") ||
        write(pair[1], "\xe4", 1) != 1 || fgetwc(file) != WEOF || !ferror(file) || feof(file) ||
        errno != EAGAIN) {
        _exit(128);
    }
    clearerr(file);
    if (write(pair[1], "\xb8\xad\xff\xf0\x9f", 5) != 5 || close(pair[1])) {
        _exit(129);
    }
    errno = EINTR;
    if (getwc(file) != 0x4e2d || errno != EINTR || getwc(file) != WEOF || errno != EILSEQ ||
        !ferror(file) || feof(file)) {
        _exit(130);
    }
    clearerr(file);
    if (getwc(file) != WEOF || errno != EILSEQ || !ferror(file) || feof(file)) {
        _exit(131);
    }
    clearerr(file);
    if (getwc(file) != WEOF || !feof(file) || ferror(file) || fclose(file)) {
        _exit(132);
    }
}

/**
 * @brief Tests the byte representation, saved positions and encoding across locale changes.
 */
void Captured() noexcept {
    constexpr char kBytes[] = "\xe4\xb8\xad\xf0\x9f\x98\x80\n";
    auto*          file     = fopen(kPath, "w+");
    char           tiny[2]{};
    if (!file || setvbuf(file, tiny, _IOFBF, sizeof(tiny)) || !setlocale(LC_CTYPE, "C.UTF-8") ||
        fwide(file, 1) <= 0 || !setlocale(LC_CTYPE, "C") ||
        fputws(L"\u4e2d\U0001f600\n", file) < 0 || ftello(file) != 8 || fflush(file)) {
        _exit(133);
    }
    char bytes[8]{};
    if (pread(fileno(file), bytes, sizeof(bytes), 0) != 8 || memcmp(bytes, kBytes, 8) ||
        fseeko(file, 0, SEEK_SET) || fgetwc(file) != 0x4e2d || ftell(file) != 3) {
        _exit(134);
    }
    fpos_t  saved{};
    wchar_t word[4]{};
    if (fgetpos(file, &saved) || ungetwc(0x1f642, file) != 0x1f642 || getwc(file) != 0x1f642 ||
        ftell(file) != 3 || !fgetws(word, 2, file) || word[0] != 0x1f600 || word[1] ||
        fsetpos(file, &saved) || !fgetws(word, 4, file) || word[0] != 0x1f600 || word[1] != '\n' ||
        word[2] || fclose(file)) {
        _exit(135);
    }
}
#endif

/*
 * Handshake before cancellation of the blocking read.
 */
constinit unsigned g_ready{};

/**
 * @brief Blocks inside a locked wide operation.
 * @param object Stream used by the reader.
 * @return Null only if the blocking call unexpectedly finishes.
 */
void* Await(void* object) noexcept {
    __atomic_store_n(&g_ready, 1, __ATOMIC_RELEASE);
    static_cast<void>(fgetwc(static_cast<FILE*>(object)));
    return nullptr;
}

/**
 * @brief Ensures cancellation releases the implicit recursive stream lock.
 */
void Cancellation() noexcept {
    int pair[2]{};
    if (pipe(pair)) {
        _exit(136);
    }
    auto*     file = fdopen(pair[0], "r");
    pthread_t worker{};
    if (!file || pthread_create(&worker, nullptr, Await, file)) {
        _exit(137);
    }
    while (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) {
        sched_yield();
    }
    void* result = nullptr;
    if (pthread_cancel(worker) || pthread_join(worker, &result) || result != PTHREAD_CANCELED ||
        ftrylockfile(file)) {
        _exit(138);
    }
    funlockfile(file);
    if (write(pair[1], "J", 1) != 1 || getwc(file) != L'J' || close(pair[1]) || fclose(file)) {
        _exit(140);
    }
}

/**
 * @brief Checks descriptor output, an embedded zero, bounded lines and EOF.
 */
void Cycle() noexcept {
    auto*   file = fopen(kPath, "w+");
    wchar_t word[6]{};
    if (!file || fputws(L"abc\n", file) < 0 || putwc(0, file) || fputwc(255, file) != 255 ||
        fseek(file, 0, SEEK_SET) || fgetws(word, 6, file) != word ||
        memcmp(word, L"abc\n", sizeof(L"abc\n")) || fgetwc(file) || getwc(file) != 255 ||
        fgetws(word, 6, file) || !feof(file) || ferror(file) || fclose(file)) {
        _exit(141);
    }
}

}  // namespace

/**
 * @brief Exercises wide descriptor I/O independently of memory streams.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Orientation();
    PipeFlush();
    Standard();
#if MINIOS_MODULE_utf8
    Nonblocking();
    Captured();
#endif
    Cancellation();
    MeasureCycles("wideio", Cycle);
    unlink(kPath);
    _exit(81);
}
