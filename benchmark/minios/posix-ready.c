/**
 * @file posix-ready.c
 * @brief Standalone C17 native POSIX synchronization and spawn acceptance.
 */

#include "user/include/ctype.h"
#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/semaphore.h"
#include "user/include/signal.h"
#include "user/include/spawn.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/strings.h"
#include "user/include/sys/wait.h"
#include "user/include/termios.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

/**
 * @brief Verifies shared directory reads in the C++20 probe.
 * @param stream Borrowed system directory opened by the C caller.
 * @return Zero or a diagnostic stage number.
 */
extern int CheckDirectoryThreads(DIR* stream);

static pthread_mutex_t lock  = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  ready = PTHREAD_COND_INITIALIZER;
static pthread_cond_t  gate  = PTHREAD_COND_INITIALIZER;
static int             arrived;
static int             started;
static unsigned        total;

static int deadline_after(struct timespec* deadline, long nanoseconds) {
    if (clock_gettime(CLOCK_MONOTONIC, deadline) != 0) {
        return 0;
    }
    deadline->tv_nsec += nanoseconds;
    if (deadline->tv_nsec >= 1000000000) {
        ++deadline->tv_sec;
        deadline->tv_nsec -= 1000000000;
    }
    return 1;
}

static void* wait_semaphore(void* argument) {
    sem_t* semaphores = argument;
    return sem_post(&semaphores[1]) == 0 && sem_wait(&semaphores[0]) == 0 ? argument : 0;
}

