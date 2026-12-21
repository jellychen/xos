/**
 * @file check.cc
 * @brief Embedded user executable validating process, thread and memory interfaces.
 */

#include "abi/program.h"
#include "kernel/text.h"
#include "user/tcp-check.h"
#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/netinet/in.h"
#include "user/include/pthread.h"
#include "user/include/poll.h"
#include "user/include/signal.h"
#include "user/include/spawn.h"
#include "user/include/stdio.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

/*
 * Each process must start with its own zero-filled instance of this writable ELF data.
 */
constinit unsigned g_marker = 0;

/**
 * @brief Writes a short user diagnostic.
 * @param message NUL-terminated text.
 */
void Print(const char* message) noexcept {
    size_t size = 0;
    while (message[size] != '\0') {
        ++size;
    }
    static_cast<void>(write(STDOUT_FILENO, message, size));
}

/**
 * @brief Publishes a thread result in shared memory without making a scheduling syscall.
 * @param argument Writable unsigned value in the primary thread's mapping.
 * @return The shared address for pthread_join to verify.
 */
void* Worker(void* argument) noexcept {
    auto* shared = static_cast<unsigned*>(argument);
    errno        = EFAULT;
    __atomic_store_n(shared, 17u, __ATOMIC_RELEASE);
    return shared;
}

#if MINIOS_MODULE_network
/**
 * @brief Checks UDP local delivery and the nonblocking receive error.
 * @return True when both socket directions and close worked.
 */
bool CheckUdp() noexcept {
    const int   input  = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    const int   output = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in local{AF_INET, htons(7001), {htonl(INADDR_LOOPBACK)}, {}};
    sockaddr_in sender{};
    socklen_t   senderSize = sizeof(sender);
    char        buffer[4]{};
    if (input < 0 || output < 0 ||
        bind(input, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0 ||
        recvfrom(input, buffer, sizeof(buffer), MSG_DONTWAIT, nullptr, nullptr) != -1 ||
        errno != EAGAIN ||
        sendto(output, "UDP", 3, 0, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) !=
            3 ||
        recvfrom(
            input, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&sender), &senderSize) !=
            3 ||
        senderSize != sizeof(sender) || ntohl(sender.sin_addr.s_addr) != INADDR_LOOPBACK ||
        ntohs(sender.sin_port) < 49152 || !XOS::MiniOS::Detail::MatchesText(buffer, "UDP")) {
        return false;
    }

    return close(input) == 0 && close(output) == 0;
}

/**
 * @brief Echoes one packet received through the forwarded guest UDP socket.
 * @return Zero on success or a diagnostic exit status.
 */
int EchoUdp() noexcept {
    const int   fd = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in address{AF_INET, htons(7000), {htonl(INADDR_ANY)}, {}};
    if (fd < 0 || bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        return 10;
    }
    Print("udp echo ready on 7000\n");
    pollfd pending{fd, POLLIN, 0};
    if (poll(&pending, 1, -1) != 1 || (pending.revents & POLLIN) == 0) {
        return 10;
    }

    /*
     * Wait until the NIC interrupt makes a complete datagram available.
     */
    char          payload[1472];
    socklen_t     length = sizeof(address);
    const ssize_t size =
        recvfrom(fd, payload, sizeof(payload), 0, reinterpret_cast<sockaddr*>(&address), &length);
    if (size < 0 ||
        sendto(fd, payload, size, 0, reinterpret_cast<const sockaddr*>(&address), length) != size ||
        close(fd) != 0) {
        return 11;
    }
    Print("udp echo sent\n");
    return 0;
}
#endif

/**
 * @brief Verifies directories, file descriptors, sparse writes, metadata and unlink semantics.
 * @return True if each filesystem operation observes its documented behavior.
 */
