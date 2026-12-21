/**
 * @file thread-messages.cc
 * @brief Exercises native priority queues through descriptors shared by threads and children.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/limits.h"
#include "user/include/mqueue.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/signal.h"
#include "user/include/string.h"
#include "user/include/sys/select.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

namespace {

constexpr mq_attr kShape{0, 3, 4, 0};
constexpr int     kCreate = O_CREAT | O_EXCL | O_RDWR;
constinit char    g_block[4080]{};

/**
 * @brief Competes for a single name while retaining the winner's descriptor.
 * @param output Receives the descriptor or the exclusive-open failure.
 * @return Null after recording the result.
 */
void* Create(void* output) noexcept {
    const mqd_t fd             = mq_open("/race", kCreate, 0600, &kShape);
    *static_cast<int*>(output) = fd < 0 ? -errno : fd;
    return nullptr;
}

/**
 * @brief Checks atomic creation, rollback, access checks and name reuse.
 */
void Lifetime() noexcept {
    const mq_attr invalid{};
    if (mq_open("bad", kCreate, 0600, &kShape) != -1 || errno != EINVAL ||
        mq_open("/race", kCreate, 0600, &invalid) != -1 || errno != EINVAL ||
        mq_open("/race", O_RDONLY) != -1 || errno != ENOENT) {
        _exit(101);
    }
    int       a{}, b{};
    pthread_t peer{};
    if (pthread_create(&peer, nullptr, Create, &a)) {
        _exit(102);
    }
    Create(&b);
    if (pthread_join(peer, nullptr) || !((a >= 0 && b == -EEXIST) || (b >= 0 && a == -EEXIST))) {
        _exit(103);
    }
    const auto old = a >= 0 ? a : b;
    if (mq_unlink("/race") || mq_send(old, "o", 1, 1)) {
        _exit(104);
    }
    const auto fresh = mq_open("/race", O_CREAT | O_EXCL | O_RDONLY | O_NONBLOCK, 0400, &kShape);
    char       data[4]{};
    if (fresh < 0 || mq_open("/race", O_WRONLY) != -1 || errno != EACCES ||
        mq_send(fresh, "x", 1, 0) != -1 || errno != EBADF ||
        mq_receive(fresh, data, 4, nullptr) != -1 || errno != EAGAIN ||
        mq_receive(old, data, 4, nullptr) != 1 || data[0] != 'o' || mq_close(old) ||
        mq_close(old) != -1 || errno != EBADF || mq_unlink("/race") || mq_close(fresh) ||
        mq_unlink("/race") != -1 || errno != ENOENT) {
        _exit(105);
    }
    if (mq_close(1) != -1 || errno != EBADF || fcntl(1, F_GETFD) < 0) {
        _exit(106);
    }
}

/**
 * @brief Verifies descriptor exhaustion rolls back publication and preserves aliases.
 */
void Capacity() noexcept {
    const long limit = sysconf(_SC_MQ_OPEN_MAX);
    const auto fd    = mq_open("/capacity", kCreate, 0600, &kShape);
    if (fd < 0 || limit < _POSIX_MQ_OPEN_MAX || limit != sysconf(_SC_OPEN_MAX) ||
        sysconf(_SC_MQ_PRIO_MAX) != MQ_PRIO_MAX || limit <= fd + 1) {
        _exit(133);
    }
    for (int slot = fd + 1; slot < limit; ++slot) {
        if (dup(fd) != slot) {
            _exit(134);
        }
    }
    mq_attr           status{};
    constexpr mq_attr flags{O_NONBLOCK, 0, 0, 0};
    if (mq_open("/rollback", kCreate, 0600, &kShape) != -1 || errno != EMFILE ||
        mq_open("/capacity", O_RDWR) != -1 || errno != EMFILE ||
        mq_setattr(fd + 1, &flags, nullptr) || mq_getattr(fd, &status) ||
        status.mq_flags != O_NONBLOCK) {
        _exit(135);
    }
    for (int slot = fd + 1; slot < limit; ++slot) {
        if (mq_close(slot)) {
            _exit(136);
        }
    }
    const auto retry = mq_open("/rollback", kCreate, 0600, &kShape);
    if (retry != fd + 1 || mq_unlink("/rollback") || mq_close(retry) || mq_unlink("/capacity") ||
        mq_close(fd)) {
        _exit(137);
    }
}

/**
 * @brief Confirms queue occupancy is visible to descriptor observers.
 * @param fd Live queue descriptor.
 * @param expected Expected read and write directions.
 */
