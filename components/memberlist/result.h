/**
 * @file result.h
 * @brief Completion status shared by blocking and asynchronous operations.
 */

#ifndef XOS_MEMBERLIST_RESULT_H
#define XOS_MEMBERLIST_RESULT_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <system_error>
#include <vector>

namespace XOS::Memberlist {

/**
 * @brief Describes the outcome of a completed operation.
 */
struct Result {
    /**
     * @brief Zero on success or a portable error code on failure.
     */
    std::error_code error_;

    /**
     * @brief Number of seeds joined by a Join operation.
     */
    std::size_t joined_ = 0;

    /**
     * @brief Elapsed time for an acknowledged Ping.
     */
    std::chrono::steady_clock::duration round_trip_{};

    /**
     * @brief Application payload returned by a Ping acknowledgement.
     */
    std::vector<std::uint8_t> payload_;

    /**
     * @brief Checks the operation status.
     * @return True on success.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return !error_;
    }
};

}

#endif
