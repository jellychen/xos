/**
 * @file thread-exec.cc
 * @brief Verifies rollback, PATH search and ordered descriptor actions across native images.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/signal.h"
#include "user/include/spawn.h"
#include "user/include/pthread.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

/*
 * Stable path, mutable vectors and identity checked after a failed replacement.
 */
constexpr char    kProgram[]      = "/bin/receiver";
char              g_name[]        = "receiver";
char              g_path[]        = "PATH=/missing:/bin";
char              g_token[]       = "TOKEN=original";
char*             g_environment[] = {g_path, g_token, nullptr};
volatile unsigned g_identity      = 91;

/**
 * @brief Checks that lookup and startup errors preserve memory and close-on-exec flags.
 */
void Rollback() noexcept {
    char large[128]{};
    for (unsigned i = 0; i + 1 < sizeof(large); ++i) {
        large[i] = 'q';
    }
    char* args[] = {g_name, large, nullptr};
    if (execv("/bin/missing", args) != -1 || errno != ENOENT ||
        execve(kProgram, args, g_environment) != -1 || errno != E2BIG || g_identity != 91 ||
        fcntl(10, F_GETFD) != FD_CLOEXEC) {
        _exit(51);
    }
}

/**
 * @brief Verifies the child reply and collects the process after replacement.
 * @param child Child identifier.
 * @param reader Parent endpoint.
 * @param expected Expected reply byte.
 */
void CheckReply(pid_t child, int reader, char expected) noexcept {
    int status = -1;
    if (child <= 0 || waitpid(child, &status, 0) != child || status != 0) {
        _exit(status > 0 ? WEXITSTATUS(status) : 52);
    }
    char reply = 0;
    if (read(reader, &reply, 1) != 1 || reply != expected || g_identity != 91 ||
        fcntl(10, F_GETFD) != FD_CLOEXEC) {
        _exit(53);
    }
}

/**
 * @brief Exercises direct and searched spawn with inherited and newly opened endpoints.
 * @param writer Source with FD_CLOEXEC set.
 * @param reader Endpoint retained by the parent.
 */
void Launch(int writer, int reader) noexcept {
    posix_spawn_file_actions_t actions{};
    posix_spawnattr_t          attributes{};
    sched_param                priority{7};
    char                       mode[] = "spawn";
    char*                      args[] = {g_name, mode, nullptr};
    pid_t                      child  = -1;
    if (posix_spawnattr_init(&attributes) ||
        posix_spawnattr_setschedpolicy(&attributes, SCHED_RR) ||
        posix_spawnattr_setschedparam(&attributes, &priority) ||
        posix_spawnattr_setflags(
            &attributes, POSIX_SPAWN_SETSCHEDULER | POSIX_SPAWN_SETSCHEDPARAM) ||
        posix_spawn_file_actions_init(&actions) ||
        posix_spawn_file_actions_adddup2(&actions, writer, 9) ||
        posix_spawn_file_actions_addclose(&actions, writer) ||
        posix_spawn_file_actions_addopen(&actions, 8, "/bin/missing", O_RDONLY, 0)) {
        _exit(54);
    }
    errno = EBUSY;
    if (posix_spawn(&child, kProgram, &actions, &attributes, args, g_environment) != ENOENT ||
        child != -1 || errno != EBUSY || fcntl(writer, F_GETFD) != FD_CLOEXEC) {
        _exit(55);
    }
    if (posix_spawn_file_actions_destroy(&actions) || posix_spawn_file_actions_init(&actions) ||
        posix_spawn_file_actions_adddup2(&actions, writer, 9) ||
        posix_spawn_file_actions_addclose(&actions, writer) ||
        posix_spawn_file_actions_addopen(&actions, 8, "/bin/item0", O_RDONLY, 0) ||
        posix_spawnp(&child, g_name, &actions, &attributes, args, g_environment)) {
        _exit(56);
    }
    CheckReply(child, reader, 's');

    sigset_t requested{};
    sigset_t observed{};
    short    flags          = 0;
    char     overrideMode[] = "mask";
    args[1]                 = overrideMode;
    if (sigemptyset(&requested) || sigaddset(&requested, SIGUSR2) ||
        sigaddset(&requested, SIGKILL) || sigaddset(&requested, SIGSTOP) ||
        posix_spawnattr_setsigmask(&attributes, &requested) ||
        posix_spawnattr_getsigmask(&attributes, &observed) || observed != requested ||
        posix_spawnattr_getflags(&attributes, &flags) ||
        posix_spawnattr_setpgroup(&attributes, 0) ||
        posix_spawnattr_setflags(
            &attributes, flags | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETPGROUP) ||
        posix_spawn(&child, kProgram, &actions, &attributes, args, g_environment)) {
        _exit(65);
    }
    CheckReply(child, reader, 'm');

    sigset_t defaults{};
    if (sigaddset(&defaults, SIGPIPE) || posix_spawnattr_setsigdefault(&attributes, &defaults) ||
        posix_spawnattr_getsigdefault(&attributes, &observed) || observed != defaults) {
        _exit(73);
    }
    char session[] = "session";
    args[1]        = session;
    if (posix_spawnattr_setflags(&attributes, flags | POSIX_SPAWN_SETSID | POSIX_SPAWN_SETPGROUP) ||
        posix_spawn(&child, kProgram, &actions, &attributes, args, g_environment) != EINVAL ||
        posix_spawnattr_setflags(&attributes, flags | POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGDEF) ||
        posix_spawn(&child, kProgram, &actions, &attributes, args, g_environment)) {
        _exit(69);
    }
    CheckReply(child, reader, 's');
    if (pthread_sigmask(0, nullptr, &observed) || sigismember(&observed, SIGUSR1) != 1 ||
        sigismember(&observed, SIGUSR2)) {
        _exit(66);
    }
    if (posix_spawn_file_actions_destroy(&actions) || posix_spawnattr_destroy(&attributes)) {
        _exit(57);
    }
}