static int check_semaphores(void) {
    sem_t                 semaphores[2];
    struct timespec       deadline;
    const struct timespec expired   = {.tv_sec = -1};
    const struct timespec malformed = {.tv_nsec = 1000000000};
    int                   count;
    if (sem_init(&semaphores[0], 1, 0) != 0 || sem_destroy(&semaphores[0]) != 0 ||
        sem_init(&semaphores[0], 0, SEM_VALUE_MAX) != 0 || sem_post(&semaphores[0]) != -1 ||
        errno != EOVERFLOW || sem_getvalue(&semaphores[0], &count) != 0 || count != SEM_VALUE_MAX ||
        sem_destroy(&semaphores[0]) != 0 || sem_init(&semaphores[0], 0, 1) != 0 ||
        sem_trywait(&semaphores[0]) != 0 || sem_trywait(&semaphores[0]) != -1 || errno != EAGAIN) {
        return 40;
    }
    if (sem_timedwait(&semaphores[0], &expired) != -1 || errno != ETIMEDOUT ||
        sem_timedwait(&semaphores[0], &malformed) != -1 || errno != EINVAL ||
        sem_post(&semaphores[0]) != 0 || sem_timedwait(&semaphores[0], &expired) != 0 ||
        !deadline_after(&deadline, 1000000) ||
        sem_clockwait(&semaphores[0], CLOCK_MONOTONIC, &deadline) != -1 || errno != ETIMEDOUT) {
        return 41;
    }
    if (sem_init(&semaphores[1], 0, 0) != 0) {
        return 42;
    }
    pthread_t threads[4];
    for (unsigned i = 0; i < 4; ++i) {
        if (pthread_create(&threads[i], 0, wait_semaphore, semaphores) != 0 ||
            sem_wait(&semaphores[1]) != 0) {
            return 43;
        }
    }

    /*
     * With multiple outstanding posts, every registered waiter must get a wakeup.
     */
    for (unsigned i = 0; i < 4; ++i) {
        if (sem_post(&semaphores[0]) != 0) {
            return 44;
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        void* result;
        if (pthread_join(threads[i], &result) != 0 || result != semaphores) {
            return 45;
        }
    }
    return sem_getvalue(&semaphores[0], &count) != 0 || count != 0 ||
                   sem_destroy(&semaphores[0]) != 0 || sem_destroy(&semaphores[1]) != 0
               ? 46
               : 0;
}

static void* count_work(void* unused) {
    if (pthread_mutex_lock(&lock) != 0) {
        return &lock;
    }
    ++arrived;
    if (pthread_cond_signal(&ready) != 0) {
        return &lock;
    }
    while (!started) {
        if (pthread_cond_wait(&gate, &lock) != 0) {
            return &lock;
        }
    }
    if (pthread_mutex_unlock(&lock) != 0) {
        return &lock;
    }
    for (unsigned i = 0; i < 100; ++i) {
        if (pthread_mutex_lock(&lock) != 0) {
            return &lock;
        }
        unsigned before = total;
        if (i % 8 == 0) {
            sched_yield();
        }
        total = before + 1;
        if (pthread_mutex_unlock(&lock) != 0) {
            return &lock;
        }
    }
    return unused;
}

static void* timed_contender(void* unused) {
    struct timespec deadline;
    errno = ERANGE;
    if (!deadline_after(&deadline, 25000000) || pthread_mutex_trylock(&lock) != EBUSY ||
        pthread_mutex_unlock(&lock) != EPERM ||
        pthread_mutex_clocklock(&lock, CLOCK_MONOTONIC, &deadline) != ETIMEDOUT ||
        errno != ERANGE) {
        return &lock;
    }
    return unused;
}

static int check_mutexes(void) {
    pthread_mutexattr_t attributes;
    pthread_mutex_t     recursive;
    int                 kind;
    if (pthread_mutexattr_init(&attributes) != 0 ||
        pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_RECURSIVE) != 0 ||
        pthread_mutexattr_gettype(&attributes, &kind) != 0 || kind != PTHREAD_MUTEX_RECURSIVE ||
        pthread_mutex_init(&recursive, &attributes) != 0 || pthread_mutex_lock(&recursive) != 0 ||
        pthread_mutex_trylock(&recursive) != 0 || pthread_mutex_unlock(&recursive) != 0 ||
        pthread_mutex_destroy(&recursive) != EBUSY || pthread_mutex_unlock(&recursive) != 0 ||
        pthread_mutex_destroy(&recursive) != 0 ||
        pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_ERRORCHECK) != 0 ||
        pthread_mutex_init(&recursive, &attributes) != 0 || pthread_mutex_lock(&recursive) != 0 ||
        pthread_mutex_lock(&recursive) != EDEADLK || pthread_mutex_unlock(&recursive) != 0 ||
        pthread_mutex_destroy(&recursive) != 0 || pthread_mutexattr_destroy(&attributes) != 0) {
        return 1;
    }
    pthread_t thread;
    void*     result;
    if (pthread_mutex_lock(&lock) != 0 || pthread_create(&thread, 0, timed_contender, 0) != 0 ||
        pthread_join(thread, &result) != 0 || result != 0 || pthread_mutex_unlock(&lock) != 0) {
        return 2;
    }
    return 0;
}

static int check_conditions(void) {
    pthread_t workers[3];
    if (pthread_mutex_lock(&lock) != 0) {
        return 3;
    }
    for (unsigned i = 0; i < 3; ++i) {
        if (pthread_create(&workers[i], 0, count_work, 0) != 0) {
            return 4;
        }
    }
    while (arrived < 3) {
        if (pthread_cond_wait(&ready, &lock) != 0) {
            return 5;
        }
    }
    started = 1;
    if (pthread_cond_broadcast(&gate) != 0 || pthread_mutex_unlock(&lock) != 0) {
        return 6;
    }
    for (unsigned i = 0; i < 3; ++i) {
        void* result;
        if (pthread_join(workers[i], &result) != 0 || result != 0) {
            return 7;
        }
    }
    if (total != 300 || pthread_cond_destroy(&gate) != 0) {
        return 8;
    }

    pthread_condattr_t attributes;
    clockid_t          clock;
    struct timespec    deadline;
    struct timespec    now;
    if (pthread_condattr_init(&attributes) != 0 ||
        pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC) != 0 ||
        pthread_condattr_getclock(&attributes, &clock) != 0 || clock != CLOCK_MONOTONIC ||
        pthread_cond_init(&gate, &attributes) != 0 || pthread_condattr_destroy(&attributes) != 0 ||
        pthread_mutex_lock(&lock) != 0 || !deadline_after(&deadline, 25000000)) {
        return 9;
    }
    int status;
    do {
        status = pthread_cond_timedwait(&gate, &lock, &deadline);
    } while (status == 0);
    if (status != ETIMEDOUT || clock_gettime(CLOCK_MONOTONIC, &now) != 0 ||
        now.tv_sec < deadline.tv_sec ||
        (now.tv_sec == deadline.tv_sec && now.tv_nsec < deadline.tv_nsec) ||
        pthread_mutex_trylock(&lock) != EBUSY || pthread_mutex_unlock(&lock) != 0 ||
        pthread_cond_destroy(&gate) != 0 || pthread_cond_destroy(&ready) != 0) {
        return 10;
    }
    return 0;
}

