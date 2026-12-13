/**
 * @file runtime.c
 * @brief Tests the public POSIX event interfaces and Arm64 thread switching from an external ELF.
 */

#include "pipe-call.h"

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/netinet/in.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/signal.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

static unsigned rendezvous;

int ExerciseSignals(void);
int ExerciseFpsimd(uint64_t seed, uint64_t fpcr, uint64_t fpsr, unsigned* arrivals);

static void* CheckVectorRegisters(void* data) {
    const uintptr_t thread = (uintptr_t)data;
    uint64_t        fpcr;
    uint64_t        fpsr;
    __asm__ volatile("mrs %0, fpcr; mrs %1, fpsr" : "=r"(fpcr), "=r"(fpsr));
    const int inherited = fpcr == (1ull << 22) && fpsr == 1;
    const int preserved =
        ExerciseFpsimd((0x1020304050607080ull << (thread - 1)), thread << 22, thread, &rendezvous);
    return inherited && preserved ? data : 0;
}

static int TestFpsimd(void) {
    pthread_t threads[2];
    uint64_t  savedControl;
    uint64_t  savedStatus;
    __asm__ volatile("mrs %0, fpcr; mrs %1, fpsr" : "=r"(savedControl), "=r"(savedStatus));
    __asm__ volatile("msr fpcr, %0; msr fpsr, %1" : : "r"(1ull << 22), "r"(1ull));
    if (pthread_create(&threads[0], 0, CheckVectorRegisters, (void*)1) != 0 ||
        pthread_create(&threads[1], 0, CheckVectorRegisters, (void*)2) != 0) {
        return 0;
    }
    void*     first;
    void*     second;
    const int success = pthread_join(threads[0], &first) == 0 &&
                        pthread_join(threads[1], &second) == 0 && first == (void*)1 &&
                        second == (void*)2;
    uint64_t  fpcr;
    uint64_t  fpsr;
    __asm__ volatile("mrs %0, fpcr; mrs %1, fpsr" : "=r"(fpcr), "=r"(fpsr));
    __asm__ volatile("msr fpcr, %0; msr fpsr, %1" : : "r"(savedControl), "r"(savedStatus));
    return success && fpcr == (1ull << 22) && fpsr == 1;
}

static int64_t Nanoseconds(struct timespec value) {
    return (int64_t)value.tv_sec * 1000000000 + value.tv_nsec;
}

struct TimedWait {
    /**
     * @brief Absolute expiration time of the wait.
     */
    struct timespec deadline;

    /**
     * @brief Pipe descriptor announcing readiness to the parent.
     */
    int notify;

    /**
     * @brief Whether the test expects a signal interruption.
     */
    int interrupt;
};

static void InterruptTimedWait(int signal) {
    (void)signal;
}

static void* RunTimedWait(void* argument) {
    const struct TimedWait* wait = argument;
    if (write(wait->notify, "r", 1) != 1) {
        return 0;
    }
    if (wait->interrupt) {
        const struct timespec timeout = {.tv_sec = 60};
        sigset_t              unblocked;

        /*
         * An early signal stays pending until ppoll atomically changes the mask.
         */
        return sigemptyset(&unblocked) == 0 && ppoll(0, 0, &timeout, &unblocked) == -1 &&
                       errno == EINTR
                   ? argument
                   : 0;
    }
    const int       status = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &wait->deadline, 0);
    struct timespec after;
    return status == 0 && clock_gettime(CLOCK_MONOTONIC, &after) == 0 &&
                   Nanoseconds(after) >= Nanoseconds(wait->deadline)
               ? argument
               : 0;
}