/**
 * @brief Replaces the process from a worker while the initial thread joins it.
 * @param argument Unused pthread argument.
 * @return Never returns because success replaces both original contexts.
 */
void* ReplaceWorker(void* argument) noexcept {
    static_cast<void>(argument);
    sigset_t set{};
    if (sigemptyset(&set) || sigaddset(&set, SIGRTMIN) || sigaddset(&set, SIGRTMAX) ||
        pthread_sigmask(SIG_SETMASK, &set, nullptr) || raise(SIGRTMIN) ||
        sigqueue(getpid(), SIGRTMAX, {.sival_int = 735})) {
        _exit(67);
    }
    execlp(g_name, g_name, "finish", static_cast<char*>(nullptr));
    _exit(62);
}

/**
 * @brief Tests each direct and PATH-based replacement vector in a fresh child.
 * @param writer Reply endpoint.
 * @param reader Parent endpoint.
 * @param variant Selects a public exec entry point.
 */
void ReplaceChild(int writer, int reader, unsigned variant) noexcept {
    const auto child = fork();
    if (!child) {
        if (dup2(writer, 9) != 9 || raise(SIGUSR1)) {
            _exit(59);
        }
        char  mode[] = "fork";
        char* args[] = {g_name, mode, nullptr};
        switch (variant) {
        case 0:  execvp(g_name, args); break;
        case 1:  execv(kProgram, args); break;
        case 2:  execl(kProgram, g_name, mode, static_cast<char*>(nullptr)); break;
        case 3:  execle(kProgram, g_name, mode, static_cast<char*>(nullptr), g_environment); break;
        default: execve(kProgram, args, g_environment); break;
        }
        _exit(60);
    }
    CheckReply(child, reader, 'f');
}

}  // namespace

/**
 * @brief Replaces a child and then the original program with another executable.
 */
extern "C" [[noreturn]] void _start() noexcept {
    environ = g_environment;
    int ends[2];
    if (pipe2(ends, O_CLOEXEC | O_NONBLOCK) || dup2(ends[1], 10) != 10 ||
        fcntl(10, F_SETFD, FD_CLOEXEC) || dup2(ends[1], 11) != 11 ||
        fcntl(11, F_SETFD, FD_CLOFORK)) {
        _exit(58);
    }
    sigset_t initial{};
    if (sigemptyset(&initial) || sigaddset(&initial, SIGUSR1) ||
        sigprocmask(SIG_SETMASK, &initial, nullptr)) {
        _exit(68);
    }
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR || signal(SIGALRM, [](int) { _exit(99); }) == SIG_ERR) {
        _exit(72);
    }
    Rollback();
    for (unsigned variant = 0; variant < 5; ++variant) {
        ReplaceChild(ends[1], ends[0], variant);
    }
    Launch(ends[1], ends[0]);
    if (close(ends[1]) || close(ends[0])) {
        _exit(61);
    }
    /*
     * The process-directed signal must be blocked in every thread before
     * the worker queues it. Only the worker raises the lower private signal.
     */
    if (sigaddset(&initial, SIGRTMAX) || pthread_sigmask(SIG_BLOCK, &initial, nullptr)) {
        _exit(70);
    }
    pthread_t worker{};
    if (pthread_create(&worker, nullptr, ReplaceWorker, nullptr) || pthread_join(worker, nullptr)) {
        _exit(63);
    }
    _exit(64);
}