void Ready(int fd, short expected) noexcept {
    pollfd entry{fd, POLLIN | POLLOUT, 0};
    if (poll(&entry, 1, 0) != 1 || entry.revents != expected) {
        _exit(107);
    }
#if MINIOS_MODULE_select
    fd_set reads{}, writes{};
    FD_SET(fd, &reads);
    FD_SET(fd, &writes);
    timeval zero{};
    if (select(fd + 1, &reads, &writes, nullptr, &zero) !=
            (!!(expected & POLLIN) + !!(expected & POLLOUT)) ||
        !!FD_ISSET(fd, &reads) != !!(expected & POLLIN) ||
        !!FD_ISSET(fd, &writes) != !!(expected & POLLOUT)) {
        _exit(108);
    }
#endif
}

/**
 * @brief Checks description flags, ordering, boundaries and failed copy rollback.
 */
void Records() noexcept {
    const auto    q     = mq_open("/records", kCreate, 0600, &kShape);
    const auto    other = mq_open("/records", O_WRONLY);
    const mq_attr flags{O_NONBLOCK, 1, 1, 1};
    mq_attr       old{};
    char          data[4]{};
    auto*         bad = reinterpret_cast<char*>(UINTPTR_MAX);
    if (q < 0 || other < 0 || mq_unlink("/records") || mq_receive(other, data, 4, nullptr) != -1 ||
        errno != EBADF || mq_setattr(q, &flags, reinterpret_cast<mq_attr*>(bad)) != -1 ||
        errno != EFAULT || mq_setattr(q, &flags, &old) || old.mq_flags || old.mq_maxmsg != 3 ||
        old.mq_msgsize != 4 || old.mq_curmsgs || mq_getattr(other, &old) || old.mq_flags ||
        mq_getattr(q, &old) || old.mq_flags != O_NONBLOCK || old.mq_maxmsg != 3 ||
        old.mq_msgsize != 4 || old.mq_curmsgs) {
        _exit(109);
    }
    Ready(q, POLLOUT);
    if (mq_send(q, bad, 1, 0) != -1 || errno != EFAULT || mq_send(q, "extra", 5, 0) != -1 ||
        errno != EMSGSIZE || mq_send(q, "x", 1, MQ_PRIO_MAX) != -1 || errno != EINVAL ||
        mq_send(other, "", 0, 0)) {
        _exit(110);
    }
    Ready(q, POLLOUT | POLLIN);
    if (mq_send(q, "a", 1, MQ_PRIO_MAX - 1) || mq_send(other, "b", 1, MQ_PRIO_MAX - 1) ||
        mq_send(q, "x", 1, 0) != -1 || errno != EAGAIN || mq_getattr(other, &old) ||
        old.mq_curmsgs != 3) {
        _exit(111);
    }
    Ready(q, POLLIN);
    unsigned priority = 0;
    if (mq_receive(q, data, 3, &priority) != -1 || errno != EMSGSIZE ||
        mq_receive(q, bad, 4, &priority) != -1 || errno != EFAULT ||
        mq_receive(q, data, 4, reinterpret_cast<unsigned*>(bad)) != -1 || errno != EFAULT ||
        data[0] || mq_receive(q, data, 4, &priority) != 1 || data[0] != 'a' ||
        priority != MQ_PRIO_MAX - 1 || mq_receive(q, data, 4, nullptr) != 1 || data[0] != 'b' ||
        mq_receive(q, data, 4, &priority) != 0 || priority ||
        mq_receive(q, data, 4, nullptr) != -1 || errno != EAGAIN || mq_close(other) ||
        mq_close(q)) {
        _exit(112);
    }
}

/**
 * @brief Verifies registration ownership across close, fork and queue transitions.
 */