static void* finish_thread(void* unused) {
    if (pthread_mutex_lock(&lock) != 0 || pthread_mutex_unlock(&lock) != 0) {
        _exit(11);
    }
    return unused;
}

static int check_detach(void) {
    pthread_attr_t detached;
    int            state;
    if (pthread_attr_init(&detached) != 0 ||
        pthread_attr_setdetachstate(&detached, PTHREAD_CREATE_DETACHED) != 0 ||
        pthread_attr_getdetachstate(&detached, &state) != 0 || state != PTHREAD_CREATE_DETACHED ||
        !pthread_equal(pthread_self(), pthread_self())) {
        return 12;
    }

    /*
     * Reuse more slots than fit in the kernel's thread table.
     */
    for (unsigned i = 0; i < 24; ++i) {
        pthread_t thread;
        const int by_attribute = i % 2 == 0;
        if (pthread_mutex_lock(&lock) != 0 ||
            pthread_create(&thread, by_attribute ? &detached : 0, finish_thread, 0) != 0 ||
            (!by_attribute && pthread_detach(thread) != 0) || pthread_join(thread, 0) != EINVAL ||
            pthread_mutex_unlock(&lock) != 0) {
            return 13;
        }
        while (pthread_kill(thread, 0) == 0) {
            sched_yield();
        }
    }
    return pthread_attr_destroy(&detached) != 0 || pthread_mutex_destroy(&lock) != 0 ? 14 : 0;
}

static int child(char mode) {
    sigset_t         mask;
    struct sigaction action;
    if (sigprocmask(SIG_SETMASK, 0, &mask) != 0 || sigaction(SIGUSR1, 0, &action) != 0) {
        return 16;
    }
    if (mode == 'g') {
        return getpgrp() == getpid() && getsid(0) == getsid(getppid()) &&
                       action.sa_handler == SIG_DFL && sigismember(&mask, SIGUSR1) == 1 &&
                       sigismember(&mask, SIGUSR2) == 0 && sigismember(&mask, SIGKILL) == 0 &&
                       write(STDOUT_FILENO, "g", 1) == 1
                   ? 0
                   : 17;
    }
    if (mode == 's') {
        return getpgrp() == getpid() && getsid(0) == getpid() && action.sa_handler == SIG_IGN &&
                       sigismember(&mask, SIGUSR2) == 1
                   ? 0
                   : 18;
    }
    if (mode == 't') {
        return tcgetsid(STDIN_FILENO) == getpid() && tcgetpgrp(STDIN_FILENO) == getpid() ? 0 : 25;
    }
    return 19;
}

