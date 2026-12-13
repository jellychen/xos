/**
 * @file descriptor-parity.h
 * @brief Shared user-mode descriptor checks for all eight native targets.
 */

#ifndef MINIOS_BENCHMARK_DESCRIPTOR_PARITY_H
#define MINIOS_BENCHMARK_DESCRIPTOR_PARITY_H

#include "abi/file.h"
#include "kernel/text.h"
#include "abi/syscall.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/sched.h"
#include "user/include/stdio.h"
#include "user/include/sys/uio.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace XOS::MiniOS::Benchmark {

/**
 * @brief Creates three aliases and checks slot flags independently from file status.
 * @param fd Read-write file opened with both inheritance flags.
 * @param control Native fcntl adapter returning negative errors.
 * @return True when the aliases are ready for a fork check.
 */
[[nodiscard]] bool PrepareAliases(int fd, auto control) noexcept {
    using namespace Abi;
    constexpr unsigned kBoth = kCloseOnFork | kCloseOnExec;

    return control(fd, kFcntlGetFd, 0) == kBoth && control(fd, kFcntlGetFl, 0) == kReadWrite &&
           control(fd, kFcntlDuplicate, -1) == -kInvalid &&
           control(fd, kFcntlDuplicateClofork, 64) == 64 &&
           control(fd, kFcntlDuplicateCloexec, 64) == 65 &&
           control(fd, kFcntlDuplicate, 64) == 66 && control(64, kFcntlGetFd, 0) == kCloseOnFork &&
           control(65, kFcntlGetFd, 0) == kCloseOnExec && control(66, kFcntlGetFd, 0) == 0 &&
           control(66, kFcntlSetFd, kBoth) == 0 && control(66, kFcntlSetFd, 4) == -kInvalid &&
           control(66, kFcntlGetFd, 0) == kBoth && control(fd, kFcntlSetFd, 0) == 0 &&
           control(64, kFcntlSetFl, kOpenNonblock | kAppend | kWriteOnly) == 0 &&
           control(fd, kFcntlGetFl, 0) == (kReadWrite | kOpenNonblock | kAppend);
}

/**
 * @brief Verifies selective fork inheritance and changes shared status in the child.
 * @param control Native fcntl adapter returning negative errors.
 * @return True when both excluded slots are free and the surviving alias is usable.
 */
[[nodiscard]] bool ChildAliases(auto control) noexcept {
    using namespace Abi;
    return control(64, kFcntlGetFd, 0) == -kBadDescriptor &&
           control(66, kFcntlGetFd, 0) == -kBadDescriptor &&
           control(65, kFcntlGetFd, 0) == kCloseOnExec && control(65, kFcntlSetFd, 0) == 0 &&
           control(65, kFcntlSetFl, 0) == 0 && control(65, kFcntlDuplicate, 64) == 64;
}

/**
 * @brief Confirms that child slot changes were private and file changes were shared.
 * @param control Native fcntl adapter returning negative errors.
 * @return True when all three parent slots retain their original flags.
 */
[[nodiscard]] bool ParentAliases(auto control) noexcept {
    using namespace Abi;
    return control(64, kFcntlGetFd, 0) == kCloseOnFork &&
           control(65, kFcntlGetFd, 0) == kCloseOnExec &&
           control(66, kFcntlGetFd, 0) == (kCloseOnFork | kCloseOnExec) &&
           control(66, kFcntlGetFl, 0) == kReadWrite;
}

/**
 * @brief Verifies atomic vector validation, short input and shared length changes.
 * @return True when both failure paths and successful transfers preserve the expected cursor.
 */
[[nodiscard]] inline bool VectorAndLength() noexcept {
    constexpr char kPath[] = "/vector-test";
    const int      fd      = open(kPath, O_RDWR | O_CREAT | O_EXCL, 0600);
    const int      alias   = dup(fd);
    char           input[] = "abcdef";
    iovec          spans[10]{};
    spans[0] = {input, 2};
    spans[9] = {input + 2, 4};
    if (fd < 0 || alias < 0 || writev(fd, spans, 10) != 6 || ftruncate(alias, -1) != -1 ||
        errno != EINVAL || truncate(kPath, 3) || lseek(alias, 0, SEEK_CUR) != 6 ||
        ftruncate(fd, 5) || lseek(fd, 0, SEEK_CUR) != 6) {
        return false;
    }

    spans[9].iov_len = INTPTR_MAX;
    if (writev(alias, spans, 10) != -1 || errno != EINVAL || readv(fd, spans, IOV_MAX + 1) != -1 ||
        errno != EINVAL || writev(fd, spans, 0) != -1 || errno != EINVAL ||
        lseek(fd, 0, SEEK_END) != 5 || lseek(fd, 0, SEEK_SET) != 0) {
        return false;
    }

    char first[2]{};
    char last[4] = {'x', 'x', 'x', 'x'};
    spans[0]     = {first, sizeof(first)};
    spans[9]     = {last, sizeof(last)};
    if (readv(alias, spans, 10) != 5 || first[0] != 'a' || first[1] != 'b' || last[0] != 'c' ||
        last[1] || last[2] || last[3] != 'x' || lseek(fd, 0, SEEK_CUR) != 5 ||
        readv(fd, spans, 10) != 0) {
        return false;
    }

    const int reader = open(kPath, O_RDONLY);
    return reader >= 0 && writev(reader, spans, 10) == -1 && errno == EBADF &&
           ftruncate(reader, 0) == -1 && (errno == EINVAL || errno == EBADF) && !close(reader) &&
           !unlink(kPath) && !ftruncate(alias, 0) && lseek(fd, 0, SEEK_END) == 0 && !close(alias) &&
           !close(fd) && truncate(kPath, 1) == -1 && errno == ENOENT;
}

