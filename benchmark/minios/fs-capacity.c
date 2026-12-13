/**
 * @file fs-capacity.c
 * @brief Exercise a packed filesystem through user-space POSIX calls and guest reboots.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/un.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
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

/*
 * Exercise both snapshot slots, visible mapped writes and a delayed pipe read.
 */
static int dirty_pages(int reload) {
    const int fd = open("/dirty", reload ? O_RDONLY : O_CREAT | O_RDWR, 0600);
    if (fd < 0 || (!reload && ftruncate(fd, 32768))) {
        return 15;
    }
    const struct sockaddr_un address  = {.sun_family = AF_UNIX, .sun_path = "/old.sock"};
    const struct sockaddr*   path     = (const struct sockaddr*)&address;
    int                      endpoint = socket(AF_UNIX, SOCK_STREAM, 0);
    if (endpoint < 0) {
        return 41;
    }
    if (!reload && (bind(endpoint, path, sizeof(address)) || listen(endpoint, 1))) {
        return 42;
    }
    if (reload) {
        struct stat info;
        if (stat(address.sun_path, &info) || !S_ISSOCK(info.st_mode) ||
            connect(endpoint, path, sizeof(address)) != -1 || errno != ECONNREFUSED ||
            unlink(address.sun_path) || bind(endpoint, path, sizeof(address)) ||
            unlink(address.sun_path)) {
            return 43;
        }
    }
    if (close(endpoint)) {
        return 44;
    }
    unsigned char byte;
    if (reload) {
        for (unsigned i = 0; i < 8; ++i) {
            if (pread(fd, &byte, 1, i * 4096 + 33) != 1 || byte != 41 + i ||
                pread(fd, &byte, 1, i * 4096 + 4095) != 1 || byte != (i % 2 ? 0 : 91 + i)) {
                return 16;
            }
        }
        report("dirty pages recovered\n");
        return close(fd);
    }
    unsigned char* pages = mmap(0, 32768, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (pages == MAP_FAILED) {
        return 17;
    }
    for (unsigned i = 0; i < 8; ++i) {
        const unsigned offset = i * 4096 + 33;
        if (i % 2) {
            byte = 41 + i;
            if (pwrite(fd, &byte, 1, offset) != 1 || pages[offset] != byte || fsync(fd)) {
                return 18;
            }
        } else {
            pages[offset]          = 41 + i;
            pages[i * 4096 + 4095] = 91 + i;
            if (msync(pages + i * 4096, 4096, MS_SYNC)) {
                return 19;
            }
        }
    }
    if (munmap(pages, 32768) || close(fd)) {
        return 20;
    }
    int pipefd[2];
    if (pipe(pipefd)) {
        return 21;
    }
    for (unsigned i = 0; i < 2048; ++i) {
        if (write(pipefd[1], "a", 1) != 1 || read(pipefd[0], &byte, 1) != 1 || byte != 'a') {
            return 22;
        }
    }
    if (read(-1, &byte, 1) != -1 || errno != EBADF) {
        return 23;
    }
    const pid_t child = fork();
    if (!child) {
        const struct timespec pause = {0, 30000000};
        _exit(nanosleep(&pause, 0) || write(pipefd[1], "b", 1) != 1);
    }
    int status;
    if (child < 0 || close(pipefd[1]) || read(pipefd[0], &byte, 1) != 1 || byte != 'b' ||
        waitpid(child, &status, 0) != child || status || close(pipefd[0])) {
        return 24;
    }
    report("dirty pages committed\n");
    return 0;
}

static int run(int argc, char** argv) {
    if (argc != 2) {
        return 13;
    }
    if (same(argv[1], "dirty") || same(argv[1], "reload")) {
        return dirty_pages(same(argv[1], "reload"));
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
