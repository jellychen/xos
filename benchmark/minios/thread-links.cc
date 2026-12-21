/**
 * @file thread-links.cc
 * @brief Exercises symbolic links through each native user ABI and filesystem.
 */

#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/limits.h"
#include "user/include/pthread.h"
#include "user/include/stdio.h"
#include "user/include/string.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/mount.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

namespace {

/**
 * @brief Exercises the exact traversal bound without consuming one inode per step.
 */
void Traversal() noexcept {
    /*
     * A p component expands to nine d components. Each d resolves to the
     * containing directory, so revisiting the same link is legal here.
     */
    static_assert(SYMLOOP_MAX == 40);
    struct stat info{};
    if (symlink(".", "/d") || symlink("d/d/d/d/d/d/d/d/d", "/p") || stat("/p/p/p/p", &info) ||
        !S_ISDIR(info.st_mode) || stat("/p/p/p/p/d", &info) != -1 || errno != ELOOP ||
        lstat("/p/p/p/p/d", &info) || !S_ISLNK(info.st_mode) || unlink("/d") || unlink("/p")) {
        _exit(128);
    }
}

/**
 * @brief Checks literal targets, invalid pointers and truncation without a terminator.
 */
void Literal() noexcept {
    char        text[260]{};
    char        result[260]{};
    struct stat info{};
    static_assert(SYMLINK_MAX == 255);
    memset(text, 'x', SYMLINK_MAX + 1);
    memset(result, '!', sizeof(result));
    auto* invalid = reinterpret_cast<char*>(UINTPTR_MAX);
    if (symlink(text, "/raw") != -1 || errno != ENAMETOOLONG || symlink(invalid, "/raw") != -1 ||
        errno != EFAULT || lstat("/raw", &info) != -1 || errno != ENOENT ||
        symlinkat("bad", -1, "raw") != -1 || errno != EBADF ||
        readlinkat(-1, "raw", result, 1) != -1 || errno != EBADF) {
        _exit(101);
    }

    /*
     * A literal target may be longer than a legal path component. Absolute
     * destinations ignore the bad descriptor, even for a truncated read.
     */
    text[255] = 0;
    if (symlinkat(text, -1, "/raw") || readlinkat(-1, "/raw", result, 5) != 5 ||
        memcmp(result, text, 5) || result[5] != '!' || readlink("/raw", invalid, 1) != -1 ||
        errno != EFAULT || readlink("/raw", result, 0) != -1 || errno != EINVAL ||
        readlink("/raw", result, sizeof(result)) != 255 || memcmp(result, text, 255) ||
        result[255] != '!' || lstat("/raw", &info) || !S_ISLNK(info.st_mode) ||
        info.st_size != 255 || info.st_nlink != 1 || unlink("/raw")) {
        _exit(102);
    }
    if (symlink("", "/empty") || readlink("/empty", result, 1) || result[0] != 'x' ||
        lstat("/empty", &info) || info.st_size || !S_ISLNK(info.st_mode) ||
        stat("/empty", &info) != -1 || errno != ENOENT || unlink("/empty")) {
        _exit(103);
    }
}

/**
 * @brief Crosses a page in both directions and preserves output on failed publication.
 */
void Boundaries() noexcept {
    constexpr size_t kPage = 4096;
    auto*            data  = static_cast<char*>(
        mmap(nullptr, kPage * 2, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0));
    if (data == MAP_FAILED) {
        _exit(124);
    }
    char* split = data + kPage - 2;
    strcpy(split, "abcd");
    if (symlink(split, "/edge") || readlink("/edge", split, 4) != 4 || memcmp(split, "abcd", 4) ||
        mprotect(data + kPage, kPage, PROT_NONE)) {
        _exit(125);
    }

    /*
     * A destination crossing into the protected page cannot be partly written.
     * A short input terminating on the last readable byte remains valid.
     */
    split[0] = 'z';
    if (readlink("/edge", split, 4) != -1 || errno != EFAULT || *split != 'z' ||
        symlink(split, "/edge2") != -1 || errno != EFAULT || readlink("/edge", split, 2) != 2 ||
        split[0] != 'a' || split[1] != 'b') {
        _exit(126);
    }
    split[1] = 0;
    if (symlink(split, "/edge2") || readlink("/edge2", split, 4) != 1 || *split != 'a' ||
        unlink("/edge2") || unlink("/edge") || munmap(data, kPage * 2)) {
        _exit(127);
    }
}

/**
 * @brief Distinguishes loops, read-only mounts and missing or non-directory prefixes.
 */
void Errors() noexcept {
    struct stat info{};
    char        data[8]{};
    if (symlink("b", "/a") || symlink("a", "/b") || stat("/a", &info) != -1 || errno != ELOOP ||
        symlink("test", "/a/new") != -1 || errno != ELOOP || readlink("/b", data, 1) != 1 ||
        data[0] != 'a' || unlink("/a") || unlink("/b")) {
        _exit(104);
    }
    if (symlink("/bin", "/sysdir") || stat("/sysdir/item0", &info) || !S_ISREG(info.st_mode) ||
        symlink("test", "/sysdir/new") != -1 || errno != EROFS ||
        symlink("test", "/sysdir/item0/") != -1 || errno != ENOTDIR ||
        symlink("test", "/missing/name") != -1 || errno != ENOENT ||
        readlink("/sysdir/item0", data, sizeof(data)) != -1 || errno != EINVAL ||
        lstat("/sysdir/", &info) || !S_ISDIR(info.st_mode) || unlink("/sysdir/") != -1 ||
        errno != ENOTDIR || unlink("/sysdir")) {
        _exit(105);
    }
}

#if MINIOS_MODULE_tmpfs
/**
 * @brief Keeps the link on its own device and discards it with the detached volume.
 */
void Mount() noexcept {
    struct stat link{};
    struct stat target{};
    if (mkdir("/mounts", 0700) || mount(nullptr, "/mounts", "tmpfs", 0, nullptr) ||
        symlink("/bin/item0", "/mounts/current") || lstat("/mounts/current", &link) ||
        !S_ISLNK(link.st_mode) || stat("/mounts/current", &target) || !S_ISREG(target.st_mode) ||
        link.st_dev == target.st_dev || rename("/mounts/current", "/outside") != -1 ||
        errno != EXDEV || lstat("/mounts/current", &link) || !S_ISLNK(link.st_mode) ||
        umount("/mounts") || lstat("/mounts/current", &link) != -1 || errno != ENOENT ||
        rmdir("/mounts") || stat("/bin/item0", &target)) {
        _exit(129);
    }
}

/**
 * @brief Verifies descriptor-relative creation and substitution across parent directories.
 */
void Directories() noexcept {
    if (mkdir("/base", 0700) || symlink("base", "/dir")) {
        _exit(106);
    }
    const int   dir = open("/dir", O_DIRECTORY | O_RDONLY);
    struct stat link{};
    struct stat info{};
    if (dir < 0 || symlinkat("../data", dir, "rel") ||
        fstatat(dir, "rel", &link, AT_SYMLINK_NOFOLLOW) || !S_ISLNK(link.st_mode) ||
        link.st_size != 7 || stat("/dir/rel", &info) != -1 || errno != ENOENT ||
        openat(dir, "rel", O_CREAT | O_EXCL | O_RDWR, 0600) != -1 || errno != EEXIST ||
        openat(dir, "rel", O_NOFOLLOW | O_RDWR) != -1 || errno != ELOOP ||
        lstat("/data", &info) != -1 || errno != ENOENT) {
        _exit(107);
    }
    const int fd = open("/dir/rel", O_CREAT | O_RDWR, 0600);
    if (fd < 0 || write(fd, "abc", 3) != 3 || fstatat(dir, "rel", &info, 0) ||
        !S_ISREG(info.st_mode) || info.st_size != 3 || info.st_ino == link.st_ino ||
        symlinkat("text", fd, "invalid") != -1 || errno != ENOTDIR ||
        symlinkat("other", dir, "rel") != -1 || errno != EEXIST ||
        rename("/dir/rel", "/base/new") || lstat("/dir/new", &info) || info.st_ino != link.st_ino ||
        truncate("/dir/new", 1) || fstat(fd, &info) || info.st_size != 1 || close(fd)) {
        _exit(108);
    }

    /*
     * The directory entry and the lstat result must identify the same
     * link even after its name changes. Follow the parent in a child too.
     */
    DIR* listing = opendir("/dir");
    bool found   = false;
    if (!listing) {
        _exit(109);
    }
    while (auto* entry = readdir(listing)) {
        if (!strcmp(entry->d_name, "new")) {
            found = entry->d_type == DT_LNK && entry->d_ino == link.st_ino;
        }
    }
    if (closedir(listing) || !found) {
        _exit(110);
    }
    const pid_t child = fork();
    if (!child) {
        char bytes[8]{};
        _exit(
            chdir("/dir") || readlink("new", bytes, 8) != 7 || strcmp(bytes, "../data") ||
            unlinkat(dir, "new", 0));
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child || status ||
        lstat("/base/new", &info) != -1 || errno != ENOENT || stat("/data", &info) ||
        info.st_size != 1 || unlink("/data") || close(dir) || rmdir("/dir/") != -1 ||
        errno != ENOTDIR || unlink("/dir") || rmdir("/base")) {
        _exit(111);
    }
}
#endif

/**
 * @brief Competes to create one link without replacing an earlier winner.
 * @param target Unique literal target retained until join.
 * @return Winning target or null if a peer created the link.
 */
void* Create(void* target) noexcept {
    if (!symlink(static_cast<const char*>(target), "/race")) {
        return target;
    }
    if (errno != EEXIST) {
        _exit(112);
    }
    return nullptr;
}

/**
 * @brief Checks publication and ownership under concurrent exclusive creation.
 */
void Race() noexcept {
    pthread_t threads[4]{};
    char      targets[][2] = {"a", "b", "c", "d"};
    for (unsigned i = 0; i < 4; ++i) {
        if (pthread_create(threads + i, nullptr, Create, targets[i])) {
            _exit(113);
        }
    }

    char* winner = nullptr;
    for (auto thread : threads) {
        void* result = nullptr;
        if (pthread_join(thread, &result) || (result && winner)) {
            _exit(114);
        }
        if (result) {
            winner = static_cast<char*>(result);
        }
    }
    char byte = 0;
    if (!winner || readlink("/race", &byte, 1) != 1 || *winner != byte || unlink("/race")) {
        _exit(115);
    }
}

/**
 * @brief Fills the namespace, verifies rollback and reuses the final released slot.
 */
void Exhaust() noexcept {
    char     path[] = "/fill00";
    unsigned count  = 0;
    for (; count < 99; ++count) {
        path[5] = static_cast<char>('0' + count / 10);
        path[6] = static_cast<char>('0' + count % 10);
        if (symlink("data", path)) {
            break;
        }
    }
    struct stat info{};
    if (!count || count == 99 || errno != ENOSPC || lstat(path, &info) != -1 || errno != ENOENT ||
        unlink("/fill00") || symlink("data", path) || unlink(path)) {
        _exit(116);
    }
    while (--count) {
        path[5] = static_cast<char>('0' + count / 10);
        path[6] = static_cast<char>('0' + count % 10);
        if (unlink(path)) {
            _exit(117);
        }
    }
}

/**
 * @brief Times complete cycles with the same validation as the paired kernel workload.
 */
void Measure() noexcept {
    timespec start{};
    timespec stop{};
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(118);
    }
    for (unsigned i = 0; i < 64; ++i) {
        char target[4] = {0, 0, 0, '!'};
        if (symlinkat("bin", AT_FDCWD, "/bench-link") ||
            readlinkat(AT_FDCWD, "/bench-link", target, sizeof(target)) != 3 ||
            memcmp(target, "bin!", 4)) {
            _exit(119);
        }
        const int fd = open("/bench-link", O_RDONLY | O_DIRECTORY);
        if (fd < 0 || close(fd) || unlink("/bench-link")) {
            _exit(120);
        }
    }
    if (clock_gettime(CLOCK_MONOTONIC, &stop)) {
        _exit(121);
    }
    const auto elapsed = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (elapsed < 64 || elapsed > UINT32_MAX) {
        _exit(122);
    }
    const auto average = static_cast<unsigned>(elapsed) / 64;
    char       text[]  = "links 00000000\n";
    for (unsigned i = 0; i < 8; ++i) {
        text[6 + i] = "0123456789abcdef"[(average >> (28 - 4 * i)) & 15];
    }
    if (write(1, text, sizeof(text) - 1) != sizeof(text) - 1) {
        _exit(123);
    }
}

}  // namespace

/**
 * @brief Reports success after path, lifecycle and concurrency checks.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Traversal();
    Literal();
    Boundaries();
    Errors();
#if MINIOS_MODULE_tmpfs
    Mount();
    Directories();
#endif
    Race();
    Exhaust();
    Measure();
    _exit(66);
}
