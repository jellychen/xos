/**
 * @file terminal-cycle.cc
 * @brief Measures fully checked pseudoterminal lifetimes, line processing and flow control.
 */

#ifdef MINIOS_NATIVE_POSIX
#include "user/include/fcntl.h"
#include "user/include/stdlib.h"
#include "user/include/sys/ioctl.h"
#include "user/include/termios.h"
#include "user/include/unistd.h"
#else
#include <fcntl.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace {

constexpr int kFlags   = O_RDWR | O_NOCTTY | O_CLOEXEC;
constinit int g_master = -1;
constinit int g_slave  = -1;

/**
 * @brief Opens both endpoints by name, disabling echo for checked input delivery.
 */
void OpenLine() noexcept {
    g_master = posix_openpt(kFlags);
    char path[32]{};
    if (g_master < 0 || grantpt(g_master) || unlockpt(g_master) ||
        ptsname_r(g_master, path, sizeof(path))) {
        _exit(145);
    }
    g_slave = open(path, kFlags);
    termios mode{};
    if (g_slave < 0 || tcgetattr(g_slave, &mode) || !(mode.c_lflag & ICANON)) {
        _exit(146);
    }
    mode.c_lflag &= ~ECHO;
    mode.c_cc[VERASE] = 127;
    if (tcsetattr(g_slave, TCSANOW, &mode)) {
        _exit(147);
    }
}

/**
 * @brief Applies canonical erase and checks the exact resulting line.
 */
void Exchange() noexcept {
    char line[4]{};
    if (write(g_master, "ax\177b\n", 5) != 5 || read(g_slave, line, sizeof(line)) != 3 ||
        line[0] != 'a' || line[1] != 'b' || line[2] != '\n') {
        _exit(148);
    }
}

/**
 * @brief Uses both ends to verify a changed geometry, then restarts output.
 */
void Control() noexcept {
    winsize before{}, after{};
    if (ioctl(g_slave, TIOCGWINSZ, &before)) {
        _exit(149);
    }
    before.ws_col = before.ws_col == 80 ? 81 : 80;
    char byte{};
    if (ioctl(g_master, TIOCSWINSZ, &before) || ioctl(g_slave, TIOCGWINSZ, &after) ||
        after.ws_col != before.ws_col || after.ws_row != before.ws_row || tcflow(g_slave, TCOOFF) ||
        tcflow(g_slave, TCOON) || write(g_slave, "q", 1) != 1 || tcdrain(g_slave) ||
        read(g_master, &byte, 1) != 1 || byte != 'q') {
        _exit(150);
    }
}

/**
 * @brief Releases both device handles before reusing their slots.
 */
void CloseLine() noexcept {
    if (close(g_slave) || close(g_master)) {
        _exit(151);
    }
}

/**
 * @brief Measures a complete transaction including device allocation and final destruction.
 */
void Lifecycle() noexcept {
    OpenLine();
    Exchange();
    CloseLine();
}

}  // namespace

/**
 * @brief Checks the same live byte paths through the native and static runtime interfaces.
 * @param batches Benchmark driver with an explicit batch and warmup count.
 */
extern "C" void MeasureTerminal(
    void (*batches)(const char*, void (*)(), unsigned, unsigned)) noexcept {
#ifndef MINIOS_NATIVE_POSIX
    /*
     * The comparison boot archive provides an empty mount point and no service manager.
     * The native device namespace already resolves the manager and numbered devices.
     */
    struct stat info{};
    if (getpid() == 1 && !stat("/dev/pts", &info) && S_ISDIR(info.st_mode) &&
        mount("devpts", "/dev/pts", "devpts", 0, "ptmxmode=0666")) {
        _exit(152);
    }
#endif
    batches("pty-open-line", Lifecycle, 32, 32);
    OpenLine();
    batches("pty-canonical", Exchange, 128, 128);
    batches("pty-window-flow", Control, 64, 64);
    CloseLine();
}
