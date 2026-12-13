/**
 * @file media-file.cc
 * @brief Native raw-volume read, overwrite, synchronization and reopen checks.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/sys/stat.h"
#include "user/include/unistd.h"

namespace {

/**
 * @brief Replaces a range straddling two sectors and validates untouched neighbors.
 * @return Zero on success or the first failing stage.
 */
int Exercise() noexcept {
    constexpr char kPath[] = "/media/docs/volume-test.bin";
    if (open("/media/docs/missing.bin", O_RDONLY) != -1 || errno != ENOENT) {
        return 11;
    }

    const int fd = open(kPath, O_RDWR);
    if (fd < 0) {
        return errno;
    }
    struct stat named{}, opened{};
    if (stat(kPath, &named) || fstat(fd, &opened) || !S_ISREG(named.st_mode) || !named.st_dev ||
        named.st_dev != opened.st_dev || named.st_ino != opened.st_ino ||
        named.st_size != opened.st_size || (opened.st_size != 8192 && opened.st_size != 286720) ||
        lstat(kPath, &named) || named.st_size != opened.st_size) {
        return 19;
    }
    char bytes[8]{};
    if (lseek(fd, 4092, SEEK_SET) != 4092 || read(fd, bytes, 8) != 8 || bytes[0] != 'a' ||
        bytes[7] != 'a') {
        return 12;
    }
    if (lseek(fd, -6, SEEK_CUR) != 4094 || write(fd, "done", 4) != 4 || fsync(fd)) {
        return 13;
    }
    if (pwrite(fd, "test", 4, 4094) != 4 || fdatasync(fd) || pread(fd, bytes, 4, 4094) != 4 ||
        bytes[0] != 't' || bytes[1] != 'e' || bytes[2] != 's' || bytes[3] != 't' ||
        pwrite(fd, "done", 4, 4094) != 4 || fdatasync(fd) || lseek(fd, 0, SEEK_CUR) != 4098) {
        return 18;
    }
    const auto end = lseek(fd, -1, SEEK_END);
    if (end == 286719 && (lseek(fd, 275454, SEEK_SET) != 275454 || write(fd, "done", 4) != 4 ||
                          fsync(fd) || lseek(fd, -1, SEEK_END) != end)) {
        return 17;
    }
    if ((end != 8191 && end != 286719) || write(fd, "ab", 2) != -1 || errno != ENOSPC ||
        close(fd)) {
        return 14;
    }

    const int reader = open(kPath, O_RDONLY);
    if (reader < 0 || write(reader, "x", 1) != -1 || errno != EBADF ||
        lseek(reader, 4092, SEEK_SET) != 4092 || read(reader, bytes, 8) != 8 || close(reader)) {
        return 15;
    }
    for (unsigned i = 0; i < 8; ++i) {
        if (bytes[i] != "aadoneaa"[i]) {
            return 16;
        }
    }
    return 0;
}

}  // namespace

/**
 * @brief Reports the test status to the kernel monitor.
 */
extern "C" [[noreturn]] void _start() noexcept {
    _exit(Exercise());
}
