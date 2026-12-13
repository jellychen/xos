/**
 * @file pty-check.c
 * @brief PTY conformance fixture shared by the native C17 runtime and static musl.
 */

#if defined(MINIOS_NATIVE_POSIX)
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/signal.h"
#include "user/include/stdlib.h"
#include "user/include/sys/ioctl.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/wait.h"
#include "user/include/termios.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#else
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#endif

static volatile sig_atomic_t resized;
static volatile sig_atomic_t hung_up;

static void record_signal(int number) {
    if (number == SIGWINCH) {
        resized = 1;
    } else if (number == SIGHUP) {
        hung_up = 1;
    }
}

static int send_bytes(int fd, const char* buffer, size_t size) {
    return write(fd, buffer, size) == (ssize_t)size;
}

static int receive_bytes(int fd, const char* expected, size_t size) {
    char   received[32];
    size_t offset = 0;
    while (offset < size) {
        ssize_t count = read(fd, received, size - offset);
        if (count <= 0) {
            return 0;
        }
        for (ssize_t index = 0; index < count; ++index) {
            if (received[index] != expected[offset + (size_t)index]) {
                return 0;
            }
        }
        offset += (size_t)count;
    }
    return 1;
}

static int events(int fd, short mask, int timeout) {
    struct pollfd entry = {fd, mask, 0};
    return poll(&entry, 1, timeout) == 1 ? entry.revents : 0;
}

static int check_session(int slave, int notify, int command) {
    struct sigaction action = {0};
    struct winsize   updated;
    sigset_t         blocked;
    sigset_t         previous;
    action.sa_handler = record_signal;
    if (setsid() != getpid() || ioctl(slave, TIOCSCTTY, 0) != 0 || tcgetpgrp(slave) != getpid() ||
        tcgetsid(slave) != getpid() || sigaction(SIGWINCH, &action, 0) != 0 ||
        sigaction(SIGHUP, &action, 0) != 0 || sigemptyset(&blocked) != 0 ||
        sigaddset(&blocked, SIGWINCH) != 0 || sigaddset(&blocked, SIGHUP) != 0 ||
        sigprocmask(SIG_BLOCK, &blocked, &previous) != 0) {
        return 1;
    }
    int tty = open("/dev/tty", O_RDWR);
    if (tty < 0 || tcgetpgrp(tty) != getpid() || close(tty) != 0 || !send_bytes(notify, "S", 1)) {
        return 2;
    }
    while (!resized) {
        sigsuspend(&previous);
    }
    if (ioctl(slave, TIOCGWINSZ, &updated) != 0 || updated.ws_row != 20 || updated.ws_col != 52 ||
        updated.ws_xpixel != 624 || updated.ws_ypixel != 340 || !send_bytes(notify, "W", 1) ||
        !receive_bytes(command, "H", 1)) {
        return 3;
    }
    while (!hung_up) {
        sigsuspend(&previous);
    }
    char byte;
    return (events(slave, POLLIN, 0) & POLLHUP) == 0 || read(slave, &byte, 1) != 0 ||
           write(slave, "x", 1) != -1 || errno != EIO;
}

static int check_pair(void) {
    int      master = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    char     name[] = "/dev/pts/0";
    unsigned number;
    if (master < 0 || fcntl(master, F_GETFD) != FD_CLOEXEC || !isatty(master) ||
        grantpt(master) != 0 || ioctl(master, TIOCGPTN, &number) != 0 || number > 9) {
        return 10;
    }
    name[sizeof(name) - 2] = (char)('0' + number);
#if defined(MINIOS_NATIVE_POSIX)
    char too_short[2];
    if (ptsname_r(master, name, sizeof(name)) != 0 ||
        ptsname_r(master, too_short, sizeof(too_short)) != ERANGE) {
        return 10;
    }
#endif
    if (open(name, O_RDWR | O_NOCTTY) != -1 || errno != EIO || unlockpt(master) != 0) {
        return 10;
    }
    int slave        = open(name, O_RDWR | O_NOCTTY);
    int other_master = posix_openpt(O_RDWR | O_NOCTTY);
    if (other_master < 0 || unlockpt(other_master) != 0) {
        return 11;
    }
    int         other_slave = ioctl(other_master, TIOCGPTPEER, O_RDWR | O_NOCTTY);
    struct stat st;
    char        byte;
    int         count;
    if (slave < 0 || other_slave < 0 || fstat(slave, &st) != 0 || !S_ISCHR(st.st_mode) ||
        !isatty(slave) || read(master, &byte, 1) != -1 || errno != EAGAIN ||
        !send_bytes(master, "ab", 2) || events(slave, POLLIN, 0) != 0 ||
        events(other_master, POLLIN, 0) != 0 || ioctl(master, FIONREAD, &count) != 0 ||
        count != 2 || !receive_bytes(master, "ab", 2) || !send_bytes(master, "\177c\r", 3) ||
        (events(slave, POLLIN, 0) & POLLIN) == 0 || !receive_bytes(slave, "ac\n", 3) ||
        !receive_bytes(master, "\b \bc\r\n", 6) || !send_bytes(master, "\004", 1) ||
        read(slave, &byte, 1) != 0 || !send_bytes(slave, "out\n", 4) ||
        !receive_bytes(master, "out\r\n", 5)) {
        return 12;
    }
    if (close(other_slave) != 0 || (events(other_master, POLLIN, 0) & POLLHUP) == 0 ||
        read(other_master, &byte, 1) != -1 || errno != EIO || close(other_master) != 0) {
        return 13;
    }

    int notification[2];
    int command[2];
    if (pipe(notification) != 0 || pipe(command) != 0) {
        return 14;
    }
    pid_t child = fork();
    if (child == 0) {
        close(master);
        close(notification[0]);
        close(command[1]);
        _exit(check_session(slave, notification[1], command[0]));
    }
    close(notification[1]);
    close(command[0]);
    close(slave);
    struct winsize dimensions = {20, 52, 624, 340};
    if (child < 0 || !receive_bytes(notification[0], "S", 1) ||
        ioctl(master, TIOCSWINSZ, &dimensions) != 0 || !receive_bytes(notification[0], "W", 1) ||
        close(master) != 0 || !send_bytes(command[1], "H", 1)) {
        return 15;
    }
    int status;
    if (waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return 16;
    }
    return 0;
}

