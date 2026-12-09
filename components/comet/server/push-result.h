/**
 * @file push-result.h
 * @brief Selects compression and reports asynchronous push admission.
 */

#ifndef XOS_COMET_PUSH_RESULT_H
#define XOS_COMET_PUSH_RESULT_H

#include <cstddef>
#include <functional>
#include <system_error>

namespace XOS::Comet {

/**
 * @brief Selects the wire encoding of a push.
 */
enum class Compression {
    /**
     * @brief Send the original payload.
     */
    NONE,
    /**
     * @brief Use an LZ4 block when doing so reduces the wire size.
     */
    LZ4,
};

/**
 * @brief Reports local transport admission on the server I/O thread.
 */
struct PushResult {
    /**
     * @brief Number of target sessions selected when processing the request.
     */
    std::size_t targeted_ = 0;
    /**
     * @brief Number of transports that accepted the frame for sending.
     */
    std::size_t queued_ = 0;
    /**
     * @brief First per-target error, or a request-level failure.
     */
    std::error_code error_{};
};

/**
 * @brief Optional callback for a successfully submitted push request.
 */
using PushHandler = std::function<void(const PushResult&)>;

}  // namespace XOS::Comet

#endif