bool CheckFiles() noexcept {
    using XOS::MiniOS::Detail::MatchesText;

    const char path[] = "/verify/note";
    if (mkdir("/verify", 0755) != 0) {
        return false;
    }

#if MINIOS_MODULE_network
    const int reserved = socket(AF_INET, SOCK_DGRAM, 0);
#else
    const int reserved = dup(1);
#endif
    const int file = open(path, O_CREAT | O_EXCL | O_RDWR, 0644);
    if (reserved != 3 || file != 4 || close(reserved) != 0 || write(file, "ab", 2) != 2 ||
        lseek(file, 4, SEEK_SET) != 4 || write(file, "z", 1) != 1 ||
        lseek(file, 0, SEEK_SET) != 0) {
        return false;
    }

    char        data[6]{};
    struct stat attributes{};
    if (read(file, data, 5) != 5 || data[0] != 'a' || data[1] != 'b' || data[2] != '\0' ||
        data[3] != '\0' || data[4] != 'z' || stat(path, &attributes) != 0 ||
        !S_ISREG(attributes.st_mode) || attributes.st_size != 5) {
        return false;
    }

    DIR* entries = opendir("/verify");
    bool found   = false;
    if (entries == nullptr) {
        return false;
    }
    while (const dirent* entry = readdir(entries)) {
        found |= MatchesText(entry->d_name, "note") && entry->d_type == DT_REG;
    }
    if (!found || closedir(entries) != 0 || rmdir("/verify") != -1 || errno != ENOTEMPTY) {
        return false;
    }

    return unlink(path) == 0 && stat(path, &attributes) == -1 && errno == ENOENT &&
           fstat(file, &attributes) == 0 && attributes.st_nlink == 0 &&
           lseek(file, -1, SEEK_END) == 4 && read(file, data, 1) == 1 && data[0] == 'z' &&
           close(file) == 0 && rmdir("/verify") == 0;
}

/**
 * @brief Verifies directory-relative lookup, atomic replacement and working directory identity.
 * @return True when moved names and all open handles resolve the expected inode.
 */
bool CheckWorkingDirectory() noexcept {
    using XOS::MiniOS::Detail::MatchesText;

    const int root = open("/", O_RDONLY | O_DIRECTORY);
    if (root < 0 || mkdirat(root, "path-check", 0755) != 0) {
        return false;
    }

    const int directory = openat(root, "path-check", O_RDONLY | O_DIRECTORY);
    if (directory < 0 || fchdir(directory) != 0 || mkdir("inner", 0755) != 0) {
        return false;
    }

    const int inner    = open("inner", O_RDONLY | O_DIRECTORY);
    const int source   = openat(inner, "input", O_CREAT | O_RDWR, 0644);
    const int previous = openat(AT_FDCWD, "output", O_CREAT | O_RDWR, 0644);
    if (inner < 0 || source < 0 || previous < 0 || write(source, "new", 3) != 3 ||
        write(previous, "old", 3) != 3 || renameat(inner, "input", directory, "output") != 0) {
        return false;
    }

    struct stat current{};
    struct stat original{};
    char        text[4]{};
    const int   selected = openat(directory, "output", O_RDONLY);
    if (selected < 0 || fstat(source, &original) != 0 ||
        fstatat(directory, "output", &current, AT_SYMLINK_NOFOLLOW) != 0 ||
        current.st_ino != original.st_ino || fstat(previous, &original) != 0 ||
        original.st_nlink != 0 || lseek(previous, 0, SEEK_SET) != 0 ||
        read(previous, text, 3) != 3 || !MatchesText(text, "old") || read(selected, text, 3) != 3 ||
        !MatchesText(text, "new") || fstatat(inner, "input", &current, 0) != -1 ||
        errno != ENOENT) {
        return false;
    }

    char path[64];
    char small[2] = {'x', '\0'};
    if (rename("/path-check", "/moved-check") != 0 || getcwd(path, sizeof(path)) != path ||
        !MatchesText(path, "/moved-check") || getcwd(small, sizeof(small)) != nullptr ||
        errno != ERANGE || small[0] != 'x' || rename("/moved-check", "inner/cycle") != -1 ||
        errno != EINVAL || rename("output", "/bin/output") != -1 || errno != EXDEV ||
        fstatat(-1, "output", &current, 0) != -1 || errno != EBADF ||
        fstatat(-1, "/moved-check/output", &current, 0) != 0 ||
        openat(selected, "output", O_RDONLY) != -1 || errno != ENOTDIR) {
        return false;
    }

    /*
     * Keep the directory alive through cwd after its last descriptor is closed.
     */
    if (fchdir(inner) != 0 || close(inner) != 0 || rmdir("../inner") != -1 || errno != EBUSY ||
        getcwd(path, sizeof(path)) == nullptr || !MatchesText(path, "/moved-check/inner") ||
        chdir("..") != 0 || unlinkat(directory, "inner", AT_REMOVEDIR) != 0 ||
        unlinkat(directory, "output", 0) != 0 || close(selected) != 0 || close(previous) != 0 ||
        close(source) != 0 || chdir("/") != 0 || close(directory) != 0) {
        return false;
    }

    return unlinkat(root, "moved-check", AT_REMOVEDIR) == 0 && close(root) == 0;
}