/**
 * @brief Checks name lifetime, directory origins and consistent device and inode IDs.
 * @return True when the removed file survives independently of its replacement.
 */
[[nodiscard]] inline bool FileAttributes() noexcept {
    const int   root = open("/", O_RDONLY | O_DIRECTORY);
    struct stat saved{}, current{};
    if (root < 0 || fstat(root, &saved) || !S_ISDIR(saved.st_mode)) {
        return false;
    }
    constexpr char kName[] = "attributes";
    const int      fd      = openat(root, kName, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0 || write(fd, "abc", 3) != 3 || fstat(fd, &saved) || !S_ISREG(saved.st_mode) ||
        (saved.st_mode & 0777) != 0600 || saved.st_size != 3 || saved.st_nlink != 1 ||
        fstatat(root, kName, &current, AT_SYMLINK_NOFOLLOW) || current.st_ino != saved.st_ino ||
        current.st_dev != saved.st_dev || lstat("/attributes", &current) || current.st_size != 3 ||
        fstatat(-1, "/attributes", &current, 0) || current.st_ino != saved.st_ino) {
        return false;
    }

    if (fstatat(fd, kName, &current, 0) != -1 || errno != ENOTDIR ||
        fstatat(-1, kName, &current, 0) != -1 || errno != EBADF ||
        fstatat(root, kName, &current, 1) != -1 || errno != EINVAL || fstat(fd, nullptr) != -1 ||
        errno != EFAULT || unlinkat(root, kName, 0) || stat("/attributes", &current) != -1 ||
        errno != ENOENT || fstat(fd, &current) || current.st_nlink ||
        current.st_ino != saved.st_ino) {
        return false;
    }

    const int replacement = openat(root, kName, O_CREAT | O_EXCL | O_RDWR, 0644);
    return replacement >= 0 && !stat("/attributes", &current) && !current.st_size &&
           current.st_ino != saved.st_ino && !fstat(fd, &current) && current.st_size == 3 &&
           !close(fd) && !close(replacement) && !unlinkat(root, kName, 0) && !close(root);
}

/**
 * @brief Compares the physical working directory using an exact-size buffer.
 * @param name Absolute expected pathname including its terminator.
 * @return True when getcwd returns the supplied buffer and matching pathname.
 */
template <size_t Size>
[[nodiscard]] bool AtDirectory(const char (&name)[Size]) noexcept {
    char path[Size]{};
    return getcwd(path, sizeof(path)) == path && Detail::MatchesText(path, name);
}

/**
 * @brief Checks failed changes, descriptor lifetime and physical path restoration.
 * @param file Regular descriptor that must be rejected by fchdir.
 * @return True with the process in the system directory ready for fork.
 */
[[nodiscard]] inline bool EnterSystemDirectory(int file) noexcept {
    char path[5]{};
    if (chdir("/") || !AtDirectory("/") || fchdir(-1) != -1 || errno != EBADF ||
        fchdir(file) != -1 || errno != ENOTDIR || chdir("") != -1 || errno != ENOENT ||
        chdir("absent/../bin") != -1 || errno != ENOENT || !AtDirectory("/")) {
        return false;
    }

    /*
     * Closing the descriptor must leave the new working directory alive.
     */
    const int system = open("./bin", O_RDONLY | O_DIRECTORY | O_CLOFORK);
    if (system < 0 || fchdir(system) || close(system) || !AtDirectory("/bin") || getcwd(path, 0) ||
        errno != EINVAL || getcwd(path, sizeof(path) - 1) || errno != ERANGE ||
        getcwd(reinterpret_cast<char*>(1), sizeof(path)) || errno != EFAULT) {
        return false;
    }
    return !chdir("../bin//./") && AtDirectory("/bin");
}

/**
 * @brief Checks atomic name replacement and the lifetime of the displaced object.
 * @return True if failed lookups leave both names intact and old descriptors stay usable.
 */