void Notifications() noexcept {
    sigset_t   blocked{}, saved{};
    const auto q      = mq_open("/arrival", kCreate, 0600, &kShape);
    const auto second = mq_open("/arrival", O_RDWR);
    sigevent   event{};
    event.sigev_notify          = SIGEV_SIGNAL;
    event.sigev_signo           = SIGUSR1;
    event.sigev_value.sival_int = 41;
    if (q < 0 || second < 0 || mq_unlink("/arrival") || sigaddset(&blocked, SIGUSR1) ||
        sigprocmask(SIG_BLOCK, &blocked, &saved) || mq_notify(second, &event) ||
        mq_notify(q, &event) != -1 || errno != EBUSY || mq_close(second) || mq_notify(q, &event)) {
        _exit(113);
    }
    const auto child = fork();
    if (!child) {
        _exit(mq_notify(q, nullptr) || mq_send(q, "x", 1, 1));
    }
    int       status = -1;
    siginfo_t info{};
    timespec  zero{};
    if (child < 0 || waitpid(child, &status, 0) != child || status ||
        sigtimedwait(&blocked, &info, &zero) != SIGUSR1 || info.si_code != SI_MESGQ ||
        info.si_value.sival_int != 41 || info.si_pid != child) {
        _exit(114);
    }
    char data[4]{};
    if (mq_notify(q, &event) || mq_send(q, "y", 1, 1) ||
        sigtimedwait(&blocked, &info, &zero) != -1 || errno != EAGAIN ||
        mq_receive(q, data, 4, nullptr) != 1 || data[0] != 'x' ||
        mq_receive(q, data, 4, nullptr) != 1 || data[0] != 'y' || mq_send(q, "z", 1, 1) ||
        sigtimedwait(&blocked, &info, &zero) != SIGUSR1 || mq_receive(q, data, 4, nullptr) != 1 ||
        data[0] != 'z') {
        _exit(115);
    }
    event.sigev_notify = SIGEV_NONE;
    if (mq_notify(q, &event) || mq_send(q, "n", 1, 0) || mq_notify(q, &event) ||
        mq_notify(q, nullptr) || mq_close(q) || sigprocmask(SIG_SETMASK, &saved, nullptr)) {
        _exit(116);
    }
}

/**
 * @brief Waits for one byte on a shared queue.
 * @param argument Address of the shared descriptor.
 * @return Original argument on success.
 */
void* Receiver(void* argument) noexcept {
    char bytes[4]{};
    return mq_receive(*static_cast<mqd_t*>(argument), bytes, 4, nullptr) == 1 && bytes[0] == 'a'
               ? argument
               : nullptr;
}

/**
 * @brief Waits for capacity on a full queue.
 * @param argument Address of the shared descriptor.
 * @return Original argument after committing one record.
 */
void* Sender(void* argument) noexcept {
    return mq_send(*static_cast<mqd_t*>(argument), "b", 1, 1) ? nullptr : argument;
}

/**
 * @brief Checks absolute deadlines, receiver wakeup and deferred cancellation.
 */
void Blocking() noexcept {
    const mq_attr  attr{0, 1, 4, 0};
    auto           q = mq_open("/wait", kCreate, 0600, &attr);
    const timespec invalid{0, 1000000000}, past{}, pause{0, 3000000};
    timespec       expiry{}, now{};
    char           data[4]{};
    if (q < 0 || mq_unlink("/wait") || mq_timedreceive(q, data, 4, nullptr, &invalid) != -1 ||
        errno != EINVAL || mq_timedreceive(q, data, 4, nullptr, &past) != -1 ||
        errno != ETIMEDOUT || mq_timedsend(q, "a", 1, 1, &past) ||
        clock_gettime(CLOCK_REALTIME, &expiry)) {
        _exit(124);
    }
    expiry.tv_nsec += pause.tv_nsec;
    if (expiry.tv_nsec >= 1000000000) {
        expiry.tv_nsec -= 1000000000;
        ++expiry.tv_sec;
    }
    if (mq_timedsend(q, "b", 1, 1, &expiry) != -1 || errno != ETIMEDOUT ||
        clock_gettime(CLOCK_REALTIME, &now) || now.tv_sec < expiry.tv_sec ||
        (now.tv_sec == expiry.tv_sec && now.tv_nsec < expiry.tv_nsec) ||
        mq_timedreceive(q, data, 4, nullptr, &past) != 1 || data[0] != 'a') {
        _exit(125);
    }

    pthread_t peer{};
    void*     result = nullptr;
    if (mq_send(q, "a", 1, 0) || pthread_create(&peer, nullptr, Sender, &q) ||
        nanosleep(&pause, nullptr) || mq_receive(q, data, 4, nullptr) != 1 || data[0] != 'a' ||
        pthread_join(peer, &result) || result != &q || mq_receive(q, data, 4, nullptr) != 1 ||
        data[0] != 'b') {
        _exit(132);
    }
    sigevent silent{};
    silent.sigev_notify = SIGEV_NONE;
    if (mq_notify(q, &silent) || pthread_create(&peer, nullptr, Receiver, &q) ||
        nanosleep(&pause, nullptr) || mq_send(q, "a", 1, 0) || pthread_join(peer, &result) ||
        result != &q || mq_notify(q, &silent) != -1 || errno != EBUSY) {
        _exit(126);
    }
    if (pthread_create(&peer, nullptr, Receiver, &q) || nanosleep(&pause, nullptr) ||
        pthread_cancel(peer) || pthread_join(peer, &result) || result != PTHREAD_CANCELED ||
        mq_send(q, "a", 1, 0) || mq_notify(q, &silent) || mq_close(q)) {
        _exit(127);
    }
}