static int TestTimerQueue(void) {
    enum {
        waitCount = 96
    };
    struct TimedWait       waits[waitCount];
    pthread_t              threads[waitCount];
    int                    ready[2];
    const struct sigaction action = {.sa_handler = InterruptTimedWait};
    struct timespec        base;
    sigset_t               blocked;
    sigset_t               previous;
    if (sigaction(SIGUSR1, &action, 0) != 0 || pipe(ready) != 0 || sigemptyset(&blocked) != 0 ||
        sigaddset(&blocked, SIGUSR1) != 0 || pthread_sigmask(SIG_BLOCK, &blocked, &previous) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &base) != 0) {
        return 0;
    }

    /*
     * Mix repeated deadlines with long waits that will be removed in a different order.
     */
    for (unsigned i = 0; i < waitCount; ++i) {
        const int     interrupt = (i % 2 == 0);
        const int64_t deadline  = Nanoseconds(base) + 1000000000 + ((i * 17) % 13) * 1000000;
        waits[i]                = (struct TimedWait){
            {deadline / 1000000000, deadline % 1000000000},
            ready[1], interrupt
        };
        if (pthread_create(&threads[i], 0, RunTimedWait, &waits[i]) != 0) {
            return 0;
        }
    }
    for (unsigned received = 0; received < waitCount;) {
        char          bytes[waitCount];
        const ssize_t count = read(ready[0], bytes, waitCount - received);
        if (count <= 0) {
            return 0;
        }
        received += (unsigned)count;
    }

    for (unsigned i = waitCount; i != 0; --i) {
        if (waits[i - 1].interrupt && pthread_kill(threads[i - 1], SIGUSR1) != 0) {
            return 0;
        }
    }
    for (unsigned i = 0; i < waitCount; ++i) {
        void* result;
        if (pthread_join(threads[i], &result) != 0 || result != &waits[i]) {
            return 0;
        }
    }
    return pthread_sigmask(SIG_SETMASK, &previous, 0) == 0 && close(ready[0]) == 0 &&
           close(ready[1]) == 0;
}

static int TestClocks(void) {
    struct timespec before;
    struct timespec after;
    struct timespec realTime;
    struct timespec resolution;
    if (clock_gettime(CLOCK_REALTIME, &realTime) != 0 || realTime.tv_sec <= 0 ||
        clock_getres(CLOCK_MONOTONIC, &resolution) != 0 || Nanoseconds(resolution) <= 0 ||
        clock_getres(CLOCK_MONOTONIC, 0) != 0 || clock_gettime(CLOCK_MONOTONIC, &before) != 0) {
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
    const int             fd    = *(const int*)pointer;
    const struct timespec delay = {0, 30000000};
    return nanosleep(&delay, 0) == 0 && write(fd, "p", 1) == 1 && close(fd) == 0 ? pointer : 0;
}

static void* SleepFor(void* pointer) {
    const struct timespec* delay = pointer;
    struct timespec        begin;
    struct timespec        end;
    if (clock_gettime(CLOCK_MONOTONIC, &begin) != 0 || nanosleep(delay, 0) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &end) != 0 ||
        Nanoseconds(end) - Nanoseconds(begin) < Nanoseconds(*delay)) {
        return 0;
    }
    return pointer;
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

    pthread_t       sleeper;
    pthread_t       writer;
    struct timespec longDelay = {0, 700000000};
    if (pthread_create(&sleeper, 0, SleepFor, &longDelay) != 0 ||
        pthread_create(&writer, 0, CompletePipe, &fds[1]) != 0 || poll(&checks[2], 1, 500) != 1 ||
        (checks[2].revents & POLLIN) == 0) {
        return 0;
    }
    void* result;
    char  byte;
    checks[2].events = 0;

    /*
     * Pipe readiness cancels the earlier poll timeout. The sleeper still needs its timer.
     */
    return pthread_join(writer, &result) == 0 && result == &fds[1] &&
           pthread_join(sleeper, &result) == 0 && result == &longDelay &&
           poll(&checks[2], 1, 0) == 1 && checks[2].revents == POLLHUP &&
           read(fds[0], &byte, 1) == 1 && byte == 'p' && read(fds[0], &byte, 1) == 0 &&
           close(fds[0]) == 0;
}

static void* RunPipeCall(void* argument) {
    const struct PipeCall* call = argument;
    if (call->operation == PIPE_POLL_WRITE) {
        struct pollfd descriptor = {.fd = call->descriptor, .events = POLLOUT};
        return poll(&descriptor, 1, -1) == 1 && descriptor.revents == POLLOUT ? argument : 0;
    }
    char          byte  = call->byte;
    const ssize_t count = call->operation == PIPE_WRITE ? write(call->descriptor, &byte, 1)
                                                        : read(call->descriptor, &byte, 1);
    if (count != call->expected || (count == -1 && errno != call->error) ||
        (count == 1 && byte != call->byte)) {
        return 0;
    }
    return argument;
}

