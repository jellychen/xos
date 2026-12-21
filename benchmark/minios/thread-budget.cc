/**
 * @file thread-budget.cc
 * @brief Exercises socket and thread rollback and recovery on a small user memory budget.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sys/mman.h"
#if MINIOS_MODULE_local_sockets
#include "user/include/sys/socket.h"
#endif
#include "user/include/unistd.h"

namespace {

/**
 * @brief Writes from a worker stack to the parent's stack.
 * @param context Address of the shared test value.
 * @return The same address after publishing the new value.
 */
void* Worker(void* context) noexcept {
    ++*static_cast<unsigned*>(context);
    return context;
}

/**
 * @brief Consumes all remaining frames and checks their initial contents.
 * @param slots Scratch mappings to reclaim after the pressure test.
 * @param count Existing mappings on entry and total retained on return.
 */
void Exhaust(void* (&slots)[32], unsigned& count) noexcept {
    while (count < 32) {
        auto* page =
            mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED) {
            break;
        }
        auto* bytes = static_cast<volatile unsigned char*>(page);
        if (bytes[0] || bytes[4095]) {
            _exit(101);
        }
        bytes[0]       = 47;
        bytes[4095]    = 89;
        slots[count++] = page;
    }
    if (count < 3 || count >= 32 || errno != ENOMEM) {
        _exit(102);
    }
}

#if MINIOS_MODULE_local_sockets
/**
 * @brief Exhausts physical memory, retries endpoint creation and verifies receive-ring rollback.
 * @param slots Mapped scratch pages that can be returned one at a time.
 * @param count Number of scratch mappings remaining.
 */
void CheckPair(void** slots, unsigned& count) noexcept {
    int pair[]{-1, -2};
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair) != -1 || errno != ENOMEM ||
        pair[0] != -1 || pair[1] != -2 || munmap(slots[--count], 4096) ||
        socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair)) {
        _exit(108);
    }

    /*
     * One byte fits inside the endpoint. Growing the queue needs a separate frame.
     * The failed promotion must leave the prefix readable exactly once.
     */
    char payload[160]{};
    payload[0]   = 'b';
    payload[159] = 'c';
    char data[161]{};
    if (send(pair[0], "a", 1, 0) != 1 || send(pair[0], payload, sizeof(payload), 0) != -1 ||
        errno != ENOMEM || recv(pair[1], data, sizeof(data), MSG_PEEK) != 1 || data[0] != 'a' ||
        munmap(slots[--count], 4096) ||
        send(pair[0], payload, sizeof(payload), 0) != sizeof(payload) ||
        recv(pair[1], data, sizeof(data), 0) != sizeof(data) || data[0] != 'a' ||
        __builtin_memcmp(data + 1, payload, sizeof(payload)) || recv(pair[1], data, 1, 0) != -1 ||
        errno != EAGAIN || close(pair[0]) || close(pair[1])) {
        _exit(109);
    }
}
#endif

}  // namespace

/**
 * @brief Consumes every free frame, retries creation and checks stack reclamation.
 */
extern "C" [[noreturn]] void _start() noexcept {
    void*    slots[32]{};
    unsigned count = 0;
    Exhaust(slots, count);
#if MINIOS_MODULE_local_sockets
    const auto before = count;
    CheckPair(slots, count);
    Exhaust(slots, count);
    if (count != before) {
        _exit(110);
    }
    constexpr int marker = 69;
#else
    constexpr int marker = 62;
#endif

    unsigned  value = 0;
    pthread_t id{};
    for (unsigned i = 0; i < 3; ++i) {
        if (pthread_create(&id, nullptr, Worker, &value) != EAGAIN || value ||
            munmap(slots[--count], 4096)) {
            _exit(103 + i);
        }
    }
    for (unsigned i = 0; i < 8; ++i) {
        void* result = nullptr;
        if (pthread_create(&id, nullptr, Worker, &value) || pthread_join(id, &result) ||
            result != &value || value != i + 1) {
            _exit(106);
        }
    }
    while (count) {
        auto* bytes = static_cast<volatile unsigned char*>(slots[--count]);
        if (bytes[0] != 47 || bytes[4095] != 89 || munmap(slots[count], 4096)) {
            _exit(107);
        }
    }
    _exit(marker);
}
