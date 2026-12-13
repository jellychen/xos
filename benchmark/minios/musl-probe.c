/**
 * @file musl-probe.c
 * @brief Exercise unmodified musl startup, allocator, stdio and POSIX calls in EL0.
 */

#include <dirent.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

int ExerciseSignals(void);

static pthread_mutex_t   mutex            = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t    condition        = PTHREAD_COND_INITIALIZER;
static _Thread_local int per_thread_value = 17;
static int               ready;

static void* worker(void* argument) {
    if (per_thread_value != 17 || pthread_mutex_lock(&mutex) != 0) {
        return NULL;
    }
    per_thread_value = 42;
    errno            = EIO;
    ready            = 1;
    if (pthread_cond_signal(&condition) != 0 || pthread_mutex_unlock(&mutex) != 0) {
        return NULL;
    }
    return argument;
}

static int check_threads(void) {
    pthread_t       thread;
    int             cookie   = 67;
    void*           returned = NULL;
    struct timespec until;
    if (pthread_mutex_lock(&mutex) != 0 || pthread_create(&thread, NULL, worker, &cookie) != 0) {
        return 0;
    }
    while (!ready) {
        if (pthread_cond_wait(&condition, &mutex) != 0) {
            return 0;
        }
    }
    if (clock_gettime(CLOCK_REALTIME, &until) != 0) {
        return 0;
    }
    until.tv_nsec += 5000000L;
    if (until.tv_nsec >= 1000000000L) {
        until.tv_nsec -= 1000000000L;
        ++until.tv_sec;
    }

    /*
     * Timer expiry must leave the mutex owned by the timed-out caller.
     */
    if (pthread_cond_timedwait(&condition, &mutex, &until) != ETIMEDOUT ||
        pthread_mutex_unlock(&mutex) != 0) {
        return 0;
    }
    errno = ENOENT;
    return pthread_join(thread, &returned) == 0 && returned == &cookie && per_thread_value == 17 &&
           errno == ENOENT;
}

