/**
 * @file tmp-volume.cc
 * @brief Temporary filesystem isolation and mount lifetime checks.
 */

#include "kernel/text.h"
#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/mount.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/uio.h"
#include "user/include/unistd.h"

namespace {

constinit iovec g_spans[IOV_MAX]{};
alignas(4096) constinit struct stat g_status[4096 / sizeof(struct stat) + 1]{};

#if defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Leaves a single page free to force a partial vector import and verify rollback.
 * @param fd File whose offset must survive allocation failure.
 * @return True when the released page can be reclaimed and the cursor is unchanged.
 */
bool CheckRecovery(int fd) noexcept {
    char     path[] = "/workb/a";
    unsigned files  = 0;
    for (; files < 16; ++files) {
        path[7]         = static_cast<char>('a' + files);
        const int entry = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
        if (entry < 0) {
            break;
        }
        if (close(entry)) {
            return false;
        }
    }
    if (!files || files == 16 || errno != ENOSPC) {
        return false;
    }

    /*
     * Neither renaming nor replacing a live file may require a spare page.
     */
    if (rename("/workb/a", "/workb/spare") || rename("/workb/spare", "/workb/a")) {
        return false;
    }
    if (files >= 2) {
        const int   displaced = open("/workb/b", O_RDONLY);
        struct stat status{};
        if (displaced < 0 || rename("/workb/a", "/workb/b") || fstat(displaced, &status) ||
            status.st_nlink || close(displaced)) {
            return false;
        }
        const int restored = open("/workb/a", O_CREAT | O_EXCL | O_RDWR, 0600);
        if (restored < 0 || close(restored)) {
            return false;
        }
    }
    path[7] = 'a';
    if (unlink(path) || writev(fd, g_spans, IOV_MAX) != -1 || errno != ENOMEM ||
        lseek(fd, 0, SEEK_CUR) != 1) {
        return false;
    }
    const int reused = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
    return reused >= 0 && !close(reused) && !umount("/workb") &&
           !mount(nullptr, "/workb", "tmpfs", 0, nullptr);
}
#endif

/**
 * @brief Finds a single expected child and checks clean end-of-stream behavior.
 * @param path Directory path to open independently.
 * @param name Expected basename.
 * @param type Expected native entry type.
 * @return True when exactly one matching entry occurs and the descriptor closes.
 */
bool Contains(const char* path, const char* name, unsigned type) noexcept {
    DIR* stream = opendir(path);
    if (!stream || fcntl(dirfd(stream), F_GETFD) != FD_CLOEXEC) {
        return false;
    }

    /*
     * Keep a nonzero sentinel to distinguish a clean end from an error.
     */
    unsigned matches = 0;
    errno            = EBUSY;
    while (const auto* entry = readdir(stream)) {
        if (entry->d_type == type && XOS::MiniOS::Detail::MatchesText(entry->d_name, name)) {
            ++matches;
        }
    }
    return errno == EBUSY && matches == 1 && !closedir(stream);
}

/**
 * @brief Checks descriptor adoption, independent buffers and shared cursor restoration.
 * @param directory Open directory containing just item.
 * @param fd Regular file that must remain open after failed adoption.
 * @param inode Expected file number from the directory-relative lookup.
 * @return True when all ownership and position checks succeed.
 */
bool CheckStreams(int directory, int fd, ino_t inode) noexcept {
    using XOS::MiniOS::Detail::MatchesText;

    const int writer = openat(directory, "item", O_WRONLY);
    if (writer < 0 || fdopendir(writer) || errno != EBADF || close(writer)) {
        return false;
    }
    if (fdopendir(-1) || errno != EBADF || fdopendir(fd) || errno != ENOTDIR ||
        opendir("/worka/item") || errno != ENOTDIR) {
        return false;
    }

    /*
     * A duplicate shares the original cursor. Other streams must not overwrite
     * the record borrowed from this one even when the directory is the same.
     */
    const int alias  = dup(directory);
    DIR*      stream = fdopendir(alias);
    if (!stream || dirfd(stream) != alias || telldir(stream) != 0) {
        return false;
    }
    const auto* entry = readdir(stream);
    if (!entry || !MatchesText(entry->d_name, ".") || !Contains("/", "worka", DT_DIR) ||
        !Contains("/bin", "tmp-volume", DT_REG) || !MatchesText(entry->d_name, ".")) {
        return false;
    }

    entry = readdir(stream);
    if (!entry || !MatchesText(entry->d_name, "..")) {
        return false;
    }
    const long position = telldir(stream);
    entry               = readdir(stream);
    if (position <= 0 || !entry || !MatchesText(entry->d_name, "item") || entry->d_ino != inode ||
        entry->d_type != DT_REG || readdir(stream)) {
        return false;
    }

    seekdir(stream, position);
    dirent  copy{};
    dirent* result = nullptr;
    errno          = EBUSY;
    if (readdir_r(stream, &copy, &result) || result != &copy || !MatchesText(copy.d_name, "item") ||
        readdir_r(stream, &copy, &result) || result || errno != EBUSY) {
        return false;
    }
    rewinddir(stream);
    if (telldir(stream) || closedir(stream) || close(alias) != -1 || errno != EBADF) {
        return false;
    }

#if defined(MINIOS_FOREGROUND_USER)
    /*
     * Open more streams than the former fixed table could hold.
     */
    DIR* streams[40]{};
    for (auto& slot : streams) {
        slot = fdopendir(dup(directory));
        if (!slot) {
            return false;
        }
    }
    /*
     * Force allocation failure and verify that fdopendir leaves the input descriptor live.
     */
    MiniOSCollectHeap();
    void*    pages[32]{};
    unsigned count = 0;
    while (count < 32) {
        void* memory =
            mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (memory == MAP_FAILED) {
            break;
        }
        pages[count++] = memory;
    }
    if (!count || count == 32 || errno != ENOMEM || fdopendir(directory) || errno != ENOMEM ||
        fcntl(directory, F_GETFD) < 0 || opendir("/") || errno != ENOMEM) {
        return false;
    }
    while (count) {
        if (munmap(pages[--count], 4096)) {
            return false;
        }
    }
    for (auto* slot : streams) {
        if (closedir(slot)) {
            return false;
        }
    }
#endif
    return Contains("/worka", "item", DT_REG);
}

/**
 * @brief Verifies that a working directory pins a mounted volume without open descriptors.
 * @param root Independent root descriptor used for relative operations.
 * @return True after checking relative lookup, invalid prefixes and mount lifetime.
 */
bool CheckWorkingDirectory(int root) noexcept {
    using XOS::MiniOS::Detail::MatchesText;

    /*
     * Cross a page boundary in the existing aligned writable scratch area.
     */
    auto* path = reinterpret_cast<char*>(g_status) + 4094;
    if (chdir("/worka") || getcwd(path, 7) != path || !MatchesText(path, "/worka")) {
        return false;
    }

    struct stat relative{}, absolute{};
    if (stat("./item", &relative) || fstatat(root, "worka/item", &absolute, 0) ||
        relative.st_dev != absolute.st_dev || relative.st_ino != absolute.st_ino ||
        chdir("item/..") != -1 || errno != ENOTDIR || chdir("item") != -1 || errno != ENOTDIR ||
        getcwd(path, 7) != path || !MatchesText(path, "/worka") || umount("/worka") != -1 ||
        errno != EBUSY) {
        return false;
    }

    /*
     * Moving through the parent must release the old mount and change the
     * creation target without affecting explicit directory descriptors.
     */
    if (chdir("../workb/.")) {
        return false;
    }
    const int local = openat(AT_FDCWD, "item", O_RDWR | O_CREAT | O_EXCL, 0600);
    return local >= 0 && !close(local) && !stat("/workb/item", &absolute) &&
           absolute.st_dev != relative.st_dev && !unlink("item") && !fchdir(root) &&
           getcwd(path, 2) == path && MatchesText(path, "/");
}

/**
 * @brief Checks directory replacement and moves between independent directory origins.
 * @param root Open root directory.
 * @param directory Open worka directory containing child.
 * @param inode File number of child before either move.
 * @return True with both directory names and the child restored.
 */
bool MoveDirectory(int root, int directory, ino_t inode) noexcept {
    struct stat status{};
    if (rename("/workb", "/worka") != -1 || errno != ENOTEMPTY ||
        rename("/worka/child", "/workb") != -1 || errno != EISDIR ||
        rename("/worka", "/worka/sub") != -1 || errno != EINVAL ||
        rename("/workb", "/worka/child") != -1 || errno != ENOTDIR ||
        renameat(directory, "child", root, "moved") || fstatat(root, "moved", &status, 0) ||
        status.st_ino != inode || renameat(root, "moved", directory, "child")) {
        return false;
    }

    /*
     * Replace an empty directory while the source is both open and current.
     * Neither the working directory nor its children may lose their identity.
     */
    char path[7]{};
    if (fchdir(directory) || renameat(root, "worka", root, "workb") ||
        getcwd(path, sizeof(path)) != path || !XOS::MiniOS::Detail::MatchesText(path, "/workb") ||
        fstatat(directory, "child", &status, 0) || status.st_ino != inode ||
        stat("/workb/child", &status) || status.st_ino != inode || stat("/worka", &status) != -1 ||
        errno != ENOENT) {
        return false;
    }
    return !fchdir(root) && !rename("workb", "worka") && !mkdir("workb", 0700);
}

/**
 * @brief Exercises independent volumes, busy rejection and reclamation on remount.
 * @return Zero on success or the first failed stage.
 */
int Exercise() noexcept {
    const int root = open("/", O_RDONLY | O_DIRECTORY);
    if (root < 0 || mkdirat(root, "worka", 0700) || mkdir("/workb", 0700)) {
        return 1;
    }
    const int   plain = openat(root, "worka", O_RDONLY | O_DIRECTORY);
    const int   child = openat(plain, "child", O_RDWR | O_CREAT | O_EXCL, 0600);
    struct stat parentInfo{}, childInfo{};
    if (plain < 0 || child < 0 || fstat(plain, &parentInfo) || fstat(child, &childInfo) ||
        parentInfo.st_dev != childInfo.st_dev || !MoveDirectory(root, plain, childInfo.st_ino) ||
        close(child) || rmdir("/worka") != -1 || errno != ENOTEMPTY ||
        unlinkat(plain, "child", 0) || close(plain)) {
        return 12;
    }
    if (mount(nullptr, "/worka", "tmpfs", 0, nullptr) ||
        mount(nullptr, "/workb", "tmpfs", 0, nullptr)) {
        return 1;
    }

    const int directory = openat(root, "worka", O_DIRECTORY | O_RDONLY);
    const int fd        = openat(directory, "item", O_RDWR | O_CREAT | O_EXCL, 0600);
    auto&     status    = g_status[4096 / sizeof(struct stat)];
    if (directory < 0 || fd < 0 || fstatat(directory, "item", &status, 0) ||
        !S_ISREG(status.st_mode) || status.st_nlink != 1) {
        return 10;
    }
    if (renameat(directory, "item", root, "workb/item") != -1 || errno != EXDEV ||
        rename("/worka", "/busy") != -1 || errno != EBUSY ||
        renameat(directory, "item", directory, "new") || rename("/worka/new", "/worka/item")) {
        return 15;
    }
    if (!CheckStreams(directory, fd, status.st_ino)) {
        return 13;
    }
    char value{};
    if (fd < 0 || write(fd, "a", 1) != 1 || lseek(fd, 0, SEEK_SET) != 0 ||
        read(fd, &value, 1) != 1 || value != 'a') {
        return 2;
    }
    g_spans[IOV_MAX - 1] = {&value, 1};
#if defined(MINIOS_FOREGROUND_USER)
    if (!CheckRecovery(fd)) {
        return 9;
    }
#endif
    if (writev(fd, g_spans, IOV_MAX) != 1 || lseek(fd, 0, SEEK_SET) != 0) {
        return 7;
    }
    value = 0;
    if (readv(fd, g_spans, IOV_MAX) != 1 || value != 'a') {
        return 8;
    }
    if (open("/workb/item", O_RDONLY) != -1 || errno != ENOENT) {
        return 3;
    }
    if (umount("/worka") != -1 || errno != EBUSY || close(fd)) {
        return 4;
    }

    if (umount("/worka") != -1 || errno != EBUSY || close(directory)) {
        return 11;
    }
    if (!CheckWorkingDirectory(root)) {
        return 14;
    }
    if (umount("/worka") || mount(nullptr, "/worka", "tmpfs", 0, nullptr) ||
        open("/worka/item", O_RDONLY) != -1 || errno != ENOENT) {
        return 5;
    }
    return umount("/worka") || umount("/workb") || unlinkat(root, "worka", AT_REMOVEDIR) ||
                   rmdir("/workb") || close(root)
               ? 6
               : 0;
}

}  // namespace

/**
 * @brief Reports the result to the kernel monitor.
 */
extern "C" [[noreturn]] void _start() noexcept {
    _exit(Exercise());
}
