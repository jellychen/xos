/**
 * @file fault-sites.cc
 * @brief Uninstrumented controller for Clang basic-block probes in the engine library.
 */

#include "fault-injector.h"

#include <cerrno>
#include <cstdint>

#include <pthread.h>
#include <sched.h>

namespace XOS::Strata::Detail {
namespace {

/*
 * Each exec starts with a fresh zeroed bitmap. The low bit distinguishes a
 * maintenance worker from the caller even at the same compiler probe.
 */
constexpr unsigned kLimit = kSiteStride;
unsigned           guards = 0;
unsigned char      visited[kLimit]{};
int                channel  = -1;
int                selected = 0;
int                policy   = 0;
pthread_t          owner{};

}

/**
 * @brief Enable observations only between the arm and acknowledgement messages.
 * @param pipe Controller descriptor.
 * @param target Encoded guard to interrupt, or zero to enumerate unique guards.
 */
void ArmSites(int pipe, int target) {
    owner    = pthread_self();
    selected = target % kSiteStride;
    policy   = target / kSiteStride;
    __atomic_store_n(&channel, pipe, __ATOMIC_RELEASE);
}

/**
 * @brief Prevent callbacks after the final acknowledgement.
 */
void DisarmSites() {
    __atomic_store_n(&channel, -1, __ATOMIC_RELEASE);
}

/**
 * @brief Give each guard a stable ordinal within this executable across exec and ASLR.
 * @param first First guard in this image.
 * @param last Exclusive end.
 */
extern "C" void __sanitizer_cov_trace_pc_guard_init(std::uint32_t* first, std::uint32_t* last) {
    if (first == last || *first) {
        return;
    }
    for (; first != last; ++first) {
        if (++guards >= kLimit / 2) {
            _exit(98);
        }
        *first = guards;
    }
}

/**
 * @brief Report a calibration visit or block at the requested point for the parent to kill.
 * @param guard Compiler-generated site in the filesystem or platform implementation.
 */
extern "C" void __sanitizer_cov_trace_pc_guard(std::uint32_t* guard) {
    const int fd = __atomic_load_n(&channel, __ATOMIC_ACQUIRE);
    if (fd < 0) {
        return;
    }
    const int  worker  = !pthread_equal(owner, pthread_self());
    const int  key     = static_cast<int>(*guard) * 2 + worker;
    const bool tracing = policy == 1 || policy == 4;
    if ((!policy && selected && selected != key) ||
        __atomic_exchange_n(&visited[key], 1, __ATOMIC_RELAXED)) {
        return;
    }
    const int saved = errno;
    /*
     * The first retry reproduces the pipe traffic of the census. Subsequent
     * retries vary scheduling on only one thread. A progress message is
     * never a hit and may never count as a successful interruption.
     */
    if (selected && selected != key) {
        if (tracing) {
            const FaultNotice progress{key, 12, worker, 0};
            if (write(fd, &progress, sizeof(progress)) != sizeof(progress)) {
                _exit(99);
            }
        } else if (worker == (policy % 2)) {
            sched_yield();
        }
        errno = saved;
        return;
    }
    const FaultNotice notice{key, 11, worker, 0};
    if (write(fd, &notice, sizeof(notice)) != sizeof(notice)) {
        _exit(99);
    }
    if (selected) {
        for (;;) {
            pause();
        }
    }
    errno = saved;
}

}
