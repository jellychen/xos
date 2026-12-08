/* Tests the public POSIX event interfaces and Arm64 thread switching from an external ELF. */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/netinet/in.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

static unsigned rendezvous;

int ExerciseSignals(void);
int ExerciseFpsimd(uint64_t seed, uint64_t fpcr, uint64_t fpsr, unsigned* arrivals);

static void* CheckVectorRegisters(void* data) {
    const uintptr_t thread = (uintptr_t)data;
    uint64_t fpcr;
    uint64_t fpsr;
    __asm__ volatile("mrs %0, fpcr; mrs %1, fpsr" : "=r"(fpcr), "=r"(fpsr));
    const int inherited = fpcr == (1ull << 22) && fpsr == 1;
    const int preserved = ExerciseFpsimd(
        (0x1020304050607080ull << (thread - 1)), thread << 22, thread, &rendezvous);
    return inherited && preserved ? data : 0;
}

static int TestFpsimd(void) {
    pthread_t threads[2];
    uint64_t savedControl;
    uint64_t savedStatus;
    __asm__ volatile("mrs %0, fpcr; mrs %1, fpsr" : "=r"(savedControl), "=r"(savedStatus));
    __asm__ volatile("msr fpcr, %0; msr fpsr, %1" : : "r"(1ull << 22), "r"(1ull));
    if (pthread_create(&threads[0], 0, CheckVectorRegisters, (void*)1) != 0 ||
        pthread_create(&threads[1], 0, CheckVectorRegisters, (void*)2) != 0) {
        return 0;
    }
    void* first;
    void* second;
    const int success = pthread_join(threads[0], &first) == 0 &&
                        pthread_join(threads[1], &second) == 0 &&
                        first == (void*)1 && second == (void*)2;
    uint64_t fpcr;
    uint64_t fpsr;
    __asm__ volatile("mrs %0, fpcr; mrs %1, fpsr" : "=r"(fpcr), "=r"(fpsr));
    __asm__ volatile("msr fpcr, %0; msr fpsr, %1" : : "r"(savedControl), "r"(savedStatus));
    return success && fpcr == (1ull << 22) && fpsr == 1;
}

static int64_t Nanoseconds(struct timespec value) {
    return (int64_t)value.tv_sec * 1000000000 + value.tv_nsec;
}

static int TestClocks(void) {
    struct timespec before;
    struct timespec after;
    struct timespec realTime;
    struct timespec resolution;
    if (clock_gettime(CLOCK_REALTIME, &realTime) != 0 || realTime.tv_sec <= 0 ||
        clock_getres(CLOCK_MONOTONIC, &resolution) != 0 || Nanoseconds(resolution) <= 0 ||
        clock_getres(CLOCK_MONOTONIC, 0) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &before) != 0) {
        return 0;
    }

    const struct timespec request = {0, 12000000};
    if (nanosleep(&request, 0) != 0 || clock_gettime(CLOCK_MONOTONIC, &after) != 0 ||
        Nanoseconds(after) - Nanoseconds(before) < Nanoseconds(request)) {
        return 0;
    }

    struct timespec absolute = after;
    absolute.tv_nsec += 6000000;
    if (absolute.tv_nsec >= 1000000000) {
        ++absolute.tv_sec;
        absolute.tv_nsec -= 1000000000;
    }
    if (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &absolute, 0) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &after) != 0 || Nanoseconds(after) < Nanoseconds(absolute)) {
        return 0;
    }

    const struct timespec invalid = {0, 1000000000};
    return nanosleep(&invalid, 0) == -1 && errno == EINVAL &&
           clock_nanosleep(CLOCK_MONOTONIC, 0, &invalid, 0) == EINVAL;
}

static void* CompletePipe(void* pointer) {
    const int fd = *(const int*)pointer;
    const struct timespec delay = {0, 30000000};
    return nanosleep(&delay, 0) == 0 && write(fd, "p", 1) == 1 && close(fd) == 0 ? pointer : 0;
}

