/**
 * @file thread-terminal.cc
 * @brief Exercises terminal state, session ownership and blocking I/O on every native ABI.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/limits.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/signal.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/ioctl.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/uio.h"
#include "user/include/sys/wait.h"
#include "user/include/termios.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

namespace {

constexpr int                   kOpen = O_RDWR | O_NOCTTY;
constinit volatile sig_atomic_t g_windows{};
constinit volatile sig_atomic_t g_interrupt{};

/**
 * @brief Counts delivered notifications without performing I/O from a handler.
 * @param number Window change or terminal interrupt signal.
 */
void Record(int number) noexcept {
    if (number == SIGWINCH) {
        g_windows = g_windows + 1;
    } else if (number == SIGINT) {
        g_interrupt = 1;
    }
}

/**
 * @brief Checks serial aliases, invalid descriptors and independent open descriptions.
 */
void Console() noexcept {
    char    name[TTY_NAME_MAX]{};
    int     descriptors[2];
    winsize geometry{};
    if (sysconf(_SC_TTY_NAME_MAX) != TTY_NAME_MAX || !isatty(0) || !isatty(1) || !isatty(2) ||
        isatty(-1) || errno != EBADF || ttyname(-1) || errno != EBADF ||
        ttyname_r(1, name, sizeof(name)) || strcmp(name, "/dev/console") ||
        tcgetpgrp(0) != getpgrp() || tcgetsid(0) != getsid(0) || tcgetwinsize(0, &geometry) ||
        !geometry.ws_row || !geometry.ws_col || tcdrain(1)) {
        _exit(101);
    }

    const int tty     = open("/dev/tty", kOpen | O_NONBLOCK);
    const int console = open(name, kOpen);
    if (tty < 0 || console < 0 || tcgetpgrp(tty) != getpgrp() || !isatty(console) ||
        !(fcntl(tty, F_GETFL) & O_NONBLOCK) || (fcntl(0, F_GETFL) & O_NONBLOCK) ||
        (fcntl(console, F_GETFL) & O_NONBLOCK) || tcsetpgrp(tty, 0) != -1 || errno != EINVAL ||
        tcsetpgrp(tty, 999999) != -1 || errno != EPERM || tcsetpgrp(tty, getpgrp()) || close(tty) ||
        close(console) || pipe(descriptors)) {
        _exit(102);
    }
    const int fd = descriptors[0];
    if (isatty(fd) || errno != ENOTTY || ttyname_r(fd, name, sizeof(name)) != ENOTTY ||
        ptsname_r(fd, name, sizeof(name)) != ENOTTY || grantpt(fd) != -1 || errno != EINVAL ||
        unlockpt(fd) != -1 || errno != EINVAL || tcgetwinsize(fd, &geometry) != -1 ||
        errno != ENOTTY || tcsetwinsize(fd, &geometry) != -1 || errno != ENOTTY ||
        tcflow(fd, TCOOFF) != -1 || errno != ENOTTY || close(fd) || close(descriptors[1])) {
        _exit(103);
    }
}

/**
 * @brief Checks foreground transfer, stop and resume, and blocked background reads.
 */
void Background() noexcept {
    const pid_t leader = getpgrp();
    const pid_t pid    = fork();
    if (!pid) {
        winsize size{};
        if (setpgid(0, 0) || tcgetwinsize(0, &size) || tcsetwinsize(0, &size) ||
            tcgetpgrp(0) != getpgrp() || tcsetpgrp(0, leader)) {
            _exit(1);
        }
        sigset_t block{}, saved{};
        char     byte{};
        if (sigemptyset(&block) || sigaddset(&block, SIGTTIN) ||
            sigprocmask(SIG_BLOCK, &block, &saved) || read(0, &byte, 1) != -1 || errno != EIO ||
            sigprocmask(SIG_SETMASK, &saved, nullptr)) {
            _exit(2);
        }
        static_cast<void>(read(0, &byte, 1));
        _exit(3);
    }
    int status = -1;
    if (pid < 0 || waitpid(pid, &status, WUNTRACED) != pid || !WIFSTOPPED(status) ||
        WSTOPSIG(status) != SIGTTOU || tcsetpgrp(0, pid) || kill(pid, SIGCONT)) {
        _exit(145);
    }
    if (waitpid(pid, &status, WUNTRACED) != pid || !WIFSTOPPED(status) ||
        WSTOPSIG(status) != SIGTTIN || tcgetpgrp(0) != leader) {
        _exit(146);
    }
    if (kill(pid, SIGKILL) || waitpid(pid, &status, 0) != pid || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGKILL) {
        _exit(147);
    }
}

