/**
 * @file mount.c
 * @brief Exercise attachment, rollback and persistence across independent boots.
 */

#include <stdint.h>
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/stdio.h"
#include "user/include/sys/mount.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/mman.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#define CHECK(condition)     \
    do {                     \
        if (!(condition))    \
            _exit(__LINE__); \
    } while (0)

static unsigned char data[4096];

static void CheckData(unsigned char first) {
    int fd = open("/mnt/link", O_RDONLY);
    CHECK(fd >= 0 && read(fd, data, sizeof(data)) == sizeof(data));
    CHECK(data[0] == first);
    for (unsigned i = 1; i < sizeof(data); ++i) {
        CHECK(data[i] == (unsigned char)i);
    }
    CHECK(!close(fd));
}

static void Attach(void) {
    CHECK(!mount("/image", "/mnt", "minivol", 0, 0));
}

static void Populate(void) {
    struct stat base, volume;
    CHECK(!mkdir("/mnt", 0755) && !mkdir("/temp", 0755));
    int fd = open("/image", O_CREAT | O_RDWR, 0600);
    CHECK(fd >= 0 && mount("/image", "/mnt", "minivol", 0, 0) == -1 && errno == EBUSY);
    CHECK(!close(fd) && !stat("/mnt", &base));
    CHECK(mount(0, "/mnt", "unknown", 0, 0) == -1 && errno == ENODEV);
    CHECK(mount(0, "/mnt", "tmpfs", 1, 0) == -1 && errno == ENOTSUP);
    CHECK(mount(0, "/mnt", (const char*)1, 0, 0) == -1 && errno == EFAULT);
    CHECK(!mkdir("/mnt/occupied", 0700));
    CHECK(mount(0, "/mnt", "tmpfs", 0, 0) == -1 && errno == ENOTEMPTY);
    CHECK(!rmdir("/mnt/occupied"));
    Attach();
    CHECK(open("/image", O_RDWR) == -1 && errno == EBUSY);
    CHECK(unlink("/image") == -1 && errno == EBUSY);
    CHECK(truncate("/image", 0) == -1 && errno == EBUSY);
    CHECK(rmdir("/mnt") == -1 && errno == EBUSY);
    CHECK(!mkdir("/mnt/sub", 0700));
    CHECK(!stat("/mnt/sub", &volume) && volume.st_dev != base.st_dev);
    CHECK(rename("/mnt/sub", "/out") == -1 && errno == EXDEV);
    CHECK(!mount(0, "/mnt/sub", "tmpfs", 0, 0));
    CHECK(umount("/mnt") == -1 && errno == EBUSY);
    CHECK(!chdir("/mnt/sub") && umount("/mnt/sub") == -1 && errno == EBUSY);
    CHECK(!chdir("/") && !umount("/mnt/sub"));
    fd = open("/mnt/sub/data", O_CREAT | O_RDWR, 0600);
    CHECK(fd >= 0 && umount("/mnt") == -1 && errno == EBUSY);
    for (unsigned i = 0; i < sizeof(data); ++i) {
        data[i] = (unsigned char)i;
    }
    CHECK(write(fd, data, sizeof(data)) == sizeof(data));
    CHECK(!symlink("sub/data", "/mnt/link"));
    unsigned char* map = mmap(0, sizeof(data), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK(map != MAP_FAILED && !close(fd));
    CHECK(umount("/mnt") == -1 && errno == EBUSY);
    map[0] = 37;
    CHECK(!msync(map, sizeof(data), MS_SYNC) && !munmap(map, sizeof(data)));
    CHECK(!umount("/mnt") && stat("/mnt/sub", &volume) == -1 && errno == ENOENT);
    fd = open("/image", O_RDWR);
    unsigned char byte;
    CHECK(fd >= 0 && pread(fd, &byte, 1, 8) == 1);
    byte ^= 1;
    CHECK(pwrite(fd, &byte, 1, 8) == 1 && !close(fd));
    CHECK(mount("/image", "/mnt", "minivol", 0, 0) == -1 && errno == EINVAL);
    CHECK(stat("/mnt/sub", &volume) == -1 && errno == ENOENT);
    byte ^= 1;
    fd = open("/image", O_RDWR);
    CHECK(fd >= 0 && pwrite(fd, &byte, 1, 8) == 1 && !close(fd));
    Attach();
    CheckData(37);
    CHECK(umount2("/mnt", 1) == -1 && errno == ENOTSUP);
    CHECK(mount("/image", "/temp", "minivol", 0, 0) == -1 && errno == EBUSY);
    fd = open("/second", O_CREAT | O_RDWR, 0600);
    CHECK(fd >= 0 && !close(fd) && !mount("/second", "/temp", "minivol", 0, 0));
    fd = open("/temp/item", O_CREAT | O_RDWR, 0600);
    CHECK(fd >= 0 && write(fd, "abc", 3) == 3 && !close(fd));
    CHECK(!umount("/temp") && !mount("/second", "/temp", "minivol", 0, 0));
    fd = open("/temp/item", O_RDONLY);
    CHECK(fd >= 0 && read(fd, data, 3) == 3 && data[0] == 'a' && data[2] == 'c');
    CHECK(!close(fd) && !umount("/temp"));
    CheckData(37);
    fd = open("/mnt/full", O_CREAT | O_RDWR, 0600);
    CHECK(fd >= 0 && !ftruncate(fd, 132 * 1024));
    CHECK(fsync(fd) == -1 && errno == ENOSPC && !close(fd));
    CHECK(umount("/mnt") == -1 && errno == ENOSPC);
    CheckData(37);
    CHECK(!unlink("/mnt/full"));
    fd   = open("/mnt/link", O_RDWR);
    byte = 58;
    CHECK(fd >= 0 && pwrite(fd, &byte, 1, 0) == 1 && !fsync(fd) && !close(fd));
}

static uint64_t Now(void) {
    struct timespec value;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &value));
    return value.tv_sec * 1000000000ull + value.tv_nsec;
}

static void Measure(int persistent) {
    for (unsigned batch = 0; batch < 5; ++batch) {
        uint64_t start = Now();
        for (unsigned i = 0; i < 32; ++i) {
            if (persistent) {
                Attach();
                CheckData(58);
                CHECK(!umount("/mnt"));
            } else {
                CHECK(!mount(0, "/temp", "tmpfs", 0, 0));
                int fd = open("/temp/file", O_RDWR | O_CREAT | O_EXCL, 0600);
                CHECK(fd >= 0 && write(fd, data, sizeof(data)) == sizeof(data));
                CHECK(pread(fd, data, sizeof(data), 0) == sizeof(data) && data[0] == 58);
                CHECK(!close(fd) && !umount("/temp"));
            }
        }
        uint64_t elapsed = (Now() - start) / 32;
        char     digits[22];
        unsigned end  = sizeof(digits);
        digits[--end] = '\n';
        do {
            digits[--end] = '0' + elapsed % 10;
            elapsed /= 10;
        } while (elapsed);
        CHECK(write(1, digits + end, sizeof(digits) - end) == (ssize_t)(sizeof(digits) - end));
    }
}

_Noreturn void _start(void) {
    struct stat info;
    if (stat("/image", &info) < 0) {
        CHECK(errno == ENOENT);
        Populate();
    } else {
        CHECK(stat("/mnt/link", &info) == -1 && errno == ENOENT);
        Measure(1);
        Measure(0);
    }
    _exit(0);
}
