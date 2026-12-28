/**
 * @file process.cc
 * @brief Reads WASI preview 1 arguments and the optional process clock.
 */

#include "../../me.h"

#include <wasi/api.h>

namespace XOS::Me {

/**
 * @brief Copies the argument vector exposed by the runtime.
 * @return Owned arguments preserving empty strings, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Arguments> GetArguments() {
    /*
     * The host returns a pointer table into one caller-owned byte buffer.
     */
    __wasi_size_t count = 0;
    __wasi_size_t bytes = 0;
    if (__wasi_args_sizes_get(&count, &bytes) != 0) {
        return std::nullopt;
    }
    std::vector<std::uint8_t*> pointers(count);
    std::vector<std::uint8_t>  storage(bytes);
    if (__wasi_args_get(pointers.data(), storage.data()) != 0) {
        return std::nullopt;
    }

    /*
     * Preserve each argument before the shared storage expires.
     */
    Arguments result;
    result.reserve(count);
    for (const auto* pointer : pointers) {
        result.emplace_back(reinterpret_cast<const char*>(pointer));
    }
    return result;
}

/**
 * @brief Reads total user and kernel CPU time consumed by this process.
 * @return Cumulative CPU duration, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::chrono::nanoseconds> GetCpuTime() noexcept {
    /*
     * The host may implement only wall and monotonic clocks.
     */
    __wasi_timestamp_t ticks = 0;
    if (__wasi_clock_time_get(__WASI_CLOCKID_PROCESS_CPUTIME_ID, 1, &ticks) != 0) {
        return std::nullopt;
    }
    return std::chrono::nanoseconds(ticks);
}

}  // namespace XOS::Me