[[nodiscard]] inline bool ReplaceFile() noexcept {
    const int   source = open("/before", O_CREAT | O_EXCL | O_RDWR, 0600);
    const int   target = open("/after", O_CREAT | O_EXCL | O_RDWR, 0600);
    struct stat first{}, second{}, info{};
    if (source < 0 || target < 0 || write(source, "n", 1) != 1 || write(target, "o", 1) != 1 ||
        fstat(source, &first) || fstat(target, &second)) {
        return false;
    }

    /*
     * A bad second pathname or origin must not remove either directory entry.
     */
    if (renameat(AT_FDCWD, "/before", -1, "after") != -1 || errno != EBADF ||
        renameat(source, "before", AT_FDCWD, "/after") != -1 || errno != ENOTDIR ||
        rename("/before", reinterpret_cast<const char*>(1)) != -1 || errno != EFAULT ||
        rename("/missing", "/after") != -1 || errno != ENOENT ||
        rename("/before", "/after/") != -1 || errno != ENOTDIR || rename("/before", "/before") ||
        stat("/before", &info) || info.st_ino != first.st_ino || stat("/after", &info) ||
        info.st_ino != second.st_ino) {
        return false;
    }

    /*
     * Absolute paths ignore both invalid origins. The new name must expose
     * the source inode while the old target remains readable with zero links.
     */
    char byte{};
    if (renameat(-1, "/before", -1, "/after") || stat("/before", &info) != -1 || errno != ENOENT ||
        stat("/after", &info) || info.st_ino != first.st_ino || info.st_nlink != 1 ||
        fstat(target, &info) || info.st_ino != second.st_ino || info.st_nlink ||
        pread(target, &byte, 1, 0) != 1 || byte != 'o' || pread(source, &byte, 1, 0) != 1 ||
        byte != 'n') {
        return false;
    }
    /*
     * Names are byte strings. Spaces and non-ASCII bytes survive a round trip.
     */
    constexpr char kName[] = "/report + 数据";
    return !rename("/after", kName) && !stat(kName, &info) && info.st_ino == first.st_ino &&
           !unlink(kName) && !close(target) && !close(source);
}

/**
 * @brief Checks the public application ABI without architecture-specific entry points.
 * @return True after validating shared offsets, child isolation and cleanup.
 */
[[nodiscard]] inline bool DescriptorInheritance() noexcept {
    if (!FileAttributes() || !VectorAndLength() || !ReplaceFile()) {
        return false;
    }

    const auto control = [](int slot, int command, int value) {
        const int result = fcntl(slot, command, value);
        return result == -1 ? -errno : result;
    };

    const int created = creat("/alias-test", 0600);
    char      byte    = 0;
    if (created < 0 || write(created, "old", 3) != 3 || pread(created, &byte, 1, 0) != -1 ||
        errno != EBADF || close(created)) {
        return false;
    }
    const int truncated = creat("/alias-test", 0600);
    if (truncated < 0 || lseek(truncated, 0, SEEK_END) != 0 || close(truncated) ||
        unlink("/alias-test")) {
        return false;
    }

    const int fd = open("/alias-test", O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_CLOFORK, 0600);
    if (fd < 0 || unlink("/alias-test") || write(fd, "AB", 2) != 2 || lseek(fd, 0, SEEK_SET) != 0 ||
        !PrepareAliases(fd, control)) {
        return false;
    }

    pollfd watch{fd, POLLIN, 0};
    if (poll(&watch, 1, 0) != 1 || watch.revents != POLLIN) {
        return false;
    }

    if (pwrite(65, "C", 1, 1) != 1 || fdatasync(fd) || pread(64, &byte, 1, 1) != 1 || byte != 'C' ||
        pread(fd, &byte, 1, 2) != 0 || pread(fd, &byte, 1, -1) != -1 || errno != EINVAL ||
        pwrite(fd, "X", 1, -1) != -1 || errno != EINVAL || lseek(fd, 0, SEEK_CUR) != 0 ||
        pwrite(fd, "X", 0, 5) != 0) {
        return false;
    }

    if (!EnterSystemDirectory(fd)) {
        return false;
    }
    const auto parent = getpid();
    const auto child  = fork();
    if (!child) {
        const bool valid = getpid() != parent && getppid() == parent && AtDirectory("/bin") &&
                           !chdir("..") && AtDirectory("/") && ChildAliases(control) &&
                           !sched_yield() && pread(65, &byte, 1, 1) == 1 && byte == 'C' &&
                           pwrite(65, "B", 1, 1) == 1 && read(fd, &byte, 1) == 1 && byte == 'A';
        _exit(valid ? 0 : 1);
    }

    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child || status || !AtDirectory("/bin") ||
        chdir("/") || !ParentAliases(control) || read(66, &byte, 1) != 1 || byte != 'B') {
        return false;
    }

    const int copy = dup(fd);
    return copy >= 0 && !fcntl(copy, F_GETFD) && dup2(copy, 65) == 65 && !fcntl(65, F_GETFD) &&
           !close(copy) && !close(64) && !close(65) && !close(66) && !close(fd) &&
           close(fd) == -1 && errno == EBADF;
}

}  // namespace XOS::MiniOS::Benchmark

#endif