static int StartPipeCall(pthread_t* thread, struct PipeCall* call) {
    const struct sched_param parameters = {.sched_priority = 1};

    /*
     * The higher-priority worker runs until it parks before the single boot CPU returns here.
     */
    return pthread_create(thread, 0, RunPipeCall, call) == 0 &&
           pthread_setschedparam(*thread, SCHED_RR, &parameters) == 0;
}

static int JoinPipeCall(pthread_t thread, const struct PipeCall* call) {
    void* result;
    return pthread_join(thread, &result) == 0 && result == call;
}

static int TestPipeDescriptorChanges(void) {
    int pipeFds[2];
    if (pipe(pipeFds) != 0) {
        return 0;
    }
    const int       alias = dup(pipeFds[0]);
    pthread_t       first;
    pthread_t       second;
    struct PipeCall closed = {.descriptor = pipeFds[0], .expected = -1, .error = EBADF};
    struct PipeCall eof    = {.descriptor = alias, .expected = 0};
    return alias >= 0 && StartPipeCall(&first, &closed) && StartPipeCall(&second, &eof) &&
           close(pipeFds[0]) == 0 && JoinPipeCall(first, &closed) && close(pipeFds[1]) == 0 &&
           JoinPipeCall(second, &eof) && close(alias) == 0;
}

static int TestPipeReplacement(void) {
    int original[2];
    int replacement[2];
    if (pipe(original) != 0 || pipe(replacement) != 0) {
        return 0;
    }
    const int       alias = dup(original[0]);
    pthread_t       first;
    pthread_t       second;
    struct PipeCall replaced    = {.descriptor = original[0], .expected = 1, .byte = 'y'};
    struct PipeCall nonblocking = {.descriptor = alias, .expected = -1, .error = EAGAIN};
    return alias >= 0 && write(replacement[1], "y", 1) == 1 && StartPipeCall(&first, &replaced) &&
           StartPipeCall(&second, &nonblocking) &&
           dup2(replacement[0], original[0]) == original[0] && JoinPipeCall(first, &replaced) &&
           fcntl(alias, F_SETFL, O_NONBLOCK) == 0 && JoinPipeCall(second, &nonblocking) &&
           close(alias) == 0 && close(original[0]) == 0 && close(original[1]) == 0 &&
           close(replacement[0]) == 0 && close(replacement[1]) == 0;
}

static int TestPipeWriterWake(void) {
    int pipeFds[2];
    if (pipe(pipeFds) != 0 || signal(SIGPIPE, SIG_IGN) == SIG_ERR ||
        fcntl(pipeFds[1], F_SETFL, O_NONBLOCK) != 0) {
        return 0;
    }
    char    bytes[4096] = {0};
    ssize_t count;
    do {
        count = write(pipeFds[1], bytes, sizeof(bytes));
    } while (count == sizeof(bytes));
    pthread_t       thread;
    pthread_t       observer;
    struct PipeCall space = {
        .descriptor = pipeFds[1], .operation = PIPE_WRITE, .expected = 1, .byte = 'x'};
    struct PipeCall readiness = {.descriptor = pipeFds[1], .operation = PIPE_POLL_WRITE};
    struct PipeCall broken    = {
        .descriptor = pipeFds[1], .operation = PIPE_WRITE, .expected = -1, .error = EPIPE};
    return count == -1 && errno == EAGAIN && fcntl(pipeFds[1], F_SETFL, 0) == 0 &&
           StartPipeCall(&observer, &readiness) && StartPipeCall(&thread, &space) &&
           read(pipeFds[0], bytes, 1) == 1 && JoinPipeCall(thread, &space) &&
           read(pipeFds[0], bytes, sizeof(bytes)) == sizeof(bytes) &&
           JoinPipeCall(observer, &readiness) &&
           write(pipeFds[1], bytes, sizeof(bytes)) == sizeof(bytes) &&
           StartPipeCall(&thread, &broken) && close(pipeFds[0]) == 0 &&
           JoinPipeCall(thread, &broken) && close(pipeFds[1]) == 0;
}