/**
 * @brief Writes and flushes a new generation of the persistent example file.
 * @param second True for the second generation, false for the first.
 * @return Zero after fsync, or a diagnostic exit code.
 */
int SaveSnapshot(bool second) noexcept {
    if (mkdir("/data", 0755) != 0 && errno != EEXIST) {
        return 12;
    }

    const char* target  = second ? "/data/pending" : "/data/version";
    const int   fd      = open(target, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    const char* payload = second ? "snapshot-two" : "snapshot-one";
    if (fd < 0 || write(fd, payload, 12) != 12 ||
        (second && rename(target, "/data/version") != 0) || fsync(fd) != 0 || close(fd) != 0) {
        return 13;
    }
    Print(second ? "disk: saved snapshot-two\n" : "disk: saved snapshot-one\n");
    return 0;
}

/**
 * @brief Reads the example file from a newly booted volume.
 * @return Zero when the entire file can be read.
 */
int ReadSnapshot() noexcept {
    const int fd = open("/data/version", O_RDONLY);
    char      data[13]{};
    if (fd < 0 || read(fd, data, sizeof(data) - 1) != 12 || close(fd) != 0) {
        return 14;
    }
    Print("disk: loaded ");
    Print(data);
    Print("\n");
    return 0;
}

/**
 * @brief Checks shared file positions, per-slot flags and lifetime after unlink.
 * @return True when alias and read behavior agree with POSIX semantics.
 */
bool CheckDescriptorAliases() noexcept {
    const int file = open("/descriptor-test", O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
    if (file < 0 || write(file, "abcd", 4) != 4 || lseek(file, 0, SEEK_SET) != 0 ||
        fcntl(file, F_GETFD) != FD_CLOEXEC) {
        return false;
    }

    const int copy    = dup(file);
    const int another = fcntl(file, F_DUPFD_CLOEXEC, 15);
    if (copy < 0 || another != 15 || fcntl(copy, F_GETFD) != 0 ||
        fcntl(another, F_GETFD) != FD_CLOEXEC || dup2(file, file) != file ||
        fcntl(file, F_GETFD) != FD_CLOEXEC || unlink("/descriptor-test") != 0) {
        return false;
    }

    if (fcntl(file, F_GETFL) != O_RDWR ||
        fcntl(copy, F_SETFL, O_WRONLY | O_TRUNC | O_APPEND | O_NONBLOCK) != 0 ||
        fcntl(another, F_GETFL) != (O_RDWR | O_APPEND | O_NONBLOCK) ||
        fcntl(another, F_GETFD) != FD_CLOEXEC || write(file, "e", 1) != 1 ||
        fcntl(another, F_SETFL, 0) != 0 || fcntl(file, F_GETFL) != O_RDWR ||
        lseek(file, 0, SEEK_SET) != 0) {
        return false;
    }

    char value;
    return read(file, &value, 1) == 1 && value == 'a' && read(copy, &value, 1) == 1 &&
           value == 'b' && close(file) == 0 && read(another, &value, 1) == 1 && value == 'c' &&
           close(copy) == 0 && read(another, &value, 1) == 1 && value == 'd' &&
           read(another, &value, 1) == 1 && value == 'e' && close(another) == 0;
}

/**
 * @brief Verifies pipe aliasing, bounded atomic writes, EOF and broken-pipe errors.
 * @return True when the pipe honors its reference counts and data ordering.
 */
bool CheckPipe() noexcept {
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0 || fcntl(ends[0], F_GETFD) != FD_CLOEXEC ||
        fcntl(ends[0], F_GETFL) != O_RDONLY || fcntl(ends[1], F_GETFL) != O_WRONLY ||
        fcntl(ends[0], F_SETFL, O_NONBLOCK) != 0 || fcntl(ends[1], F_GETFL) != O_WRONLY) {
        return false;
    }

    const int writer = dup(ends[1]);
    char      bytes[512]{};
    if (writer < 0 || fcntl(writer, F_SETPIPE_SZ, 4096) != 4096 ||
        fcntl(writer, F_SETFL, O_NONBLOCK) != 0 ||
        fcntl(ends[1], F_GETFL) != (O_WRONLY | O_NONBLOCK) || read(ends[0], bytes, 1) != -1 ||
        errno != EAGAIN || close(ends[1]) != 0) {
        return false;
    }
    for (unsigned page = 0; page < 8; ++page) {
        bytes[0] = static_cast<char>('a' + page);
        if (write(writer, bytes, sizeof(bytes)) != sizeof(bytes)) {
            return false;
        }
    }
    if (read(ends[0], bytes, 1) != 1 || bytes[0] != 'a' ||
        write(writer, bytes, sizeof(bytes)) != -1 || errno != EAGAIN) {
        return false;
    }
    if (read(ends[0], bytes, sizeof(bytes) - 1) != sizeof(bytes) - 1) {
        return false;
    }
    bytes[0] = 'z';
    if (write(writer, bytes, sizeof(bytes)) != sizeof(bytes) || close(writer) != 0) {
        return false;
    }
    for (unsigned page = 1; page < 9; ++page) {
        if (read(ends[0], bytes, sizeof(bytes)) != sizeof(bytes) ||
            bytes[0] != static_cast<char>(page == 8 ? 'z' : 'a' + page)) {
            return false;
        }
    }
    if (read(ends[0], bytes, 1) != 0 || close(ends[0]) != 0) {
        return false;
    }

    const minios_sighandler_t old = signal(SIGPIPE, SIG_IGN);
    const bool broken = old != SIG_ERR && pipe(ends) == 0 && close(ends[0]) == 0 &&
                        write(ends[1], bytes, 1) == -1 && errno == EPIPE && close(ends[1]) == 0;
    return broken && signal(SIGPIPE, old) == SIG_IGN;
}

/**
 * @brief Verifies that a failed execve preserves the current file descriptor table.
 * @return True when format validation and close-on-exec rollback are correct.
 */
bool CheckFailedExec() noexcept {
    char      path[] = "/invalid-elf";
    char*     argv[] = {path, nullptr};
    const int file   = open(path, O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0700);
    if (file < 0 || write(file, "plain text", 10) != 10) {
        return false;
    }

    return execve(path, argv, nullptr) == -1 && errno == ENOEXEC &&
           fcntl(file, F_GETFD) == FD_CLOEXEC && lseek(file, 0, SEEK_CUR) == 10 &&
           close(file) == 0 && unlink(path) == 0;
}

/**
 * @brief Checks descriptor inheritance and a nonempty environment on a distinct user ELF.
 * @return True when the environment is received through the inherited pipe and closes at EOF.
 */
bool CheckSpawnEnvironment() noexcept {
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0) {
        return false;
    }
    posix_spawn_file_actions_t actions;
    char                       program[] = "/bin/env";
    char                       entry[]   = "MINIOS_CHECK=ok";
    char*                      argv[]    = {program, nullptr};
    char*                      envp[]    = {entry, nullptr};
    pid_t                      child;
    if (posix_spawn_file_actions_init(&actions) != 0 ||
        posix_spawn_file_actions_adddup2(&actions, ends[1], STDOUT_FILENO) != 0 ||
        posix_spawn(&child, program, &actions, nullptr, argv, envp) != 0 ||
        posix_spawn_file_actions_destroy(&actions) != 0 || close(ends[1]) != 0) {
        return false;
    }
    char   output[32]{};
    size_t used = 0;
    while (used < sizeof(output) - 1) {
        const ssize_t count = read(ends[0], output + used, sizeof(output) - 1 - used);
        if (count < 0) {
            return false;
        }
        if (count == 0) {
            break;
        }
        used += count;
    }
    int status = 0;
    return close(ends[0]) == 0 && waitpid(child, &status, 0) == child && status == 0 &&
           XOS::MiniOS::Detail::MatchesText(output, "MINIOS_CHECK=ok\n");
}