/**
 * @brief Tests fork exclusions, failed opens, reuse of a locked unit and descriptor exhaustion.
 */
void Lifetime() noexcept {
    if (posix_openpt(O_RDONLY) != -1 || errno != EINVAL || grantpt(-1) != -1 || errno != EBADF ||
        unlockpt(-1) != -1 || errno != EBADF || ptsname(-1) || errno != EBADF) {
        _exit(104);
    }
    const int   master = posix_openpt(kOpen | O_CLOEXEC | O_CLOFORK | O_NONBLOCK);
    char        name[TTY_NAME_MAX]{};
    char        tiny[] = "ok";
    struct stat info{};
    errno = EDOM;
    if (master < 0 || fcntl(master, F_GETFD) != (FD_CLOEXEC | FD_CLOFORK) || !isatty(master) ||
        !(fcntl(master, F_GETFL) & O_NONBLOCK) || ptsname_r(-1, name, sizeof(name)) != EBADF ||
        errno != EDOM || ptsname_r(master, nullptr, sizeof(name)) != EINVAL ||
        ptsname_r(master, tiny, sizeof(tiny)) != ERANGE ||
        ttyname_r(master, tiny, sizeof(tiny)) != ERANGE || strcmp(tiny, "ok") ||
        ptsname_r(master, name, sizeof(name)) || strcmp(name, "/dev/pts/0") ||
        strcmp(ptsname(master), name) || strcmp(ttyname(master), "/dev/ptmx") ||
        open(name, kOpen) != -1 || errno != EIO || stat(name, &info) || !S_ISCHR(info.st_mode) ||
        (info.st_mode & 0777) != 0600) {
        _exit(105);
    }

    const auto pid = fork();
    if (!pid) {
        _exit(fcntl(master, F_GETFD) == -1 && errno == EBADF ? 0 : 1);
    }
    int status = -1;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || status || grantpt(master) ||
        grantpt(master) || stat(name, &info) || (info.st_mode & 0777) != 0620 || info.st_uid ||
        unlockpt(master)) {
        _exit(106);
    }
    const int   slave = open(name, kOpen);
    struct stat actual{};
    if (slave < 0 || fstat(slave, &actual) || actual.st_rdev != info.st_rdev ||
        actual.st_mode != info.st_mode || actual.st_ino != info.st_ino ||
        strcmp(ttyname(slave), name) || tcgetsid(slave) != -1 || errno != ENOTTY) {
        _exit(107);
    }

    const long limit = sysconf(_SC_OPEN_MAX);
    for (int fd = slave + 1; fd < limit; ++fd) {
        if (dup(slave) != fd) {
            _exit(108);
        }
    }
    if (posix_openpt(kOpen) != -1 || errno != EMFILE || open(name, kOpen) != -1 ||
        errno != EMFILE || close(limit - 1)) {
        _exit(109);
    }
    const int second = posix_openpt(kOpen);
    if (second != limit - 1 || strcmp(ptsname(second), "/dev/pts/1") || close(second)) {
        _exit(110);
    }
    for (int fd = slave; fd < limit - 1; ++fd) {
        if (close(fd)) {
            _exit(111);
        }
    }
    pollfd event{master, POLLIN, 0};
    if (poll(&event, 1, 0) != 1 || !(event.revents & POLLHUP)) {
        _exit(112);
    }
    if (close(master) || open(name, kOpen) != -1 || errno != ENOENT) {
        _exit(142);
    }
    if (stat(name, &info) != -1 || errno != ENOENT) {
        _exit(143);
    }
}

/**
 * @brief Verifies partial settings, rejected changes, preserved queues and output translation.
 * @param master Peer collecting output.
 * @param slave Endpoint whose modes can be changed.
 */