static int TestNonblockingUdp(void) {
    const int          fd         = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    struct sockaddr_in address    = {.sin_family = AF_INET, .sin_addr = {htonl(INADDR_LOOPBACK)}};
    socklen_t          size       = sizeof(address);
    int                type       = 0;
    socklen_t          optionSize = sizeof(type);
    char               byte;
    return fd >= 0 && fcntl(fd, F_GETFD) == FD_CLOEXEC &&
           fcntl(fd, F_GETFL) == (O_RDWR | O_NONBLOCK) && recvfrom(fd, &byte, 1, 0, 0, 0) == -1 &&
           errno == EAGAIN && read(fd, &byte, 1) == -1 && errno == EAGAIN &&
           write(fd, "u", 1) == -1 && errno == EDESTADDRREQ &&
           bind(fd, (const struct sockaddr*)&address, sizeof(address)) == 0 &&
           getsockname(fd, (struct sockaddr*)&address, &size) == 0 && size == sizeof(address) &&
           address.sin_family == AF_INET && address.sin_port != 0 &&
           getpeername(fd, (struct sockaddr*)&address, &size) == -1 && errno == ENOTCONN &&
           getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &optionSize) == 0 &&
           optionSize == sizeof(type) && type == SOCK_DGRAM && close(fd) == 0;
}

static int TestRefusedTcp(const struct sockaddr_in* address) {
    const int     fd      = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, IPPROTO_TCP);
    struct pollfd pending = {.fd = fd, .events = POLLOUT};
    int           error   = 0;
    socklen_t     size    = sizeof(error);
    if (fd < 0 || connect(fd, (const struct sockaddr*)address, sizeof(*address)) != -1 ||
        errno != EINPROGRESS || poll(&pending, 1, 1000) != 1 || (pending.revents & POLLERR) == 0 ||
        getsockopt(fd, SOL_SOCKET, SO_ERROR, 0, &size) != -1 || errno != EFAULT ||
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error != ECONNREFUSED ||
        size != sizeof(error) || poll(&pending, 1, 0) != 1 || (pending.revents & POLLERR) != 0) {
        return 0;
    }
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0 && close(fd) == 0;
}

static int TestNonblockingTcp(void) {
    struct sockaddr_in address     = {.sin_family = AF_INET, .sin_addr = {htonl(INADDR_LOOPBACK)}};
    socklen_t          addressSize = sizeof(address);
    const int          listener    = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    const int          client      = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0 || client < 0 || fcntl(listener, F_GETFD) != FD_CLOEXEC ||
        bind(listener, (const struct sockaddr*)&address, sizeof(address)) != 0 ||
        getsockname(listener, (struct sockaddr*)&address, &addressSize) != 0 ||
        addressSize != sizeof(address) || address.sin_port == 0 || listen(listener, 2) != 0 ||
        accept(listener, 0, 0) != -1 || errno != EAGAIN) {
        return 0;
    }

    const int     alias   = dup(client);
    struct pollfd pending = {.fd = client, .events = POLLOUT};
    if (alias < 0 || fcntl(alias, F_SETFL, O_NONBLOCK) != 0 ||
        fcntl(client, F_GETFL) != (O_RDWR | O_NONBLOCK) ||
        connect(client, (const struct sockaddr*)&address, sizeof(address)) != -1 ||
        errno != EINPROGRESS || poll(&pending, 1, 1000) != 1 ||
        (pending.revents & (POLLOUT | POLLERR)) != POLLOUT) {
        return 0;
    }

    int                error      = -1;
    socklen_t          optionSize = sizeof(error);
    struct sockaddr_in remote;
    struct sockaddr_in local;
    socklen_t          remoteSize = sizeof(remote);
    socklen_t          localSize  = sizeof(local);
    if (getsockopt(alias, SOL_SOCKET, SO_ERROR, &error, &optionSize) != 0 || error != 0 ||
        getpeername(alias, (struct sockaddr*)&remote, &remoteSize) != 0 ||
        remote.sin_port != address.sin_port || remote.sin_addr.s_addr != address.sin_addr.s_addr ||
        getsockname(client, (struct sockaddr*)&local, &localSize) != 0 || local.sin_port == 0 ||
        connect(alias, (const struct sockaddr*)&address, sizeof(address)) != -1 ||
        errno != EISCONN) {
        return 0;
    }

    socklen_t peerSize = sizeof(remote);
    const int child    = accept(listener, (struct sockaddr*)&remote, &peerSize);
    char      received = 0;
    if (child < 0 || peerSize != sizeof(remote) || remote.sin_port != local.sin_port ||
        fcntl(child, F_GETFL) != O_RDWR || fcntl(child, F_GETFD) != 0 ||
        read(alias, &received, 1) != -1 || errno != EAGAIN || write(child, "n", 1) != 1 ||
        close(alias) != 0) {
        return 0;
    }

    pending.events = POLLIN;
    return poll(&pending, 1, 1000) == 1 && (pending.revents & POLLIN) != 0 &&
           read(client, &received, 1) == 1 && received == 'n' && close(client) == 0 &&
           close(child) == 0 && close(listener) == 0 && TestRefusedTcp(&address);
}