static int wait_child(pid_t pid) {
    int status;
    return waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static int check_spawn_terminal(
    const char*              executable,
    char* const*             arguments,
    const posix_spawnattr_t* attributes) {
    int                        master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    char                       path[24];
    posix_spawn_file_actions_t actions;
    pid_t                      pid = -1;
    if (master < 0 || grantpt(master) != 0 || unlockpt(master) != 0 ||
        ptsname_r(master, path, sizeof(path)) != 0 ||
        posix_spawn_file_actions_init(&actions) != 0 ||
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, path, O_RDWR, 0) != 0 ||
        posix_spawn_file_actions_addopen(&actions, 7, "/missing", O_RDONLY, 0) != 0 ||
        posix_spawn(&pid, executable, &actions, attributes, arguments, 0) != ENOENT || pid != -1 ||
        tcgetsid(master) != -1) {
        return 26;
    }

    /*
     * The failed second action must leave the terminal available for another session.
     */
    if (posix_spawn_file_actions_destroy(&actions) != 0 ||
        posix_spawn_file_actions_init(&actions) != 0 ||
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, path, O_RDWR, 0) != 0 ||
        posix_spawn(&pid, executable, &actions, attributes, arguments, 0) != 0 ||
        !wait_child(pid) || posix_spawn_file_actions_destroy(&actions) != 0 || close(master) != 0) {
        return 27;
    }
    return 0;
}

static int check_spawn(void) {
    const char       path[]  = "/bin/posix-ready";
    struct sigaction ignored = {0};
    ignored.sa_handler       = SIG_IGN;
    sigset_t          parent_mask, defaults, child_mask, saved;
    struct sigaction  previous;
    posix_spawnattr_t attrs;
    if (sigemptyset(&parent_mask) != 0 || sigaddset(&parent_mask, SIGUSR2) != 0 ||
        sigemptyset(&defaults) != 0 || sigaddset(&defaults, SIGUSR1) != 0 ||
        sigemptyset(&child_mask) != 0 || sigaddset(&child_mask, SIGUSR1) != 0 ||
        sigaddset(&child_mask, SIGKILL) != 0 || sigaction(SIGUSR1, &ignored, &previous) != 0 ||
        sigprocmask(SIG_SETMASK, &parent_mask, &saved) != 0 || posix_spawnattr_init(&attrs) != 0 ||
        posix_spawnattr_setsigdefault(&attrs, &defaults) != 0 ||
        posix_spawnattr_setsigmask(&attrs, &child_mask) != 0 ||
        posix_spawnattr_setflags(
            &attrs, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK) != 0) {
        return 20;
    }
    short    flags;
    sigset_t observed;
    pid_t    group;
    if (posix_spawnattr_getflags(&attrs, &flags) != 0 ||
        flags != (POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK) ||
        posix_spawnattr_getsigdefault(&attrs, &observed) != 0 || observed != defaults ||
        posix_spawnattr_getsigmask(&attrs, &observed) != 0 || observed != child_mask ||
        posix_spawnattr_getpgroup(&attrs, &group) != 0 || group != 0 ||
        posix_spawnattr_setpgroup(&attrs, 99999) != 0) {
        return 21;
    }
    char  name[]      = "posix-ready";
    char  mode[]      = "g";
    char* arguments[] = {name, mode, 0};
    pid_t pid         = -1;
    if (posix_spawn(&pid, path, 0, &attrs, arguments, 0) != EPERM || pid != -1 ||
        posix_spawnattr_setpgroup(&attrs, 0) != 0) {
        return 22;
    }

    int                        ends[2];
    posix_spawn_file_actions_t actions;
    char                       marker;
    if (pipe(ends) != 0 || posix_spawn_file_actions_init(&actions) != 0 ||
        posix_spawn_file_actions_addclose(&actions, ends[0]) != 0 ||
        posix_spawn_file_actions_adddup2(&actions, ends[1], STDOUT_FILENO) != 0 ||
        posix_spawn_file_actions_addclose(&actions, ends[1]) != 0 ||
        posix_spawn(&pid, path, &actions, &attrs, arguments, 0) != 0 ||
        posix_spawn_file_actions_destroy(&actions) != 0 || close(ends[1]) != 0 ||
        read(ends[0], &marker, 1) != 1 || marker != 'g' || read(ends[0], &marker, 1) != 0 ||
        close(ends[0]) != 0 || !wait_child(pid)) {
        return 23;
    }

    mode[0] = 's';
    if (posix_spawnattr_setflags(&attrs, POSIX_SPAWN_SETSID | POSIX_SPAWN_RESETIDS) != 0 ||
        posix_spawn(&pid, path, 0, &attrs, arguments, 0) != 0 || !wait_child(pid)) {
        return 24;
    }
    mode[0]            = 't';
    const int terminal = check_spawn_terminal(path, arguments, &attrs);
    if (terminal != 0) {
        return terminal;
    }
    if (posix_spawnattr_destroy(&attrs) != 0 || sigprocmask(SIG_SETMASK, &saved, 0) != 0 ||
        sigaction(SIGUSR1, &previous, 0) != 0) {
        return 24;
    }
    return 0;
}