void PartialSettings(int master, int slave) noexcept {
    termios saved{}, actual{};
    if (tcgetattr(0, &saved)) {
        _exit(157);
    }
    termios mode = saved;
    if (cfsetospeed(&mode, B9600) || tcsetattr(0, TCSANOW, &mode) != -1 || errno != EINVAL) {
        _exit(158);
    }
    mode.c_iflag ^= ISTRIP;
    if (tcsetattr(0, TCSANOW, &mode) || tcgetattr(0, &actual) || actual.c_iflag != mode.c_iflag ||
        actual.c_cflag != saved.c_cflag || cfgetospeed(&mode) != B9600 ||
        tcsetattr(0, TCSANOW, &saved) || tcgetattr(slave, &saved)) {
        _exit(159);
    }

    mode = saved;
    mode.c_oflag |= OCRNL | ONLCR | OPOST;
    mode.c_lflag &= ~ECHO;
    mode.c_cflag |= PARENB;
    if (tcsetattr(slave, TCSANOW, &mode) || tcgetattr(slave, &actual) ||
        actual.c_oflag != mode.c_oflag || actual.c_cflag != saved.c_cflag ||
        actual.c_lflag != mode.c_lflag || write(master, "q\n", 2) != 2 ||
        tcsetattr(slave, TCSAFLUSH, &mode) != -1 || errno != EINVAL) {
        _exit(160);
    }
    char data[4]{};
    if (read(slave, data, 2) != 2 || memcmp(data, "q\n", 2) || write(slave, "\r\n", 2) != 2 ||
        read(master, data, 3) != 3 || memcmp(data, "\n\r\n", 3) ||
        tcsetattr(slave, TCSANOW, &saved)) {
        _exit(161);
    }
}

/**
 * @brief Checks canonical record boundaries, translations, queue policy and failure rollback.
 * @param master Terminal input source.
 * @param slave Terminal reader and settings owner.
 */
void Lines(int master, int slave) noexcept {
    termios initial{}, mode{};
    if (tcgetattr(slave, &initial) || !(initial.c_lflag & ICANON) ||
        tcgetattr(slave, nullptr) != -1 || errno != EFAULT ||
        tcsetattr(slave, TCSANOW, nullptr) != -1 || errno != EFAULT ||
        tcsetattr(slave, -1, &initial) != -1 || errno != EINVAL || tcflush(slave, 3) != -1 ||
        errno != EINVAL || tcflow(slave, -1) != -1 || errno != EINVAL) {
        _exit(113);
    }

    mode = initial;
    mode.c_lflag &= ~ECHO;
    const auto control = mode.c_cflag;
    if (cfsetospeed(&mode, 99) != -1 || errno != EINVAL || cfsetispeed(&mode, 99) != -1 ||
        errno != EINVAL || mode.c_cflag != control || cfsetospeed(&mode, B9600) ||
        cfsetispeed(&mode, B4800) || cfgetispeed(&mode) != B4800 || cfgetospeed(&mode) != B9600 ||
        tcsetattr(slave, TCSADRAIN, &mode) || tcgetattr(slave, &mode) ||
        cfgetispeed(&mode) != B4800 || cfgetospeed(&mode) != B9600 || cfsetispeed(&mode, B0) ||
        cfgetispeed(&mode) != B9600) {
        _exit(114);
    }
    char   data[16]{};
    pollfd event{slave, POLLIN, 0};
    iovec  vector[]{
        {   data, 1},
        {nullptr, 4}
    };
    int ready = 0;
    if (write(master, "ab\177c", 4) != 4 || poll(&event, 1, 0) || write(master, "\rx\n", 3) != 3 ||
        poll(&event, 1, 0) != 1 || ioctl(slave, FIONREAD, &ready) || ready != 5 ||
        readv(slave, vector, 2) != -1 || errno != EFAULT || data[0]) {
        _exit(115);
    }
    vector[1].iov_base = data + 1;
    if (readv(slave, vector, 2) != 3 || memcmp(data, "ac\n", 3) ||
        read(slave, data, sizeof(data)) != 2 || memcmp(data, "x\n", 2) ||
        write(master, "\004", 1) != 1 || read(slave, data, sizeof(data)) ||
        write(master, "discard", 7) != 7 || tcsetattr(slave, TCSAFLUSH, &mode) ||
        write(master, "z\n", 2) != 2 || read(slave, data, sizeof(data)) != 2 || data[0] != 'z') {
        _exit(116);
    }
    if (write(slave, "a\n", 2) != 2 || tcdrain(slave) || read(master, data, 3) != 3 ||
        memcmp(data, "a\r\n", 3) || write(master, "b\n", 2) != 2 || write(slave, "c", 1) != 1 ||
        tcflush(slave, TCIOFLUSH) || poll(&event, 1, 0) || ioctl(master, FIONREAD, &ready) ||
        ready) {
        _exit(117);
    }
}

/**
 * @brief Checks explicit flow control, software start and stop bytes and nonblocking output.
 * @param master Peer used to exchange control characters.
 * @param slave Open read/write endpoint.
 */
