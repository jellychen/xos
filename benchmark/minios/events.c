/* Shared Linux / native AArch64 regression for notification descriptors. */
#ifdef MINIOS_NATIVE_POSIX
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/sys/epoll.h"
#include "user/include/sys/ioctl.h"
#include "user/include/sys/eventfd.h"
#include "user/include/sys/timerfd.h"
#include "user/include/unistd.h"
#else
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <unistd.h>
#define epoll_pwait2(fd, ev, n, t, mask) syscall(SYS_epoll_pwait2, fd, ev, n, t, mask, 8)
#endif

static void Fail(unsigned line) {
    char message[] = "events failed 000\n";
    message[14] += line / 100;
    message[15] += line / 10 % 10;
    message[16] += line % 10;
    write(1, message, sizeof(message) - 1);
    _exit(1);
}

#define CHECK(expression) do { if (!(expression)) Fail(__LINE__); } while (0)

static void* Produce(void* context) {
    struct timespec delay = {0, 3000000};
    CHECK(!nanosleep(&delay, 0));
    CHECK(!eventfd_write(*(int*)context, 9));
    return 0;
}

static volatile sig_atomic_t delivered;

static void CatchSignal(int number) {
    delivered = number;
}

static void CheckMask(int set) {
    sigset_t blocked, original, restored;
    struct epoll_event event;
    CHECK(signal(SIGUSR1, CatchSignal) != SIG_ERR);
    CHECK(!sigemptyset(&blocked) && !sigaddset(&blocked, SIGUSR1));
    CHECK(!sigprocmask(SIG_BLOCK, &blocked, &original) && !raise(SIGUSR1));
    CHECK(!delivered);
    CHECK(epoll_pwait(set, &event, 1, 100, &original) == -1 && errno == EINTR);
    CHECK(delivered == SIGUSR1);
    CHECK(!sigprocmask(SIG_SETMASK, &original, &restored) && sigismember(&restored, SIGUSR1));
}

static void* WaitExclusive(void* context) {
    int* state = context;
    struct epoll_event output;
    state[1] = epoll_wait(state[0], &output, 1, 100);
    return 0;
}

static void CheckExclusive(void) {
    int source = eventfd(0, EFD_NONBLOCK);
    int sets[2][2] = {{epoll_create1(0), -1}, {epoll_create1(0), -1}};
    pthread_t workers[2];
    struct epoll_event interest = {.events = EPOLLIN | EPOLLEXCLUSIVE | EPOLLET};
    for (int i = 0; i < 2; ++i) {
        CHECK(!epoll_ctl(sets[i][0], EPOLL_CTL_ADD, source, &interest));
        CHECK(!pthread_create(&workers[i], 0, WaitExclusive, sets[i]));
    }
    struct timespec delay = {0, 5000000};
    CHECK(!nanosleep(&delay, 0) && !eventfd_write(source, 1));
    for (int i = 0; i < 2; ++i) {
        CHECK(!pthread_join(workers[i], 0) && sets[i][1] >= 0 && !close(sets[i][0]));
    }
    CHECK(sets[0][1] + sets[1][1] >= 1);
#ifdef MINIOS_NATIVE_POSIX
    CHECK(sets[0][1] + sets[1][1] == 1);
#endif
    CHECK(!close(source));
}

