/**
 * @file terminal-check.c
 * @brief Same serial terminal acceptance test for the native C17 runtime and static musl.
 */

#if defined(MINIOS_NATIVE_POSIX)
#include "user/include/errno.h"
#include "user/include/poll.h"
#include "user/include/signal.h"
#include "user/include/sys/wait.h"
#include "user/include/termios.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#else
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#endif

static volatile sig_atomic_t got_interrupt;

static void mark_interrupt(int number) {
    got_interrupt = number;
}

static int say(const char* message) {
    size_t length = 0;
    while (message[length] != '\0') {
        ++length;
    }
    return write(STDOUT_FILENO, message, length) == (ssize_t)length;
}

static int canonical(const struct termios* initial) {
    struct termios mode = *initial;
    mode.c_iflag        = ICRNL;
    mode.c_lflag        = ISIG | ICANON | ECHO | ECHOE | ECHOK;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &mode) != 0 || !say("tty: partial line\n")) {
        return 0;
    }
    struct pollfd input = {STDIN_FILENO, POLLIN, 0};
    if (poll(&input, 1, 180) != 0 || !say("tty: line terminator\n") || poll(&input, 1, -1) != 1 ||
        (input.revents & POLLIN) == 0) {
        return 0;
    }
    char bytes[8];
    if (read(STDIN_FILENO, bytes, 2) != 2 || bytes[0] != 'a' || bytes[1] != 'b' ||
        read(STDIN_FILENO, bytes, sizeof(bytes)) != 2 || bytes[0] != 'c' || bytes[1] != '\n' ||
        !say("tty: canonical EOF\n") || read(STDIN_FILENO, bytes, sizeof(bytes)) != 0) {
        return 0;
    }

    sigset_t         interrupt;
    sigset_t         saved;
    struct sigaction action = {0};
    action.sa_handler       = mark_interrupt;
    if (sigemptyset(&action.sa_mask) != 0 || sigaction(SIGINT, &action, 0) != 0 ||
        sigemptyset(&interrupt) != 0 || sigaddset(&interrupt, SIGINT) != 0 ||
        sigprocmask(SIG_BLOCK, &interrupt, &saved) != 0 || !say("tty: signal waiting\n") ||
        sigsuspend(&saved) != -1 || errno != EINTR || got_interrupt != SIGINT) {
        return 0;
    }
    return sigprocmask(SIG_SETMASK, &saved, 0) == 0 && tcdrain(STDOUT_FILENO) == 0;
}

static int noncanonical(const struct termios* initial) {
    char            bytes[8];
    struct timespec before;
    struct timespec after;
    struct termios  mode = *initial;
    mode.c_cc[VMIN]      = 0;
    mode.c_cc[VTIME]     = 1;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &mode) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &before) != 0 ||
        read(STDIN_FILENO, bytes, sizeof(bytes)) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &after) != 0 ||
        (after.tv_sec - before.tv_sec) * 1000000000L + after.tv_nsec - before.tv_nsec < 90000000L) {
        return 0;
    }

    mode.c_cc[VMIN] = 3;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &mode) != 0 || !say("tty: interbyte waiting\n") ||
        read(STDIN_FILENO, bytes, sizeof(bytes)) != 2 || bytes[0] != 'm' || bytes[1] != 'n') {
        return 0;
    }
    return tcflush(STDIN_FILENO, TCIFLUSH) == 0 && tcsetattr(STDIN_FILENO, TCSADRAIN, initial) == 0;
}

static int output_job_control(const struct termios* initial, pid_t leader) {
    struct termios mode = *initial;
    mode.c_lflag |= TOSTOP;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &mode) != 0) {
        return 0;
    }

    const pid_t writer = fork();
    if (writer < 0) {
        return 0;
    }
    if (writer == 0) {
        if (setpgid(0, 0) != 0 || !say("tty: resumed writer\n") ||
            tcsetpgrp(STDIN_FILENO, leader) != 0) {
            _exit(27);
        }
        _exit(0);
    }
    int status;
    return waitpid(writer, &status, WUNTRACED) == writer && WIFSTOPPED(status) &&
           WSTOPSIG(status) == SIGTTOU && tcsetpgrp(STDIN_FILENO, writer) == 0 &&
           kill(writer, SIGCONT) == 0 && waitpid(writer, &status, 0) == writer &&
           WIFEXITED(status) && WEXITSTATUS(status) == 0 && tcgetpgrp(STDIN_FILENO) == leader &&
           tcsetattr(STDIN_FILENO, TCSANOW, initial) == 0;
}

static int job_control(const struct termios* initial) {
    const pid_t leader = getpgrp();
    const pid_t child  = fork();
    if (child < 0) {
        return 0;
    }
    if (child == 0) {
        char     byte;
        sigset_t stop_input;
        sigset_t previous;
        if (setpgid(0, 0) != 0 || sigemptyset(&stop_input) != 0 ||
            sigaddset(&stop_input, SIGTTIN) != 0 ||
            sigprocmask(SIG_BLOCK, &stop_input, &previous) != 0 ||
            read(STDIN_FILENO, &byte, 1) != -1 || errno != EIO ||
            sigprocmask(SIG_SETMASK, &previous, 0) != 0 || read(STDIN_FILENO, &byte, 1) != 1 ||
            byte != 'k' || tcgetpgrp(STDIN_FILENO) != getpgrp() ||
            tcsetpgrp(STDIN_FILENO, leader) != 0) {
            _exit(23);
        }
        _exit(0);
    }

    int status;
    if (waitpid(child, &status, WUNTRACED) != child || !WIFSTOPPED(status) ||
        WSTOPSIG(status) != SIGTTIN || tcsetpgrp(STDIN_FILENO, child) != 0 ||
        kill(child, SIGCONT) != 0 || !say("tty: foreground job waiting\n") ||
        waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0 ||
        tcgetpgrp(STDIN_FILENO) != leader) {
        return 0;
    }

    if (!output_job_control(initial, leader)) {
        return 0;
    }

    const pid_t detached = fork();
    if (detached < 0) {
        return 0;
    }
    if (detached == 0) {
        _exit(setsid() > 0 && tcgetpgrp(STDIN_FILENO) == -1 && errno == ENOTTY ? 0 : 25);
    }
    return waitpid(detached, &status, 0) == detached && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0;
}

static int check_terminal(void) {
    struct termios saved;
    int            pipe_fds[2];
    if (pipe(pipe_fds) != 0 || isatty(pipe_fds[0]) != 0 || errno != ENOTTY ||
        close(pipe_fds[0]) != 0 || close(pipe_fds[1]) != 0 || isatty(-1) != 0 || errno != EBADF ||
        !isatty(STDIN_FILENO) || tcgetattr(STDIN_FILENO, &saved) != 0 ||
        tcgetpgrp(STDIN_FILENO) != getpgrp() || tcgetsid(STDIN_FILENO) != getsid(0)) {
        return 1;
    }
    if (!canonical(&saved)) {
        return 2;
    }
    if (!noncanonical(&saved)) {
        return 3;
    }
    if (!job_control(&saved)) {
        return 4;
    }
    return say("tty: modes, signals and foreground job control OK\n") ? 0 : 5;
}

#if defined(MINIOS_NATIVE_POSIX)
void _start(void) {
    _exit(check_terminal());
}
#else
int main(void) {
    return check_terminal();
}
#endif