void Flow(int master, int slave) noexcept {
    char      value{};
    pollfd    event{slave, POLLOUT, 0};
    const int copy = dup(slave);
    termios   mode{};
    if (copy < 0 || fcntl(slave, F_SETFL, O_NONBLOCK) || tcflow(copy, TCOOFF) ||
        write(slave, "a", 1) != -1 || errno != EAGAIN || poll(&event, 1, 0) ||
        tcflow(copy, TCOON) || poll(&event, 1, 0) != 1 || tcgetattr(slave, &mode)) {
        _exit(118);
    }
    mode.c_iflag |= IXON;
    if (tcsetattr(slave, TCSANOW, &mode) || tcflow(slave, TCIOFF) || read(master, &value, 1) != 1 ||
        value != mode.c_cc[VSTOP] || write(master, &value, 1) != 1 || poll(&event, 1, 0) ||
        tcflow(slave, TCION) || read(master, &value, 1) != 1 || value != mode.c_cc[VSTART] ||
        write(master, &value, 1) != 1 || poll(&event, 1, 0) != 1 || write(slave, "d", 1) != 1 ||
        read(master, &value, 1) != 1 || value != 'd' || fcntl(copy, F_SETFL, 0) || close(copy)) {
        _exit(119);
    }
}

/**
 * @brief Waits on an empty line so a competing thread can cancel the operation.
 * @param value Pointer to the slave descriptor.
 * @return A non-null failure marker on unexpected completion.
 */
void* Reader(void* value) noexcept {
    char byte{};
    static_cast<void>(read(*static_cast<int*>(value), &byte, 1));
    return value;
}

/**
 * @brief Releases a stopped writer from another thread.
 * @param value Pointer to the slave descriptor.
 * @return Null on success or the input pointer on error.
 */
void* Resume(void* value) noexcept {
    constexpr timespec delay{0, 3000000};
    return nanosleep(&delay, nullptr) || tcflow(*static_cast<int*>(value), TCOON) ? value : nullptr;
}

/**
 * @brief Verifies cancellation, deferred wakeup and noncanonical completion thresholds.
 * @param master Master endpoint.
 * @param slave Slave endpoint.
 */
void Blocking(int master, int slave) noexcept {
    pthread_t          peer{};
    void*              result = nullptr;
    constexpr timespec delay{0, 3000000};
    if (pthread_create(&peer, nullptr, Reader, &slave) || nanosleep(&delay, nullptr) ||
        pthread_cancel(peer) || pthread_join(peer, &result) || result != PTHREAD_CANCELED) {
        _exit(120);
    }
    char data[4]{};
    if (tcflow(slave, TCOOFF) || pthread_create(&peer, nullptr, Resume, &slave) ||
        write(slave, "r", 1) != 1 || pthread_join(peer, &result) || result ||
        read(master, data, 1) != 1 || data[0] != 'r') {
        _exit(121);
    }
    termios mode{};
    if (tcgetattr(slave, &mode)) {
        _exit(122);
    }
    mode.c_lflag &= ~ICANON;
    mode.c_cc[VMIN]  = 0;
    mode.c_cc[VTIME] = 0;
    if (tcsetattr(slave, TCSANOW, &mode) || read(slave, data, sizeof(data))) {
        _exit(123);
    }
    mode.c_cc[VTIME] = 1;
    timespec start{}, stop{};
    if (tcsetattr(slave, TCSANOW, &mode) || clock_gettime(CLOCK_MONOTONIC, &start) ||
        read(slave, data, sizeof(data)) || clock_gettime(CLOCK_MONOTONIC, &stop) ||
        (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec < 90000000) {
        _exit(125);
    }
    mode.c_cc[VMIN] = 3;
    if (tcsetattr(slave, TCSANOW, &mode) || write(master, "uv", 2) != 2 ||
        read(slave, data, sizeof(data)) != 2 || memcmp(data, "uv", 2)) {
        _exit(126);
    }
}

/**
 * @brief Checks controlling terminal ownership and delivery of exactly one resize signal.
 * @param master Peer held by the parent.
 * @param slave Open slave without an initial controlling session.
 */
void Session(int master, int slave) noexcept {
    int notification[2];
    if (pipe(notification)) {
        _exit(127);
    }
    const auto pid = fork();
    if (!pid) {
        struct sigaction action{};
        action.sa_handler = Record;
        if (close(notification[0]) || close(master) || setsid() != getpid() || tcgetsid(0) != -1 ||
            errno != ENOTTY || ioctl(slave, TIOCSCTTY, 0) || tcgetsid(slave) != getpid() ||
            tcgetpgrp(slave) != getpgrp() || sigaction(SIGWINCH, &action, nullptr) ||
            sigaction(SIGINT, &action, nullptr)) {
            _exit(1);
        }
        sigset_t mask{}, previous{};
        if (sigemptyset(&mask) || sigaddset(&mask, SIGWINCH) || sigaddset(&mask, SIGINT) ||
            sigprocmask(SIG_BLOCK, &mask, &previous)) {
            _exit(4);
        }
        const int tty = open("/dev/tty", kOpen);
        if (tty < 0 || tcgetsid(tty) != getpid() || close(tty) ||
            write(notification[1], "s", 1) != 1) {
            _exit(2);
        }
        while (!g_windows) {
            sigsuspend(&previous);
        }
        if (write(notification[1], "w", 1) != 1) {
            _exit(5);
        }
        while (!g_interrupt) {
            sigsuspend(&previous);
        }
        sigset_t pending{};
        if (sigpending(&pending) || sigismember(&pending, SIGWINCH)) {
            _exit(6);
        }
        winsize geometry{};
        _exit(
            g_windows == 1 && g_interrupt && !tcgetwinsize(slave, &geometry) &&
                    geometry.ws_col == 105 && geometry.ws_row == 41
                ? 0
                : 3);
    }
    char    byte{};
    winsize geometry{};
    if (pid < 0 || close(notification[1]) || read(notification[0], &byte, 1) != 1 || byte != 's' ||
        tcgetwinsize(master, &geometry) || tcsetwinsize(master, nullptr) != -1 || errno != EFAULT) {
        _exit(128);
    }
    pid_t session{};
    if (tcgetsid(master) != -1 || errno != ENOTTY || tcgetpgrp(master) != -1 || errno != ENOTTY ||
        tcsetpgrp(master, pid) != -1 || errno != ENOTTY || tcgetpgrp(slave) != -1 ||
        errno != ENOTTY || ioctl(master, TIOCGSID, &session) || session != pid) {
        _exit(148);
    }
    geometry.ws_col = 105;
    geometry.ws_row = 41;
    if (tcsetwinsize(master, &geometry) || read(notification[0], &byte, 1) != 1 || byte != 'w' ||
        close(notification[0]) || tcsetwinsize(master, &geometry) ||
        write(master, "\003", 1) != 1) {
        _exit(129);
    }
    int status = -1;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status)) {
        _exit(144);
    }
    if (status) {
        _exit(150 + WEXITSTATUS(status));
    }
    if (tcgetsid(slave) != -1 || errno != ENOTTY) {
        _exit(130);
    }
}

