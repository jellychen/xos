/**
 * @file assertions.cc
 * @brief Descriptor-based assertion diagnostics and abnormal process termination.
 */

#include "user/include/assert.h"

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/signal.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/uio.h"
#include "user/include/unistd.h"

namespace {

/**
 * @brief Creates a read-only span for the vector write ABI.
 * @param text Null-terminated message fragment.
 * @return Borrowed view excluding its terminator.
 */
[[nodiscard]] iovec Fragment(const char* text) noexcept {
    return {const_cast<char*>(text), strlen(text)};
}

/**
 * @brief Drains the diagnostic without allocation, format parsing or stream locks.
 * @param spans Message fragments, consumed in place after partial writes.
 * @param count Number of fragments remaining.
 */
void Report(iovec* spans, int count) noexcept {
    while (count) {
        auto sent = writev(STDERR_FILENO, spans, count);
        if (sent < 0 && errno == EINTR) {
            continue;
        }
        if (sent <= 0) {
            break;
        }

        /*
         * Discard only bytes confirmed by the descriptor. A short write can
         * stop either between two fragments or inside a long source path.
         */
        while (count && static_cast<size_t>(sent) >= spans->iov_len) {
            sent -= static_cast<ssize_t>(spans->iov_len);
            ++spans;
            --count;
        }
        if (sent && count) {
            spans->iov_base = static_cast<char*>(spans->iov_base) + sent;
            spans->iov_len -= static_cast<size_t>(sent);
        }
    }
}

}  // namespace

/**
 * @brief Delivers SIGABRT to the caller even when it was ignored or blocked.
 * @details A returning handler can change both its mask and disposition. Restore
 * the default action before another delivery. No stream locks are acquired.
 */
extern "C" [[noreturn]] void abort(void) noexcept {
    sigset_t set{};
    sigemptyset(&set);
    sigaddset(&set, SIGABRT);
    pthread_sigmask(SIG_UNBLOCK, &set, nullptr);
    raise(SIGABRT);

    /*
     * A concurrently installed handler must never cause abort to return.
     */
    for (;;) {
        struct sigaction action{};
        action.sa_handler = SIG_DFL;
        sigaction(SIGABRT, &action, nullptr);
        pthread_sigmask(SIG_UNBLOCK, &set, nullptr);
        raise(SIGABRT);
    }
}

/**
 * @brief Emits the failing expression and its exact source location before abort.
 * @param expression Original unexpanded condition.
 * @param file Source path supplied by the compiler.
 * @param line Source line of the assertion.
 * @param function Name of the enclosing function.
 */
extern "C" [[noreturn]] void MiniOSAssertion(
    const char* expression,
    const char* file,
    unsigned    line,
    const char* function) noexcept {
    /*
     * A closed diagnostic pipe must not replace the required termination
     * signal. Prevent a pending cancellation from consuming the write first.
     */
    pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, nullptr);
    sigset_t blocked{};
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &blocked, nullptr);

    /*
     * Three decimal digits per source-line byte leave space for all values.
     */
    char  digits[3 * sizeof(line) + 1]{};
    auto* first = digits + sizeof(digits) - 1;
    do {
        *--first = static_cast<char>('0' + line % 10);
        line /= 10;
    } while (line);
    iovec message[] = {
        Fragment(file),
        Fragment(":"),
        Fragment(first),
        Fragment(": "),
        Fragment(function),
        Fragment(": assertion failed: "),
        Fragment(expression),
        Fragment("\n")};
    Report(message, sizeof(message) / sizeof(message[0]));
    abort();
}