static int TestPoll(void) {
    int fds[2];
    if (pipe(fds) != 0) {
        return 0;
    }
    struct pollfd checks[] = {
        {.fd = -1, .events = POLLIN, .revents = -1},
        {.fd = 999, .events = 0},
        {.fd = fds[0], .events = POLLIN},
        {.fd = fds[1], .events = POLLOUT},
    };
    if (poll(checks, 4, 0) != 2 || checks[0].revents != 0 || checks[1].revents != POLLNVAL ||
        checks[2].revents != 0 || checks[3].revents != POLLOUT) {
        return 0;
    }

    struct timespec before;
    struct timespec after;
    if (clock_gettime(CLOCK_MONOTONIC, &before) != 0 || poll(&checks[2], 1, 10) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &after) != 0 ||
        Nanoseconds(after) - Nanoseconds(before) < 10000000 || checks[2].revents != 0) {
        return 0;
    }

    pthread_t worker;
    if (pthread_create(&worker, 0, CompletePipe, &fds[1]) != 0 ||
        poll(&checks[2], 1, 1000) != 1 || (checks[2].revents & POLLIN) == 0) {
        return 0;
    }
    void* result;
    char byte;
    checks[2].events = 0;
    return pthread_join(worker, &result) == 0 && result == &fds[1] &&
           poll(&checks[2], 1, 0) == 1 && checks[2].revents == POLLHUP &&
           read(fds[0], &byte, 1) == 1 && byte == 'p' && read(fds[0], &byte, 1) == 0 &&
           close(fds[0]) == 0;
}

static int TestNonblockingUdp(void) {
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr = {htonl(INADDR_LOOPBACK)}};
    socklen_t size = sizeof(address);
    int type = 0;
    socklen_t optionSize = sizeof(type);
    char byte;
    return fd >= 0 && fcntl(fd, F_GETFD) == FD_CLOEXEC &&
           fcntl(fd, F_GETFL) == (O_RDWR | O_NONBLOCK) &&
           recvfrom(fd, &byte, 1, 0, 0, 0) == -1 && errno == EAGAIN &&
           read(fd, &byte, 1) == -1 && errno == EAGAIN &&
           write(fd, "u", 1) == -1 && errno == EDESTADDRREQ &&
           bind(fd, (const struct sockaddr*)&address, sizeof(address)) == 0 &&
           getsockname(fd, (struct sockaddr*)&address, &size) == 0 &&
           size == sizeof(address) && address.sin_family == AF_INET && address.sin_port != 0 &&
           getpeername(fd, (struct sockaddr*)&address, &size) == -1 && errno == ENOTCONN &&
           getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &optionSize) == 0 &&
           optionSize == sizeof(type) && type == SOCK_DGRAM && close(fd) == 0;
}

static int TestRefusedTcp(const struct sockaddr_in* address) {
    const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, IPPROTO_TCP);
    struct pollfd pending = {.fd = fd, .events = POLLOUT};
    int error = 0;
    socklen_t size = sizeof(error);
    if (fd < 0 || connect(fd, (const struct sockaddr*)address, sizeof(*address)) != -1 ||
        errno != EINPROGRESS || poll(&pending, 1, 1000) != 1 ||
        (pending.revents & POLLERR) == 0 ||
        getsockopt(fd, SOL_SOCKET, SO_ERROR, 0, &size) != -1 || errno != EFAULT ||
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error != ECONNREFUSED ||
        size != sizeof(error) || poll(&pending, 1, 0) != 1 || (pending.revents & POLLERR) != 0) {
        return 0;
    }
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0 &&
           close(fd) == 0;
}

static int TestNonblockingTcp(void) {
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr = {htonl(INADDR_LOOPBACK)}};
    socklen_t addressSize = sizeof(address);
    const int listener = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    const int client = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0 || client < 0 || fcntl(listener, F_GETFD) != FD_CLOEXEC ||
        bind(listener, (const struct sockaddr*)&address, sizeof(address)) != 0 ||
        getsockname(listener, (struct sockaddr*)&address, &addressSize) != 0 ||
        addressSize != sizeof(address) || address.sin_port == 0 || listen(listener, 2) != 0 ||
        accept(listener, 0, 0) != -1 || errno != EAGAIN) {
        return 0;
    }

    const int alias = dup(client);
    struct pollfd pending = {.fd = client, .events = POLLOUT};
    if (alias < 0 || fcntl(alias, F_SETFL, O_NONBLOCK) != 0 ||
        fcntl(client, F_GETFL) != (O_RDWR | O_NONBLOCK) ||
        connect(client, (const struct sockaddr*)&address, sizeof(address)) != -1 ||
        errno != EINPROGRESS || poll(&pending, 1, 1000) != 1 ||
        (pending.revents & (POLLOUT | POLLERR)) != POLLOUT) {
        return 0;
    }

    int error = -1;
    socklen_t optionSize = sizeof(error);
    struct sockaddr_in remote;
    struct sockaddr_in local;
    socklen_t remoteSize = sizeof(remote);
    socklen_t localSize = sizeof(local);
    if (getsockopt(alias, SOL_SOCKET, SO_ERROR, &error, &optionSize) != 0 || error != 0 ||
        getpeername(alias, (struct sockaddr*)&remote, &remoteSize) != 0 ||
        remote.sin_port != address.sin_port || remote.sin_addr.s_addr != address.sin_addr.s_addr ||
        getsockname(client, (struct sockaddr*)&local, &localSize) != 0 || local.sin_port == 0 ||
        connect(alias, (const struct sockaddr*)&address, sizeof(address)) != -1 ||
        errno != EISCONN) {
        return 0;
    }

    socklen_t peerSize = sizeof(remote);
    const int child = accept(listener, (struct sockaddr*)&remote, &peerSize);
    char received = 0;
    if (child < 0 || peerSize != sizeof(remote) || remote.sin_port != local.sin_port ||
        fcntl(child, F_GETFL) != O_RDWR || fcntl(child, F_GETFD) != 0 ||
        read(alias, &received, 1) != -1 || errno != EAGAIN ||
        write(child, "n", 1) != 1 || close(alias) != 0) {
        return 0;
    }

    pending.events = POLLIN;
    return poll(&pending, 1, 1000) == 1 && (pending.revents & POLLIN) != 0 &&
           read(client, &received, 1) == 1 && received == 'n' &&
           close(client) == 0 && close(child) == 0 && close(listener) == 0 &&
           TestRefusedTcp(&address);
}