/**
 * @brief Measures complete open, configuration, transfer and final close cycles.
 */
void Measure() noexcept {
    timespec start{}, stop{};
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(131);
    }
    for (unsigned i = 0; i < 64; ++i) {
        const int master = posix_openpt(kOpen);
        char      path[TTY_NAME_MAX]{};
        if (master < 0 || grantpt(master) || unlockpt(master) ||
            ptsname_r(master, path, sizeof(path))) {
            _exit(132);
        }
        const int slave = open(path, kOpen);
        termios   mode{};
        char      data[2]{};
        if (slave < 0 || tcgetattr(slave, &mode)) {
            _exit(133);
        }
        mode.c_lflag &= ~ECHO;
        if (tcsetattr(slave, TCSANOW, &mode) || write(master, "a\n", 2) != 2 ||
            read(slave, data, 2) != 2 || memcmp(data, "a\n", 2) || close(slave) || close(master)) {
            _exit(134);
        }
    }
    if (clock_gettime(CLOCK_MONOTONIC, &stop)) {
        _exit(135);
    }
    const auto elapsed = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (elapsed < 64 || elapsed > UINT32_MAX) {
        _exit(136);
    }
    const auto average = static_cast<unsigned>(elapsed) / 64;
    char       text[]  = "terminal 00000000\n";
    for (unsigned i = 0; i < 8; ++i) {
        text[9 + i] = "0123456789abcdef"[(average >> (28 - 4 * i)) & 15];
    }
    if (write(1, text, sizeof(text) - 1) != sizeof(text) - 1) {
        _exit(137);
    }
}

}  // namespace

/**
 * @brief Drives all terminal scenarios using only public native headers.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Console();
    Background();
    Lifetime();
    const int master = posix_openpt(kOpen);
    if (master < 0 || grantpt(master) || unlockpt(master)) {
        _exit(138);
    }
    const int slave = ioctl(master, TIOCGPTPEER, kOpen);
    if (slave < 0) {
        _exit(139);
    }
    PartialSettings(master, slave);
    Lines(master, slave);
    Flow(master, slave);
    Session(master, slave);
    Blocking(master, slave);
    if (close(master)) {
        _exit(140);
    }
    char value{};
    if (read(slave, &value, 1) || write(slave, "x", 1) != -1 || errno != EIO || close(slave)) {
        _exit(141);
    }
    Measure();
    _exit(70);
}
