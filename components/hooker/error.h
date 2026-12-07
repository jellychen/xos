/**
 * @file error.h
 * @brief Describes startup, input delivery, and shutdown failures.
 */

#ifndef NXR_HOOKER_ERROR_H
#define NXR_HOOKER_ERROR_H

#include <cstdint>
#include <string_view>

namespace XOS::Hooker {

/**
 * @brief Classifies errors for programmatic recovery.
 */
enum class ErrorCode {
    /**
     * @brief Correct an invalid device selection or queue capacity.
     */
    INVALID_ARGUMENT,
    /**
     * @brief Use a platform, session, or build with a supported input backend.
     */
    UNSUPPORTED,
    /**
     * @brief Start the hook from an accessible interactive desktop session.
     */
    SESSION_UNAVAILABLE,
    /**
     * @brief Grant input monitoring permission or connect as an authorized user.
     */
    PERMISSION_DENIED,
    /**
     * @brief Release resources before opening another hook.
     */
    RESOURCE_EXHAUSTED,
    /**
     * @brief Inspect the operation and native error code.
     */
    SYSTEM_ERROR,
    /**
     * @brief The session ended or capture was interrupted. Open a new hook.
     */
    BACKEND_DISCONNECTED,
    /**
     * @brief Reset any derived input state and continue reading the stream.
     */
    QUEUE_OVERFLOW,
    /**
     * @brief The caller stopped this hook.
     */
    STOPPED,
};

/**
 * @brief An allocation-free diagnostic that can outlive the hook.
 */
struct Error {
    /**
     * @brief Stable error classification.
     */
    ErrorCode code_ = ErrorCode::SYSTEM_ERROR;
    /**
     * @brief Operation and recovery context.
     */
    std::string_view message_;
    /**
     * @brief Backend-specific code, or zero if absent.
     */
    std::uint32_t native_code_ = 0;
};

}  // namespace XOS::Hooker

#endif  // NXR_HOOKER_ERROR_H
