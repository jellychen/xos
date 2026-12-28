/**
 * @file process.cc
 * @brief Reads executable links, argument bytes and memory from procfs.
 */

#include "../../native.h"

#include <fstream>

#include <unistd.h>

namespace XOS::Me {

/**
 * @brief Queries the program image independently of its mutable name.
 * @return Owned native image path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetExecutablePath() {
    /*
     * readlink omits the terminator. A full buffer may indicate truncation.
     */
    std::string path(256, '\0');
    for (;;) {
        /*
         * Retry only truncated reads and guard the doubling operation.
         */
        const auto size = readlink("/proc/self/exe", path.data(), path.size());
        if (size <= 0) {
            return std::nullopt;
        }
        if (static_cast<std::size_t>(size) < path.size()) {
            path.resize(size);
            return path;
        }
        if (path.size() > path.max_size() / 2) {
            return std::nullopt;
        }
        path.resize(path.size() * 2);
    }
}

/**
 * @brief Copies the argument vector exposed by the runtime.
 * @return Owned arguments preserving empty strings, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Arguments> GetArguments() {
    /*
     * Only NUL separates arguments. Preserve spaces, newlines and empty arguments.
     */
    std::ifstream input("/proc/self/cmdline", std::ios::binary);
    Arguments     arguments;
    std::string   argument;
    while (std::getline(input, argument, '\0')) {
        arguments.push_back(argument);
    }
    if (input.bad() || !input.eof()) {
        return std::nullopt;
    }
    return arguments;
}

namespace Detail {

/**
 * @brief Collects current resident, peak and virtual memory where available.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadMemory(ResourceUsage& usage) {
    /*
     * The first two statm fields count virtual and resident pages respectively.
     */
    std::ifstream input("/proc/self/statm");
    std::uint64_t mapped   = 0;
    std::uint64_t resident = 0;
    const auto    pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize > 0 && input >> mapped >> resident && mapped <= UINT64_MAX / pageSize &&
        resident <= UINT64_MAX / pageSize) {
        usage.virtual_memory_bytes_  = mapped * pageSize;
        usage.resident_memory_bytes_ = resident * pageSize;
    }
}

}  // namespace Detail

}  // namespace XOS::Me
