/**
 * @file thread-assertion.cc
 * @brief Checks diagnostic content, suppression and abnormal child termination.
 */

#include "thread-timing.h"

#include "user/include/assert.h"
#include "user/include/errno.h"
#include "user/include/signal.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/wait.h"

namespace {

/**
 * @brief Verifies that a true assertion evaluates its argument exactly once.
 * @param count Counter modified by the checked expression.
 */
void Enabled(int& count) noexcept {
    assert(++count > 0);
}

#define NDEBUG
#include "user/include/assert.h"

/**
 * @brief Verifies that the disabled macro does not even evaluate its argument.
 * @param count Counter that must not change.
 */
void Disabled([[maybe_unused]] int& count) noexcept {
    assert(++count == 0);
}

#undef NDEBUG
#include "user/include/assert.h"

/**
 * @brief Records the first delivery and changes the disposition before returning.
 * @param number Signal sent to this thread by abort.
 */
void Observe(int number) noexcept {
    if (number != SIGABRT || write(STDERR_FILENO, "seen", 4) != 4 ||
        signal(SIGABRT, SIG_IGN) == SIG_ERR) {
        _exit(151);
    }
}

/**
 * @brief Runs one failure mode in a child after redirecting the diagnostic descriptor.
 * @param mode Zero for assertion, one for ignore, two for a returning handler, three for closed fd.
 * @param channel Pipe ends inherited from the parent.
 */
[[noreturn]] void Fail(int mode, const int* channel) noexcept {
    if (close(channel[0]) || dup2(channel[1], STDERR_FILENO) != STDERR_FILENO ||
        close(channel[1])) {
        _exit(152);
    }
    if (!mode) {
        int count = 0;
#line 1357 "assert-probe.cc"
        assert(++count == 0);
#line 62 "thread-assertion.cc"
        _exit(153);
    }

    sigset_t blocked{};
    if (sigemptyset(&blocked) || sigaddset(&blocked, SIGABRT) ||
        pthread_sigmask(SIG_BLOCK, &blocked, nullptr)) {
        _exit(154);
    }
    if (mode == 3) {
        close(STDERR_FILENO);
        assert(false);
        _exit(155);
    }
    if (signal(SIGABRT, mode == 1 ? SIG_IGN : Observe) == SIG_ERR) {
        _exit(156);
    }
    abort();
}

/**
 * @brief Checks the wait status, diagnostic, handler count and descriptor reclamation.
 * @param mode Selects the child action.
 * @param expected Complete expected standard error output.
 */
void Check(int mode, const char* expected) noexcept {
    int channel[2]{};
    if (pipe(channel)) {
        _exit(157);
    }
    const auto child = fork();
    if (!child) {
        Fail(mode, channel);
    }
    int status{};
    if (child < 0 || close(channel[1]) || waitpid(child, &status, 0) != child ||
        !WIFSIGNALED(status) || WTERMSIG(status) != SIGABRT) {
        _exit(158 + mode);
    }

    /*
     * The child has exited so the final read must observe EOF. A second
     * handler invocation or a missing location changes the exact length.
     */
    char       text[128]{};
    const auto count = read(channel[0], text, sizeof(text));
    if (count != static_cast<ssize_t>(strlen(expected)) ||
        memcmp(text, expected, static_cast<size_t>(count)) || read(channel[0], text, 1) ||
        close(channel[0])) {
        _exit(162 + mode);
    }
}

/**
 * @brief Measures child creation, abnormal termination and status collection.
 */
void Cycle() noexcept {
    Check(1, "");
}

}  // namespace

/**
 * @brief Runs the NDEBUG transitions before any child is created.
 */
extern "C" [[noreturn]] void _start() noexcept {
    int count = 0;
    Enabled(count);
    Disabled(count);
    assert(count == 1);
    if (count != 1) {
        _exit(166);
    }
    Check(0, "assert-probe.cc:1357: Fail: assertion failed: ++count == 0\n");
    Check(2, "seen");
    Check(3, "");
    MeasureCycles("assertion", Cycle);
    _exit(87);
}