/**
 * @brief Runs the standard interfaces against real EL0 threads and child processes.
 * @return Zero for success or a diagnostic exit status.
 */
int Check() noexcept {
    auto* shared = static_cast<unsigned*>(
        mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (shared == MAP_FAILED || shared[0] != 0 || shared[1024] != 0) {
        return 1;
    }
    shared[1024] = 23;
    g_marker     = 41;

    pthread_t worker;
    errno = ENOENT;
    if (pthread_create(&worker, nullptr, Worker, shared) != 0) {
        return 2;
    }
    while (__atomic_load_n(shared, __ATOMIC_ACQUIRE) == 0) {
        /*
         * The timer must preempt this thread before the worker can publish its result.
         */
    }

    void* result = nullptr;
    if (pthread_join(worker, &result) != 0 || result != shared || shared[0] != 17 ||
        errno != ENOENT) {
        return 3;
    }
    Print("pthread: shared memory, join and TLS OK\n");

    pid_t child;
    char  program[] = "/bin/child";
    char  label[]   = "custom-argv-zero";
    char* argv[]    = {label, nullptr};
    int   status    = 0;
    if (posix_spawn(&child, program, nullptr, nullptr, argv, nullptr) != 0 ||
        waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status) != 7 ||
        g_marker != 41 || shared[1024] != 23) {
        return 4;
    }
    Print("spawn: isolated address spaces and waitpid OK\n");

    char  faultProgram[] = "/bin/fault";
    char* faultArgv[]    = {faultProgram, nullptr};
    if (posix_spawn(&child, faultProgram, nullptr, nullptr, faultArgv, nullptr) != 0 ||
        waitpid(child, &status, 0) != child || !WIFSIGNALED(status) || WTERMSIG(status) != 11) {
        return 5;
    }

    if (munmap(shared, 8192) != 0 || write(STDOUT_FILENO, shared, 1) != -1 || errno != EFAULT) {
        return 6;
    }
    Print("mmap: zero-fill, unmap and invalid user address checks OK\n");
#if MINIOS_MODULE_network
    if (!CheckUdp()) {
        return 7;
    }
    Print("socket: UDP loopback and nonblocking recvfrom OK\n");
#endif
    if (!CheckFiles()) {
        return 8;
    }
    Print("fs: directory, sparse file, stat and open-unlink OK\n");
    if (!CheckWorkingDirectory()) {
        return 12;
    }
    Print("fs: cwd, directory descriptors and atomic rename OK\n");
#if MINIOS_MODULE_network
    if (!XOS::MiniOS::User::CheckLoopbackTcp()) {
        return 9;
    }
    Print("socket: TCP loopback, refusal and half-close OK\n");
#endif
    if (!CheckDescriptorAliases() || !CheckPipe() || !CheckFailedExec() ||
        !CheckSpawnEnvironment()) {
        return 22;
    }
    Print("fd: offsets, pipes, spawn environment and exec rollback OK\n");
    return 0;
}

}  // namespace