void CheckEvents(void) {
    CheckExclusive();
    struct epoll_event input = {.events = EPOLLIN | EPOLLET, .data.u64 = 0xabcdef1234567890ull};
    struct epoll_event output[4];
    eventfd_t value;
    int set = epoll_create1(EPOLL_CLOEXEC);
    int fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    CHECK(set >= 0 && fd >= 0 && fcntl(set, F_GETFD) == FD_CLOEXEC);
    CHECK(fcntl(fd, F_GETFD) == FD_CLOEXEC && (fcntl(fd, F_GETFL) & O_NONBLOCK));
#ifdef MINIOS_NATIVE_POSIX
    struct epoll_params params = {.busy_poll_usecs = 25, .busy_poll_budget = 8, .prefer_busy_poll = 1};
    struct epoll_params current = {0};
    CHECK(!ioctl(set, EPIOCSPARAMS, &params) && !ioctl(set, EPIOCGPARAMS, &current));
    CHECK(current.busy_poll_usecs == 25 && current.busy_poll_budget == 8 && current.prefer_busy_poll);
    params.prefer_busy_poll = 2;
    CHECK(ioctl(set, EPIOCSPARAMS, &params) == -1 && errno == EINVAL);
#endif
    CheckMask(set);
    CHECK(epoll_create(0) == -1 && errno == EINVAL);
    CHECK(eventfd_read(fd, &value) == -1 && errno == EAGAIN);
    CHECK(eventfd_write(fd, UINT64_MAX) == -1 && errno == EINVAL);
    CHECK(!epoll_ctl(set, EPOLL_CTL_ADD, fd, &input));
    CHECK(epoll_ctl(set, EPOLL_CTL_ADD, fd, &input) == -1 && errno == EEXIST);
    CHECK(!eventfd_write(fd, 4));
    CHECK(epoll_wait(set, output, 4, 0) == 1 && output[0].data.u64 == input.data.u64);
    CHECK(!epoll_wait(set, output, 1, 0));
    CHECK(!eventfd_write(fd, 3));
    CHECK(epoll_wait(set, output, 1, 0) == 1 && !eventfd_read(fd, &value) && value == 7);
    CHECK(!eventfd_write(fd, UINT64_MAX - 1));
    CHECK(eventfd_write(fd, 1) == -1 && errno == EAGAIN);
    CHECK(!eventfd_read(fd, &value) && value == UINT64_MAX - 1);
    input.events = EPOLLIN | EPOLLONESHOT;
    CHECK(!epoll_ctl(set, EPOLL_CTL_MOD, fd, &input));
    pthread_t producer;
    CHECK(!pthread_create(&producer, 0, Produce, &fd));
    sigset_t mask;
    sigemptyset(&mask);
    CHECK(epoll_pwait(set, output, 1, 1000, &mask) == 1 && !pthread_join(producer, 0));
    CHECK(!epoll_wait(set, output, 1, 0));
    CHECK(!epoll_ctl(set, EPOLL_CTL_MOD, fd, &input));
    const struct timespec timeout = {0, 2000000};
    CHECK(epoll_pwait2(set, output, 1, &timeout, &mask) == 1);
    CHECK(!eventfd_read(fd, &value) && value == 9);
    CHECK(!epoll_pwait2(set, output, 1, &timeout, 0));
    CHECK(!epoll_ctl(set, EPOLL_CTL_DEL, fd, 0));
    CHECK(epoll_ctl(set, EPOLL_CTL_DEL, fd, 0) < 0 && errno == ENOENT);
    CHECK(!close(fd));

    int sem = eventfd(2, EFD_SEMAPHORE);
    int alias = dup(sem);
    int parent = epoll_create(1);
    input.events = EPOLLIN;
    CHECK(!epoll_ctl(set, EPOLL_CTL_ADD, sem, &input));
    input.data.u64 = 2;
    CHECK(!epoll_ctl(set, EPOLL_CTL_ADD, alias, &input));
    CHECK(!epoll_ctl(parent, EPOLL_CTL_ADD, set, &input));
    CHECK(epoll_ctl(set, EPOLL_CTL_ADD, parent, &input) < 0 && errno == ELOOP);
    CHECK(epoll_ctl(set, EPOLL_CTL_ADD, set, &input) < 0 && errno == EINVAL);
    CHECK(!close(sem) && epoll_wait(parent, output, 1, 0) == 1);
    CHECK(epoll_wait(set, output, 1, 0) == 1);
    uint64_t first = output[0].data.u64;
    CHECK(epoll_wait(set, output, 1, 0) == 1 && first != output[0].data.u64);
    CHECK(!eventfd_read(alias, &value) && value == 1);
    CHECK(epoll_wait(set, output, 4, 0) == 2);
    CHECK(!close(alias) && !epoll_wait(parent, output, 1, 0));
    CHECK(!close(parent));

    int ends[2];
    CHECK(!pipe(ends));
    input.events = EPOLLIN | EPOLLEXCLUSIVE;
    CHECK(!epoll_ctl(set, EPOLL_CTL_ADD, ends[0], &input));
    CHECK(epoll_ctl(set, EPOLL_CTL_MOD, ends[0], &input) < 0 && errno == EINVAL);
    CHECK(write(ends[1], "p", 1) == 1 && epoll_wait(set, output, 1, 0) == 1);
    CHECK(!close(ends[1]) && epoll_wait(set, output, 1, 0) == 1 && (output[0].events & EPOLLHUP));
    CHECK(!close(ends[0]));

    int timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    struct itimerspec spec = {{0, 1000000}, {0, 2000000}};
    struct itimerspec old;
    input.events = EPOLLIN;
    CHECK(timer >= 0 && !epoll_ctl(set, EPOLL_CTL_ADD, timer, &input));
    CHECK(!timerfd_settime(timer, 0, &spec, &old) && !old.it_value.tv_sec && !old.it_value.tv_nsec);
    CHECK(epoll_wait(set, output, 1, 1000) == 1 && output[0].events == EPOLLIN);
    struct timespec delay = {0, 5000000};
    CHECK(!nanosleep(&delay, 0));
    CHECK(read(timer, &value, sizeof(value)) == 8 && value >= 2);
    CHECK(!timerfd_gettime(timer, &old) && old.it_interval.tv_nsec == 1000000);
    spec = (struct itimerspec){{0, 0}, {0, 0}};
    CHECK(!timerfd_settime(timer, 0, &spec, 0));
    CHECK(read(timer, &value, 8) == -1 && errno == EAGAIN);
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &spec.it_value));
    CHECK(!timerfd_settime(timer, TFD_TIMER_ABSTIME, &spec, 0));
    struct pollfd pollset = {.fd = set, .events = POLLIN};
    CHECK(poll(&pollset, 1, 1000) == 1 && pollset.revents == POLLIN);
    CHECK(read(timer, &value, 8) == 8 && value == 1);
    CHECK(!close(timer) && !close(set));
    timer = timerfd_create(CLOCK_MONOTONIC, 0);
    spec.it_value = (struct timespec){0, 2000000};
    CHECK(!timerfd_settime(timer, 0, &spec, 0));
    CHECK(read(timer, &value, 8) == 8 && value == 1 && !close(timer));
    static const char report[] = "events OK\n";
    CHECK(write(1, report, sizeof(report) - 1) == sizeof(report) - 1);
}

#ifdef MINIOS_NATIVE_POSIX
_Noreturn void _start(void) {
    CheckEvents();
    _exit(0);
}
#elif !defined(MINIOS_COMPARE)
int main(void) {
    CheckEvents();
    return 0;
}
#endif
