/**
 * @file settings.cc
 * @brief Applies Unix process settings without raising hard resource limits.
 */

#include "../../me.h"

#include <cerrno>
#include <limits>

#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

namespace XOS::Me {

namespace {

/**
 * @brief Maps a public resource to an available native selector.
 * @param resource Resource requested by the caller.
 * @return Native selector or a negative value when unavailable.
 */
[[nodiscard]] int Selector(Resource resource) noexcept {
    /*
     * Compile only selectors defined by the target libc.
     */
    switch (resource) {
#ifdef RLIMIT_NOFILE
    case Resource::OPEN_FILES: return RLIMIT_NOFILE;
#endif
#ifdef RLIMIT_AS
    case Resource::ADDRESS_SPACE: return RLIMIT_AS;
#endif
#ifdef RLIMIT_RSS
    case Resource::RESIDENT_MEMORY: return RLIMIT_RSS;
#endif
#ifdef RLIMIT_DATA
    case Resource::DATA: return RLIMIT_DATA;
#endif
#ifdef RLIMIT_STACK
    case Resource::STACK: return RLIMIT_STACK;
#endif
#ifdef RLIMIT_CORE
    case Resource::CORE: return RLIMIT_CORE;
#endif
#ifdef RLIMIT_FSIZE
    case Resource::FILE_SIZE: return RLIMIT_FSIZE;
#endif
#ifdef RLIMIT_CPU
    case Resource::CPU_TIME: return RLIMIT_CPU;
#endif
    default: return -1;
    }
}

}  // namespace

/**
 * @brief Reads the native nice value or Windows priority class.
 * @return Native scheduling priority, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<int> GetPriority() noexcept {
    /*
     * A nice value of -1 is legitimate. Only errno distinguishes failure.
     */
    errno              = 0;
    const int priority = getpriority(PRIO_PROCESS, getpid());
    if (priority == -1 && errno != 0) {
        return std::nullopt;
    }
    return priority;
}

/**
 * @brief Requests a new priority, subject to scheduler permissions.
 * @param priority Native nice value or Windows priority class.
 * @return True on success, false on rejection or lack of platform support.
 */
[[nodiscard]] bool SetPriority(int priority) noexcept {
    /*
     * Avoid silently clamping an out-of-range request on Unix.
     */
    return priority >= -20 && priority <= 19 && setpriority(PRIO_PROCESS, getpid(), priority) == 0;
}

/**
 * @brief Reads the process limits for one resource.
 * @param resource Resource and units to query.
 * @return Soft and hard bounds, or nullopt on failure or unsupported hosts.
 */
[[nodiscard]] std::optional<ResourceLimit> GetResourceLimit(Resource resource) noexcept {
    /*
     * A missing outer optional denotes a failed lookup, unlike an unlimited bound.
     */
    const int selector = Selector(resource);
    rlimit    limits{};
    if (selector < 0 || getrlimit(selector, &limits) != 0) {
        return std::nullopt;
    }

    /*
     * Translate both native infinity sentinels independently.
     */
    ResourceLimit result;
    if (limits.rlim_cur != RLIM_INFINITY) {
        result.soft_ = limits.rlim_cur;
    }
    if (limits.rlim_max != RLIM_INFINITY) {
        result.hard_ = limits.rlim_max;
    }
    return result;
}

/**
 * @brief Updates only the soft bound. Serialize concurrent limit changes externally.
 * @param resource Resource whose soft bound should change.
 * @param value New bound in native resource units, nullopt for unlimited.
 * @return True on success, false for unsupported, invalid or denied requests.
 */
[[nodiscard]] bool SetSoftResourceLimit(
    Resource                     resource,
    std::optional<std::uint64_t> value) noexcept {
    /*
     * Read and preserve the hard bound. A finite request must fit rlim_t and
     * cannot use the sentinel reserved for infinity.
     */
    const int selector = Selector(resource);
    rlimit    limits{};
    if (selector < 0 || getrlimit(selector, &limits) != 0 ||
        (value && (*value > std::numeric_limits<rlim_t>::max() || *value == RLIM_INFINITY))) {
        return false;
    }

    /*
     * Never turn an unlimited request into a finite one by clamping it.
     */
    limits.rlim_cur = value ? static_cast<rlim_t>(*value) : RLIM_INFINITY;
    if (limits.rlim_max != RLIM_INFINITY && (!value || limits.rlim_cur > limits.rlim_max)) {
        return false;
    }
    return setrlimit(selector, &limits) == 0;
}

/**
 * @brief Changes the process file creation mask. Coordinate all file creation externally.
 * @param mask Permission bits to clear, in the range 0000 through 0777.
 * @return Previous mask for restoration, or nullopt on failure or unsupported hosts.
 */
[[nodiscard]] std::optional<unsigned> SetFileCreationMask(unsigned mask) noexcept {
    /*
     * Reject stray bits before changing any process-wide state.
     */
    if (mask > 0777) {
        return std::nullopt;
    }
    return umask(static_cast<mode_t>(mask));
}

}  // namespace XOS::Me