/**
 * @brief Starts the selected application with the exact argument vector supplied by the caller.
 * @param argc Number of installed arguments.
 * @param argv Installed argument strings.
 * @param envp Null-terminated environment vector.
 * @param program Immutable diagnostic selector passed independently of argv.
 */
extern "C" [[noreturn]] void
_start(int argc, char** argv, char** envp, XOS::MiniOS::Abi::Program program) noexcept {
    static_cast<void>(envp);

    using XOS::MiniOS::Abi::Program;
    using XOS::MiniOS::Detail::MatchesText;

    switch (program) {
    case Program::CHILD:
        _exit(
            argc == 1 && MatchesText(argv[0], "custom-argv-zero") && g_marker == 0 && getpid() > 0
                ? 7
                : 8);
    case Program::FAULT: {
        /*
         * Reading a privileged translation must kill the process rather than the kernel.
         */
        const auto* kernel = reinterpret_cast<const volatile unsigned*>(0x40200000);
        _exit(static_cast<int>(*kernel));
    }
#if MINIOS_MODULE_network
    case Program::TCP_CONNECT: _exit(argc == 2 ? XOS::MiniOS::User::RunTcpConnect(argv[1]) : 17);
    case Program::TCP_ECHO:    _exit(XOS::MiniOS::User::RunTcpEcho());
    case Program::UDP_ECHO:    _exit(EchoUdp());
#else
    case Program::TCP_CONNECT:
    case Program::TCP_ECHO:
    case Program::UDP_ECHO:    _exit(127);
#endif
    case Program::DISK_SAVE:   _exit(SaveSnapshot(false));
    case Program::DISK_UPDATE: _exit(SaveSnapshot(true));
    case Program::DISK_READ:   _exit(ReadSnapshot());
    case Program::CHECK:       _exit(Check());
    case Program::EXTERNAL:    _exit(127);
    }
    _exit(127);
}
