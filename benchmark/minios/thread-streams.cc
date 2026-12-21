/**
 * @file thread-streams.cc
 * @brief Checks native buffered I/O, ownership, short transfers and recursive locking.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/mman.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

namespace {

constexpr char kPath[] = "/stream-test";

/**
 * @brief Exercises offset corrections, ungetc, append and owned line storage.
 */
void Positions() noexcept {
    unlink(kPath);
    FILE* file = fopen(kPath, "wex+b");
    char  buffer[11];
    if (!file || !(fcntl(fileno(file), F_GETFD) & FD_CLOEXEC) ||
        setvbuf(file, buffer, _IOFBF, sizeof(buffer))) {
        _exit(71);
    }
    if (fopen(kPath, "ax") || errno != EEXIST || fwrite("a\0b\ncd", 2, 3, file) != 3 ||
        ftell(file) != 6 || lseek(fileno(file), 0, SEEK_CUR) || fflush(nullptr) ||
        lseek(fileno(file), 0, SEEK_CUR) != 6 || fseek(file, 0, SEEK_SET)) {
        _exit(72);
    }
    fpos_t saved{};
    if (getc(file) != 'a' || fgetpos(file, &saved) || ftello(file) != 1 ||
        ungetc(255, file) != 255 || ftell(file) != 0 || getc(file) != 255 || fflush(file) ||
        lseek(fileno(file), 0, SEEK_CUR) != 1 || fseek(file, 1, SEEK_CUR) || fgetc(file) != 'b' ||
        fseeko(file, -1, SEEK_CUR) || getc(file) != 'b' || fsetpos(file, &saved)) {
        _exit(73);
    }
    size_t capacity = 1;
    char*  text     = static_cast<char*>(malloc(1));
    if (!text || getline(&text, &capacity, file) != 3 || capacity < 4 || memcmp(text, "\0b\n", 4) ||
        getdelim(&text, &capacity, 'd', file) != 2 || strcmp(text, "cd") || feof(file) ||
        getline(&text, &capacity, file) != -1 || !feof(file) || ferror(file) ||
        ungetc('X', file) != 'X' || feof(file) || fgetc(file) != 'X') {
        _exit(74);
    }
    free(text);
    rewind(file);
    if (fread(buffer, 0, 1, file) || fread(buffer, 1, 0, file) || ftell(file) ||
        fseek(file, 1, 99) != -1 || errno != EINVAL || !freopen(kPath, "a+", file) ||
        fseek(file, 0, SEEK_SET) || fputs("ef", file) < 0 || ftello(file) != 8 || fclose(file)) {
        _exit(75);
    }
    const int fd = open(kPath, O_RDWR);
    file         = fdopen(fd, "w+e");
    char data[12];
    if (!file || fileno(file) != fd || fread(data, 3, 3, file) != 2 ||
        memcmp(data, "a\0b\ncdef", 8) || !feof(file) || fclose(file) || close(fd) != -1 ||
        errno != EBADF) {
        _exit(76);
    }
}

/**
 * @brief Requires a failed buffered write to retain bytes for an exact retry.
 */
void Pipes() noexcept {
    int pair[2];
    if (pipe2(pair, O_NONBLOCK) || fdopen(pair[0], "w") || errno != EINVAL) {
        _exit(77);
    }
    FILE* in  = fdopen(pair[0], "r");
    FILE* out = fdopen(pair[1], "w");
    char  buffer[16];
    char  line[8];
    if (!in || !out || setvbuf(out, buffer, _IOLBF, sizeof(buffer)) || fputs("abc\nx", out) < 0 ||
        !fgets(line, 8, in) || strcmp(line, "abc\n") || getc(in) != EOF || errno != EAGAIN ||
        !ferror(in) || feof(in)) {
        _exit(78);
    }
    clearerr(in);
    if (ferror(in) || fseeko(in, 0, SEEK_CUR) != -1 || errno != ESPIPE) {
        _exit(79);
    }
    static char chunk[512];
    size_t      filled = 0;
    for (;;) {
        const auto n = write(pair[1], chunk, sizeof(chunk));
        if (n < 0) {
            break;
        }
        if (!n || filled > 1024 * 1024) {
            _exit(80);
        }
        filled += n;
    }
    if (!filled || fflush(out) != EOF || errno != EAGAIN || !ferror(out)) {
        _exit(81);
    }
    while (filled) {
        const auto n = read(pair[0], chunk, sizeof(chunk));
        if (n <= 0 || static_cast<size_t>(n) > filled) {
            _exit(82);
        }
        filled -= n;
    }
    clearerr(out);
    if (fflush(out) || fclose(out) || fgetc(in) != 'x' || getc(in) != EOF || !feof(in) ||
        fclose(in)) {
        _exit(83);
    }
}

/**
 * @brief Exhausts the foreground mapping window before stream allocation.
 */