/*
 * POSIX open file descriptions, descriptor flags and last-close lifetime.
 */
static int check_descriptors(void) {
    const char* path = "/posix-unlink";
    const int   fd   = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0 || write(fd, "abc", 3) != 3 || fcntl(fd, F_SETFD, FD_CLOEXEC) != 0) {
        return 80;
    }
    const int copy = dup(fd);
    if (copy < 0 || fcntl(copy, F_GETFD) != 0 || dup2(fd, fd) != fd ||
        fcntl(fd, F_GETFD) != FD_CLOEXEC) {
        return 81;
    }
    char byte;
    if (lseek(copy, 1, SEEK_SET) != 1 || pread(fd, &byte, 1, 2) != 1 || byte != 'c' ||
        read(fd, &byte, 1) != 1 || byte != 'b' || lseek(copy, 0, SEEK_CUR) != 2) {
        return 82;
    }
    if (unlink(path) != 0 || open(path, O_RDONLY) != -1 || errno != ENOENT || close(fd) != 0 ||
        read(copy, &byte, 1) != 1 || byte != 'c' || read(copy, &byte, 1) != 0 || close(copy) != 0) {
        return 83;
    }
    int ends[2];
    if (pipe(ends) != 0 || lseek(ends[0], 0, SEEK_CUR) != -1 || errno != ESPIPE ||
        close(ends[1]) != 0 || read(ends[0], &byte, 1) != 0 || close(ends[0]) != 0) {
        return 84;
    }
    return 0;
}

_Noreturn void _start(int argc, char** argv, char** environment) {
    (void)environment;
    if (argc > 1) {
        _exit(child(argv[1][0]));
    }
    char* end = NULL;
    if (!isalpha('B') || tolower('X') != 'x' || strtoll(" -0x20!", &end, 0) != -32 || !end ||
        *end != '!') {
        _exit(91);
    }
    char copy[4];
    if (strlcpy(copy, "abcd", sizeof(copy)) != 4 || strcasecmp(copy, "ABC") ||
        memmem(copy, 3, "bc", 2) != copy + 1) {
        _exit(90);
    }
    int status = check_descriptors();
    if (status == 0) {
        DIR* stream = opendir("/bin");
        status      = CheckDirectoryThreads(stream);
        if (stream && closedir(stream) && !status) {
            status = 89;
        }
    }
    if (status == 0) {
        status = check_mutexes();
    }
    if (status == 0) {
        status = check_conditions();
    }
    if (status == 0) {
        status = check_semaphores();
    }
    if (status == 0) {
        status = check_detach();
    }
    if (status == 0) {
        status = check_spawn();
    }
    if (status != 0) {
        char error[]             = "posix-ready: failed stage 00\n";
        error[sizeof(error) - 4] = '0' + status / 10;
        error[sizeof(error) - 3] = '0' + status % 10;
        write(STDERR_FILENO, error, sizeof(error) - 1);
        _exit(status);
    }
    static const char report[] =
        "posix-ready: descriptors, mutexes, condition variables, semaphores, detach and spawn "
        "attributes OK\n";
    _exit(write(STDOUT_FILENO, report, sizeof(report) - 1) == sizeof(report) - 1 ? 0 : 1);
}