static int check_processes(void) {
    DIR* directory = opendir("/bin");
    if (!directory) {
        return 0;
    }
    int            seen = 0;
    struct dirent* entry;
    while ((entry = readdir(directory)) != NULL) {
        seen |= strcmp(entry->d_name, "musl-probe") == 0;
    }
    if (!seen || closedir(directory) != 0) {
        return 0;
    }

    int descriptor = open("/musl-fork-data", O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (descriptor < 0 || write(descriptor, "xy", 2) != 2 || lseek(descriptor, 0, SEEK_SET) != 0) {
        return 0;
    }
    volatile int mapped_value = 7;
    pid_t        child        = fork();
    if (child < 0) {
        return 0;
    }
    if (child == 0) {
        char byte;
        if (read(descriptor, &byte, 1) != 1 || byte != 'x') {
            _exit(41);
        }
        mapped_value              = 9;
        char* const command[]     = {"echo", "musl: child exec into native ELF", NULL};
        char* const environment[] = {NULL};
        execve("/bin/echo", command, environment);
        _exit(42);
    }
    int  status;
    char byte;
    return waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
           mapped_value == 7 && read(descriptor, &byte, 1) == 1 && byte == 'y' &&
           close(descriptor) == 0 && unlink("/musl-fork-data") == 0;
}

static int check_spawn(void) {
    int reader[2];
    if (pipe(reader) != 0) {
        return 0;
    }
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0 ||
        posix_spawn_file_actions_addclose(&actions, reader[0]) != 0 ||
        posix_spawn_file_actions_adddup2(&actions, reader[1], STDOUT_FILENO) != 0 ||
        posix_spawn_file_actions_addclose(&actions, reader[1]) != 0) {
        return 0;
    }
    char* const arguments[]   = {"echo", "spawn redirected", NULL};
    char* const environment[] = {NULL};
    pid_t       pid;
    pid_t       failed_pid;
    if (posix_spawn(&pid, "/bin/echo", &actions, NULL, arguments, environment) != 0 ||
        posix_spawn_file_actions_destroy(&actions) != 0 || close(reader[1]) != 0 ||
        posix_spawn(&failed_pid, "/bin/missing", NULL, NULL, arguments, environment) != ENOENT) {
        return 0;
    }
    char   bytes[32] = {0};
    size_t length    = 0;
    for (;;) {
        if (length == sizeof(bytes) - 1) {
            return 0;
        }
        const ssize_t received = read(reader[0], bytes + length, sizeof(bytes) - 1 - length);
        if (received < 0) {
            return 0;
        }
        if (received == 0) {
            break;
        }
        length += (size_t)received;
    }
    int status;
    return length == 17 && strcmp(bytes, "spawn redirected\n") == 0 && close(reader[0]) == 0 &&
           waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static int check_poll(void) {
    int descriptors[2];
    if (pipe(descriptors) != 0) {
        return 0;
    }
    struct pollfd pending = {descriptors[0], POLLIN, 0};
    char          byte    = 0;
    return poll(&pending, 1, 3) == 0 && pending.revents == 0 &&
           write(descriptors[1], "p", 1) == 1 && poll(&pending, 1, 0) == 1 &&
           (pending.revents & POLLIN) != 0 && read(descriptors[0], &byte, 1) == 1 && byte == 'p' &&
           close(descriptors[0]) == 0 && close(descriptors[1]) == 0;
}

static int check_file_positions(void) {
    const char* path = "/musl-positioned";
    int         fd   = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    int         alias;
    if (fd < 0 || (alias = dup(fd)) < 0 || write(fd, "abcdef", 6) != 6 ||
        lseek(fd, 4, SEEK_SET) != 4) {
        return 0;
    }

    char bytes[9] = {0};
    if (pread(alias, bytes, 2, 1) != 2 || memcmp(bytes, "bc", 2) != 0 ||
        pwrite(alias, "XY", 2, 1) != 2 || lseek(fd, 0, SEEK_CUR) != 4 || ftruncate(alias, 3) != 0 ||
        lseek(fd, 0, SEEK_CUR) != 4 || truncate(path, 8) != 0 || pread(fd, bytes, 8, 0) != 8 ||
        memcmp(bytes, "aXY\0\0\0\0\0", 8) != 0 || fdatasync(alias) != 0) {
        return 0;
    }

    int ends[2];
    return pipe(ends) == 0 && pread(ends[0], bytes, 1, 0) == -1 && errno == ESPIPE &&
           lseek(ends[0], 0, SEEK_CUR) == -1 && errno == ESPIPE && close(ends[0]) == 0 &&
           close(ends[1]) == 0 && close(alias) == 0 && close(fd) == 0 && unlink(path) == 0;
}

static int check_entropy(void) {
    unsigned char        bytes[256];
    const unsigned char* startup = (const unsigned char*)getauxval(AT_RANDOM);
    if (!startup || getrandom(bytes, sizeof(bytes), 0) != sizeof(bytes) ||
        memcmp(bytes, startup, 16) == 0) {
        return 0;
    }

    errno = 0;
    return getrandom(bytes, 1, GRND_INSECURE) == -1 && errno == EINVAL;
}

static int check_no_entropy(void) {
    unsigned char byte = 0;
    errno              = 0;
    if (getauxval(AT_RANDOM) != 0 || errno != ENOENT || getrandom(&byte, 1, GRND_NONBLOCK) != -1 ||
        errno != ENOSYS) {
        return 0;
    }
    puts("musl: no entropy device, no AT_RANDOM or fabricated bytes");
    return 1;
}

int main(int argc, char** argv) {
    if (argc == 2 && strcmp(argv[1], "no-entropy") == 0) {
        return check_no_entropy() ? 0 : 16;
    }
    const int legacy = argc == 2 && strcmp(argv[1], "legacy-ok") == 0;
    if (argc != 2 || (!legacy && strcmp(argv[1], "argv-ok") != 0) || getenv("PATH") == NULL ||
        getpid() <= 0) {
        return 2;
    }
    const uintptr_t headers = getauxval(AT_PHDR);
    if (headers == 0 || (legacy ? headers < 0xc0000000u : headers >= 0x08000000u) ||
        !check_entropy()) {
        return 17;
    }
    puts("musl: load address, AT_RANDOM and VirtIO entropy OK");
    char           cwd[16];
    struct utsname identity;
    if (getcwd(cwd, sizeof(cwd)) == NULL || strcmp(cwd, "/") != 0 || uname(&identity) != 0 ||
        strcmp(identity.sysname, "MiniOS") != 0 || strcmp(identity.machine, "aarch64") != 0) {
        return 3;
    }

    const long page   = sysconf(_SC_PAGESIZE);
    char*      mapped = mmap(NULL, page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page != 4096 || mapped == MAP_FAILED ||
        mprotect(mapped, page, PROT_READ | PROT_WRITE) != 0) {
        return 4;
    }
    memcpy(mapped, "mapped", 7);
    char* heap = calloc(4096, 1);
    if (heap == NULL || heap[4095] != 0) {
        return 5;
    }
    memcpy(heap, mapped, 7);
    if (strcmp(heap, "mapped") != 0 || munmap(mapped, page) != 0) {
        return 6;
    }
    free(heap);

    const char* path = "/musl-probe-data";
    FILE*       file = fopen(path, "w+");
    if (!file || fputs("libc stdio", file) == EOF || fflush(file) != 0) {
        return 7;
    }
    struct stat by_path;
    struct stat by_fd;
    if (stat(path, &by_path) != 0 || fstat(fileno(file), &by_fd) != 0 ||
        !S_ISREG(by_path.st_mode) || by_fd.st_ino != by_path.st_ino || by_fd.st_size != 10) {
        return 8;
    }
    rewind(file);
    char text[16];
    if (!fgets(text, sizeof(text), file) || strcmp(text, "libc stdio") != 0 || fclose(file) != 0 ||
        unlink(path) != 0) {
        return 9;
    }
    errno = 0;
    if (open(path, O_RDONLY) != -1 || errno != ENOENT) {
        return 10;
    }

    struct timespec       now;
    const struct timespec pause = {0, 1000000L};
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0 || nanosleep(&pause, NULL) != 0 ||
        !check_poll()) {
        return 11;
    }
    puts("musl: ELF startup, TLS, malloc, stdio, stat, poll and time OK");
    if (!check_threads()) {
        return 12;
    }
    puts("musl: pthread create/join, mutex, condition and thread-local errno OK");
    if (!check_processes()) {
        return 13;
    }
    puts("musl: readdir, fork, shared offsets, exec and waitpid OK");
    if (!check_spawn()) {
        return 14;
    }
    puts("musl: posix_spawn redirect and exec error propagation OK");
    if (!check_file_positions()) {
        return 15;
    }
    puts("musl: positioned I/O, file resize and shared offset OK");
    const int signals = ExerciseSignals();
    if (signals != 0) {
        char failure[]               = "musl: signal test failed stage 000\n";
        failure[sizeof(failure) - 5] = '0' + signals / 100;
        failure[sizeof(failure) - 4] = '0' + (signals / 10) % 10;
        failure[sizeof(failure) - 3] = '0' + signals % 10;
        (void)write(STDERR_FILENO, failure, sizeof(failure) - 1);
        return signals;
    }
    puts("musl: signal masks, alternate stack, EINTR and SA_RESTART OK");
    return 0;
}