void Pressure() noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    const int fd = open(kPath, O_RDWR);
    MiniOSCollectHeap();
    unsigned count = 0;
    void*    pages[32]{};
    while (count < 32) {
        auto* page =
            mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED) {
            break;
        }
        pages[count++] = page;
    }
    if (fd < 0 || !count || count == 32 || fdopen(fd, "ae") || errno != ENOMEM ||
        fcntl(fd, F_GETFD) || (fcntl(fd, F_GETFL) & O_APPEND) || fopen(kPath, "w") ||
        errno != ENOMEM || lseek(fd, 0, SEEK_END) != 8) {
        _exit(93);
    }
    while (count) {
        if (munmap(pages[--count], 4096)) {
            _exit(94);
        }
    }
    FILE* retry = fdopen(fd, "ae");
    if (!retry || !(fcntl(fd, F_GETFL) & O_APPEND) || !(fcntl(fd, F_GETFD) & FD_CLOEXEC) ||
        fclose(retry)) {
        _exit(95);
    }
#endif
}

/*
 * Handshake before the child enters its cancellable descriptor read.
 */
constinit unsigned g_ready{};

/**
 * @brief Blocks with the implicit input stream lock held.
 */
void* Await(void* arg) noexcept {
    __atomic_store_n(&g_ready, 1, __ATOMIC_RELEASE);
    static_cast<void>(fgetc(static_cast<FILE*>(arg)));
    return nullptr;
}

/**
 * @brief Requires the cleanup path to release a canceled reader's stream mutex.
 */
void Cancellation() noexcept {
    int pair[2];
    if (pipe(pair)) {
        _exit(96);
    }
    FILE*     file = fdopen(pair[0], "r");
    pthread_t worker{};
    if (!file || pthread_create(&worker, nullptr, Await, file)) {
        _exit(97);
    }
    while (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) {
        sched_yield();
    }
    void* result = nullptr;
    if (pthread_cancel(worker) || pthread_join(worker, &result) || result != PTHREAD_CANCELED ||
        ftrylockfile(file)) {
        _exit(98);
    }
    funlockfile(file);
    if (write(pair[1], "y", 1) != 1 || fgetc(file) != 'y' || close(pair[1]) || fclose(file)) {
        _exit(99);
    }
}

/**
 * @brief Checks that another thread cannot enter while the creator owns two levels.
 */
void* Contend(void* arg) noexcept {
    return ftrylockfile(static_cast<FILE*>(arg)) ? arg : nullptr;
}

/**
 * @brief Serializes paired unlocked operations and an implicitly locked newline.
 */
void* Emit(void* arg) noexcept {
    auto*     file  = static_cast<FILE*>(arg);
    const int value = static_cast<int>('a' + pthread_self() % 16);
    for (unsigned i = 0; i < 8; ++i) {
        flockfile(file);
        const bool ok = putc_unlocked(value, file) == value &&
                        putc_unlocked(value, file) == value && fputc('\n', file) == '\n';
        funlockfile(file);
        if (!ok) {
            return nullptr;
        }
    }
    return arg;
}

/**
 * @brief Verifies grouped writes and times fully validated buffered position cycles.
 */
void Concurrent() noexcept {
    FILE*     file = fopen(kPath, "w+");
    pthread_t workers[3]{};
    void*     result = nullptr;
    if (!file || fileno(stdin) != 0 || fileno(stdout) != 1 || fileno(stderr) != 2) {
        _exit(84);
    }
    flockfile(file);
    if (ftrylockfile(file) || pthread_create(workers, nullptr, Contend, file) ||
        pthread_join(workers[0], &result) || result != file) {
        _exit(85);
    }
    funlockfile(file);
    funlockfile(file);
    for (auto& worker : workers) {
        if (pthread_create(&worker, nullptr, Emit, file)) {
            _exit(86);
        }
    }
    for (auto worker : workers) {
        if (pthread_join(worker, &result) || result != file) {
            _exit(87);
        }
    }
    timespec start{}, stop{};
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (unsigned i = 0; i < 16; ++i) {
        char data[72];
        if (fseek(file, 0, SEEK_SET) || fread(data, 3, 24, file) != 24 || fgetc(file) != EOF ||
            !feof(file)) {
            _exit(88);
        }
        for (unsigned j = 0; j < sizeof(data); j += 3) {
            if (data[j] != data[j + 1] || data[j + 2] != '\n') {
                _exit(89);
            }
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &stop);
    if (fclose(file) || unlink(kPath)) {
        _exit(90);
    }
    const auto ns = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (ns < 16 || ns > UINT32_MAX) {
        _exit(91);
    }
    const auto average = static_cast<unsigned>(ns) / 16;
    char       text[]  = "streams 00000000\n";
    for (unsigned i = 0; i < 8; ++i) {
        text[8 + i] = "0123456789abcdef"[(average >> (28 - 4 * i)) & 15];
    }
    if (fputs(text, stdout) < 0 || fflush(stdout)) {
        _exit(92);
    }
}

}  // namespace

/**
 * @brief Exits with the probe marker after all cases pass.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Positions();
    Pressure();
    Pipes();
    Cancellation();
    Concurrent();
    _exit(64);
}