static int draw_screen(void) {
    static const char screen[] =
        "\033[2J\033[HRESTORED\033[?1049h\033[2J\033[3;7H\033[32mMiniOS\033[0m\033[?25l";
    struct winsize dimensions;
    struct termios mode;
    if (!isatty(STDIN_FILENO) || ioctl(STDIN_FILENO, TIOCGWINSZ, &dimensions) != 0 ||
        dimensions.ws_row < 3 || dimensions.ws_col < 12 || tcgetattr(STDIN_FILENO, &mode) != 0) {
        return 1;
    }
    mode.c_lflag &= ~(ICANON | ECHO);
    mode.c_cc[VMIN]         = 1;
    mode.c_cc[VTIME]        = 0;
    int               valid = tcsetattr(STDIN_FILENO, TCSANOW, &mode) == 0 &&
                              send_bytes(STDOUT_FILENO, screen, sizeof(screen) - 1) &&
                              receive_bytes(STDIN_FILENO, "\033[A", 3);
    static const char end[] = "\033[0m\033[?1049l\033[?25h\033[4;1H";
    return !valid || !send_bytes(STDOUT_FILENO, end, sizeof(end) - 1);
}

static int wait_for_tab_file(const char* path) {
    const struct timespec delay = {0, 10000000};
    for (unsigned retry = 0; retry < 1000; ++retry) {
        int fd = open(path, O_RDONLY);
        if (fd >= 0) {
            return close(fd) == 0;
        }
        nanosleep(&delay, 0);
    }
    return 0;
}

static int send_tab_text(const char* text, size_t size) {
    while (size != 0) {
        ssize_t written = write(STDOUT_FILENO, text, size);
        if (written <= 0) {
            return 0;
        }
        text += written;
        size -= (size_t)written;
    }
    return 1;
}

static int stream_to_tab(void) {
    static const char line[]    = "background tab output\n";
    static const char history[] = "\033[32mHISTORY\033[0m\n";
    static const char live[]    = "\033[31mLIVE\033[0m\n";
    if (!wait_for_tab_file("/tab-go")) {
        return 1;
    }
    for (unsigned row = 0; row < 256; ++row) {
        if (row == 226 && !send_tab_text(history, sizeof(history) - 1)) {
            return 1;
        }
        if (!send_tab_text(line, sizeof(line) - 1)) {
            return 1;
        }
    }
    if (!send_tab_text(live, sizeof(live) - 1)) {
        return 1;
    }
    int fd = open("/tab-ready", O_WRONLY | O_CREAT, 0600);
    return fd < 0 || close(fd) != 0;
}

static int run(int argc, char** argv) {
    if (argc == 2) {
        if (argv[1][0] == 's') {
            return argv[1][1] == 'c' ? draw_screen() : stream_to_tab();
        }
        if (argv[1][0] == 'w') {
            static const char complete[] = "\033[36mCOMPLETE\033[0m\n";
            return !wait_for_tab_file("/tab-ready") ||
                   !send_tab_text(complete, sizeof(complete) - 1);
        }
    }
    int               status = check_pair();
    static const char pass[] = "pty: allocation, isolation, termios, window signal and hangup OK\n";
    char              fail[] = "pty: failed 00\n";
    if (status == 0) {
        return !send_bytes(STDOUT_FILENO, pass, sizeof(pass) - 1);
    }
    fail[12] = (char)('0' + status / 10);
    fail[13] = (char)('0' + status % 10);
    send_bytes(STDOUT_FILENO, fail, sizeof(fail) - 1);
    return status;
}

#if defined(MINIOS_NATIVE_POSIX)
_Noreturn void _start(int argc, char** argv, char** environment) {
    (void)environment;
    _exit(run(argc, argv));
}
#else
int main(int argc, char** argv) {
    return run(argc, argv);
}
#endif