static int TestFilePositionsAndEntropy(void) {
    const char path[] = "/native-positioned";
    const int fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_APPEND, 0600);
    char data[5];
    if (fd < 0 || write(fd, "hello", 5) != 5 || lseek(fd, 3, SEEK_SET) != 3 ||
        pwrite(fd, "A", 1, 1) != 1 || ftruncate(fd, 2) != 0 ||
        lseek(fd, 0, SEEK_CUR) != 3 || truncate(path, 4) != 0 ||
        pread(fd, data, sizeof(data), 0) != 4 ||
        data[0] != 'h' || data[1] != 'A' || data[2] != 0 || data[3] != 0 ||
        fdatasync(fd) != 0 || close(fd) != 0 || unlink(path) != 0) {
        return 0;
    }

    unsigned char random[257];
    return getentropy(random, 256) == 0 &&
           getentropy(random, sizeof(random)) == -1 && errno == EIO;
}

_Noreturn void _start(int argc, char** argv, char** envp) {
    (void)argv;
    (void)envp;
    if (argc == 2) {
        static const char ready[] = "poll: waiting for UART\n";
        static const char done[] = "poll: UART ready without consuming its byte\n";
        struct pollfd input = {.fd = STDIN_FILENO, .events = POLLIN};
        char byte;
        if (write(STDOUT_FILENO, ready, sizeof(ready) - 1) < 0 ||
            poll(&input, 1, 3000) != 1 || input.revents != POLLIN ||
            read(STDIN_FILENO, &byte, 1) != 1 || byte != 'q') {
            _exit(4);
        }
        _exit(write(STDOUT_FILENO, done, sizeof(done) - 1) == sizeof(done) - 1 ? 0 : 5);
    }

    if (!TestFpsimd()) {
        _exit(1);
    }
    if (!TestClocks()) {
        _exit(2);
    }
    if (!TestPoll()) {
        _exit(3);
    }
    if (!TestNonblockingUdp()) {
        _exit(7);
    }
    if (!TestNonblockingTcp()) {
        _exit(8);
    }
    static const char complete[] = "runtime: FP/SIMD, timer waits, poll and nonblocking sockets OK\n";
    if (write(STDOUT_FILENO, complete, sizeof(complete) - 1) != sizeof(complete) - 1) {
        _exit(6);
    }
    const int signals = ExerciseSignals();
    if (signals != 0) {
        char failure[] = "runtime: signal test failed stage 000\n";
        failure[sizeof(failure) - 5] = '0' + signals / 100;
        failure[sizeof(failure) - 4] = '0' + (signals / 10) % 10;
        failure[sizeof(failure) - 3] = '0' + signals % 10;
        (void)write(STDERR_FILENO, failure, sizeof(failure) - 1);
        _exit(signals);
    }
    const char signalPass[] = "runtime: signal masks, alternate stack, EINTR and SA_RESTART OK\n";
    if (write(STDOUT_FILENO, signalPass, sizeof(signalPass) - 1) != sizeof(signalPass) - 1 ||
        !TestFilePositionsAndEntropy()) {
        _exit(9);
    }
    const char posixPass[] = "runtime: positioned I/O, file resize and entropy OK\n";
    _exit(write(STDOUT_FILENO, posixPass, sizeof(posixPass) - 1) == sizeof(posixPass) - 1 ? 0 : 10);
}
