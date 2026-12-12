/**
 * @file result.h
 * @brief Reports failures across native WebRTC backends.
 */

#ifndef XOS_RTC_RESULT_H
#define XOS_RTC_RESULT_H

#include "../../common/types/result.h"

#include <string>

namespace XOS::Rtc {

/**
 * @brief Selects a recovery action for a failed operation.
 */
enum class ErrorCode {
    /**
     * @brief Correct the input and retry.
     */
    INVALID_ARGUMENT,
    /**
     * @brief Complete the preceding negotiation step or start a new session.
     */
    INVALID_STATE,
    /**
     * @brief Wait for the transport or device and retry.
     */
    NOT_READY,
    /**
     * @brief The negotiation deadline elapsed. Start a new session.
     */
    TIMEOUT,
    /**
     * @brief The signaling service rejected the exchange or became unavailable.
     */
    SIGNALING,
    /**
     * @brief ICE, DTLS or SCTP failed. Check the connection before retrying with a new session.
     */
    CONNECTION_FAILED,
    /**
     * @brief Inspect the native diagnostic and connectivity.
     */
    BACKEND,
    /**
     * @brief This build has no native RTC backend. Disable calling on this target.
     */
    UNSUPPORTED
};

/**
 * @brief An operation failure with an actionable category and native diagnostic.
 */
struct Error {
    /**
     * @brief Category shared by every target.
     */
    ErrorCode code_;
    /**
     * @brief Description identifying the operation and its cause.
     */
    std::string message_;
};
/**
 * @brief Owns either a value or a diagnostic.
 * @tparam T Successful payload or void.
 */
template <class T>
using Result = Common::Result<T, Error>;

}

#endif