constinit volatile sig_atomic_t g_delivered = 0;

/**
 * @brief Records delivery while a timed receive is blocked.
 * @param number Signal dispatched on the receiver.
 */
void Observe(int number) noexcept {
    g_delivered = number;
}

/**
 * @brief Sends a directed signal after giving the receiver time to block.
 * @param argument Address of the receiver thread identifier.
 * @return Null when the signal was queued successfully.
 */
void* Interrupt(void* argument) noexcept {
    constexpr timespec delay{0, 3000000};
    if (nanosleep(&delay, nullptr) || pthread_kill(*static_cast<pthread_t*>(argument), SIGUSR1)) {
        return argument;
    }
    return nullptr;
}

/**
 * @brief Checks interruption preserves both the blocked receive and the next message.
 */
void Interrupted() noexcept {
    struct sigaction action{};
    action.sa_handler = Observe;
    auto       target = pthread_self();
    pthread_t  worker{};
    timespec   deadline{};
    const auto q = mq_open("/interrupt", kCreate, 0600, &kShape);
    if (q < 0 || mq_unlink("/interrupt") || sigaction(SIGUSR1, &action, nullptr) ||
        clock_gettime(CLOCK_REALTIME, &deadline) ||
        pthread_create(&worker, nullptr, Interrupt, &target)) {
        _exit(138);
    }
    ++deadline.tv_sec;
    void* result = nullptr;
    char  data[4]{};
    if (mq_timedreceive(q, data, sizeof(data), nullptr, &deadline) != -1 || errno != EINTR ||
        g_delivered != SIGUSR1 || pthread_join(worker, &result) || result ||
        mq_send(q, "ok", 2, 1) || mq_receive(q, data, sizeof(data), nullptr) != 2 ||
        memcmp(data, "ok", 2) || mq_close(q)) {
        _exit(139);
    }
}

/**
 * @brief Exhausts physical records, releases one frame, retries and drains the queue.
 */
void Exhaust() noexcept {
    const mq_attr shape{0, 65536, sizeof(g_block), 0};
    const auto    q = mq_open("/pressure", kCreate | O_NONBLOCK, 0600, &shape);
    if (q < 0 || mq_unlink("/pressure")) {
        _exit(128);
    }
    unsigned count = 0;
    while (count < 8192 && !mq_send(q, g_block, sizeof(g_block), 0)) {
        ++count;
    }
    mq_attr state{};
    if (!count || count == 8192 || errno != ENOMEM || mq_getattr(q, &state) ||
        state.mq_curmsgs != static_cast<long>(count) ||
        mq_receive(q, g_block, sizeof(g_block), nullptr) != sizeof(g_block) ||
        mq_send(q, g_block, sizeof(g_block), 0)) {
        _exit(129);
    }
    while (count--) {
        if (mq_receive(q, g_block, sizeof(g_block), nullptr) != sizeof(g_block)) {
            _exit(130);
        }
    }
    if (mq_getattr(q, &state) || state.mq_curmsgs || mq_close(q)) {
        _exit(131);
    }
}

/**
 * @brief Times validated send and receive pairs for the native user ABI.
 */
void Measure() noexcept {
    const auto q = mq_open("/bench", kCreate, 0600, &kShape);
    timespec   start{}, stop{};
    if (q < 0 || mq_unlink("/bench") || clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(118);
    }
    for (unsigned i = 0; i < 64; ++i) {
        char     data[4]{};
        unsigned priority = 0;
        if (mq_send(q, "data", 4, 7) || mq_receive(q, data, 4, &priority) != 4 || priority != 7 ||
            memcmp(data, "data", 4)) {
            _exit(119);
        }
    }
    if (clock_gettime(CLOCK_MONOTONIC, &stop) || mq_close(q)) {
        _exit(121);
    }
    const auto elapsed = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (elapsed < 64 || elapsed > UINT32_MAX) {
        _exit(122);
    }
    const auto average = static_cast<unsigned>(elapsed) / 64;
    char       text[]  = "messages 00000000\n";
    for (unsigned i = 0; i < 8; ++i) {
        text[9 + i] = "0123456789abcdef"[(average >> (28 - 4 * i)) & 15];
    }
    if (write(1, text, sizeof(text) - 1) != sizeof(text) - 1) {
        _exit(123);
    }
}

}  // namespace

/**
 * @brief Reports success after queue lifetime, delivery and concurrency checks.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Lifetime();
    Capacity();
    Records();
    Notifications();
    Blocking();
    Interrupted();
    Exhaust();
    Measure();
    _exit(67);
}
