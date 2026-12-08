/* Exercise a packed filesystem through user-space POSIX calls and guest reboots. */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/sys/stat.h"
#include "user/include/unistd.h"

#include <stdint.h>

enum {
    kFileSize  = 128 * 1024,
    kArenaSize = 256 * 1024,
    kEntries   = 48
};

static int same(const char* left, const char* right) {
    while (*left && *left == *right) {
        ++left;
        ++right;
    }
    return *left == *right;
}

static void report(const char* text) {
    size_t length = 0;
    while (text[length] != '\0') {
        ++length;
    }
    (void)write(STDOUT_FILENO, text, length);
}

static unsigned char sample(unsigned offset) {
    return (unsigned char)(offset ^ (offset >> 8) ^ (offset >> 16));
}

static void entry_path(char path[], unsigned index) {
    path[5] = '0' + index / 10;
    path[6] = '0' + index % 10;
}

static int populate(void) {
    if (mkdir("/vol", 0700) != 0) {
        return 1;
    }
    const int prefix = open("/vol/prefix", O_CREAT | O_RDWR, 0600);
    const int data   = open("/vol/data", O_CREAT | O_RDWR, 0600);
    if (prefix < 0 || data < 0 || ftruncate(prefix, 7000) != 0 || write(data, "x", 1) != 1 ||
        symlink("data", "/vol/current") != 0) {
        return 2;
    }

    unsigned char chunk[1024];
    for (unsigned offset = 0; offset < kFileSize; offset += sizeof(chunk)) {
        for (unsigned index = 0; index < sizeof(chunk); ++index) {
            chunk[index] = sample(offset + index);
        }
        if (pwrite(data, chunk, sizeof(chunk), offset) != sizeof(chunk)) {
            return 3;
        }
    }

    for (unsigned index = 0; index < kEntries; ++index) {
        char path[] = "/vol/00";
        entry_path(path, index);
        const int entry = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
        if (entry < 0 || close(entry) != 0) {
            return 4;
        }
    }

    unsigned char gap[4] = {1, 1, 1, 1};
    if (ftruncate(prefix, 1) != 0 || pwrite(prefix, "z", 1, 7) != 1 ||
        pread(prefix, gap, sizeof(gap), 2) != sizeof(gap) || gap[0] || gap[1] || gap[2] || gap[3] ||
        pwrite(prefix, (const void*)(uintptr_t)1, 1, 30) != -1 || errno != EFAULT ||
        lseek(prefix, 0, SEEK_END) != 8 || lseek(data, 0, SEEK_CUR) != 1 ||
        unlink("/vol/prefix") != 0 || pread(prefix, gap, 1, 7) != 1 || gap[0] != 'z') {
        return 5;
    }

    const int space = open("/vol/space", O_CREAT | O_RDWR, 0600);
    if (space < 0 || ftruncate(space, kArenaSize) != -1 || errno != ENOSPC ||
        ftruncate(space, kFileSize - 128) != 0) {
        return 6;
    }
    const ssize_t partial = pwrite(space, chunk, sizeof(chunk), kFileSize - 128);
    if (partial <= 0 || partial > 128 || pwrite(space, "x", 1, kFileSize - 128 + partial) != -1 ||
        errno != ENOSPC || pwrite(space, "x", 1, kArenaSize) != -1 || errno != EFBIG ||
        close(space) != 0 || unlink("/vol/space") != 0 || fsync(data) != 0 || close(prefix) != 0 ||
        close(data) != 0) {
        return 7;
    }

    report("fs-capacity: 128 KiB file, 48 entries and space checks passed\n");
    return 0;
}

static int verify(unsigned char first_byte) {
    struct stat status;
    const int   data = open("/vol/current", O_RDONLY);
    if (data < 0 || fstat(data, &status) != 0 || status.st_size != kFileSize ||
        stat("/vol/prefix", &status) != -1 || errno != ENOENT) {
        return 8;
    }
    unsigned char chunk[1024];
    for (unsigned offset = 0; offset < kFileSize; offset += sizeof(chunk)) {
        if (read(data, chunk, sizeof(chunk)) != sizeof(chunk)) {
            return 9;
        }
        for (unsigned index = 0; index < sizeof(chunk); ++index) {
            const unsigned position = offset + index;
            if (chunk[index] != (position == 0 ? first_byte : sample(position))) {
                return 10;
            }
        }
    }
    for (unsigned index = 0; index < kEntries; ++index) {
        char path[] = "/vol/00";
        entry_path(path, index);
        if (stat(path, &status) != 0 || status.st_size != 0) {
            return 11;
        }
    }
    if (close(data) != 0) {
        return 12;
    }
    report(
        first_byte == 0 ? "fs-capacity: recovered generation one\n"
                        : "fs-capacity: recovered generation two\n");
    return 0;
}

static int run(int argc, char** argv) {
    if (argc != 2) {
        return 13;
    }
    if (same(argv[1], "populate")) {
        return populate();
    }
    if (same(argv[1], "update")) {
        const int data = open("/vol/data", O_RDWR);
        if (data < 0 || write(data, "v", 1) != 1 || fsync(data) != 0 || close(data) != 0) {
            return 14;
        }
        report("fs-capacity: committed generation two\n");
        return 0;
    }
    return verify(same(argv[1], "two") ? 'v' : 0);
}

_Noreturn void _start(int argc, char** argv, char** environment) {
    (void)environment;
    const int result = run(argc, argv);
    if (result != 0) {
        char failure[]               = "fs-capacity: failed at stage 00\n";
        failure[sizeof(failure) - 4] = '0' + result / 10;
        failure[sizeof(failure) - 3] = '0' + result % 10;
        report(failure);
    }
    _exit(result);
}