static int TestFilePositionsAndEntropy(void) {
    const char path[] = "/native-positioned";
    const int  fd     = open(path, O_RDWR | O_CREAT | O_EXCL | O_APPEND, 0600);
    char       data[5];
    if (fd < 0 || write(fd, "hello", 5) != 5 || lseek(fd, 3, SEEK_SET) != 3 ||
        pwrite(fd, "A", 1, 1) != 1 || ftruncate(fd, 2) != 0 || lseek(fd, 0, SEEK_CUR) != 3 ||
        truncate(path, 4) != 0 || pread(fd, data, sizeof(data), 0) != 4 || data[0] != 'h' ||
        data[1] != 'A' || data[2] != 0 || data[3] != 0 || fdatasync(fd) != 0 || close(fd) != 0 ||
        unlink(path) != 0) {
        return 0;
    }

    unsigned char random[257];
    return getentropy(random, 256) == 0 && getentropy(random, sizeof(random)) == -1 && errno == EIO;
}

_Noreturn void _start(int argc, char** argv, char** envp) {
    (void)envp;
    if (argc == 2 && argv[1][0] == 'p') {
        if (!TestPipeDescriptorChanges() || !TestPipeReplacement() || !TestPipeWriterWake()) {
            _exit(12);
        }
        static const char passed[] =
            "runtime: direct pipe waits, descriptor changes and hangup OK\n";
        _exit(write(STDOUT_FILENO, passed, sizeof(passed) - 1) == sizeof(passed) - 1 ? 0 : 13);
    }
    if (argc == 2 && argv[1][0] == 't') {
        if (!TestTimerQueue() || !TestTimerQueue()) {
            _exit(10);
        }
        static const char passed[] =
            "runtime: timed wakeups, signal cancellation and slot reuse OK\n";
        _exit(write(STDOUT_FILENO, passed, sizeof(passed) - 1) == sizeof(passed) - 1 ? 0 : 11);
    }
    if (argc == 2) {
        static const char ready[] = "poll: waiting for UART\n";
        static const char done[]  = "poll: UART ready without consuming its byte\n";
        struct pollfd     input   = {.fd = STDIN_FILENO, .events = POLLIN};
        char              byte;
        if (write(STDOUT_FILENO, ready, sizeof(ready) - 1) < 0 || poll(&input, 1, 3000) != 1 ||
            input.revents != POLLIN || read(STDIN_FILENO, &byte, 1) != 1 || byte != 'q') {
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
    static const char complete[] =
        "runtime: FP/SIMD, timer waits, poll and nonblocking sockets OK\n";
    if (write(STDOUT_FILENO, complete, sizeof(complete) - 1) != sizeof(complete) - 1) {
        _exit(6);
    }
    const int signals = ExerciseSignals();
    if (signals != 0) {
        char failure[]               = "runtime: signal test failed stage 000\n";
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
