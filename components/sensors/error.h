/**
 * @file error.h
 * @brief Reports a sensor failure with its native diagnostic code.
 */

#ifndef XOS_SENSORS_ERROR_H
#define XOS_SENSORS_ERROR_H

#include "../../common/types/result.h"

#include <cstdint>
#include <string_view>

namespace XOS::Sensors {

/**
 * @brief Identifies a failure regardless of the operating system.
 */
enum class ErrorCode {
    /**
     * @brief The current build or runtime has no usable system provider.
     */
    UNSUPPORTED_PLATFORM,
    /**
     * @brief The sensor or runtime does not provide the requested feature.
     */
    UNSUPPORTED_FEATURE,
    /**
     * @brief No matching sensor is currently available.
     */
    NOT_FOUND,
    /**
     * @brief The system refused access to the sensor.
     */
    PERMISSION_DENIED,
    /**
     * @brief The device or session is temporarily unavailable.
     */
    BUSY,
    /**
     * @brief The session has not been started or was stopped.
     */
    NOT_RUNNING,
    /**
     * @brief The deadline passed without a usable reading.
     */
    TIMEOUT,
    /**
     * @brief An option or identifier is invalid.
     */
    INVALID_ARGUMENT,
    /**
     * @brief The provider returned malformed measurement data.
     */
    INVALID_READING,
    /**
     * @brief The device disappeared during a session.
     */
    DISCONNECTED,
    /**
     * @brief The system sensor service or hardware failed.
     */
    DEVICE_ERROR,
    /**
     * @brief An application filter or subscriber threw an exception.
     */
    CALLBACK_FAILED,
    /**
     * @brief Memory or another required resource could not be allocated.
     */
    RESOURCE_EXHAUSTED,
    /**
     * @brief The caller requested cancellation.
     */
    CANCELLED,
};

/**
 * @brief Describes a sensor failure without allocating memory.
 */
struct Error {
    /**
     * @brief Portable category of the failure.
     */
    ErrorCode code_ = ErrorCode::DEVICE_ERROR;

    /**
     * @brief Original system diagnostic number when one is available.
     */
    std::int64_t native_code_ = 0;

    /**
     * @brief Returns a static human-readable explanation of the portable failure category.
     */
    [[nodiscard]] std::string_view Message() const noexcept;

    /**
     * @brief Checks whether the caller can keep waiting for a sample on the open stream.
     * @return True for busy, malformed-sample or timeout errors.
     */
    [[nodiscard]] bool CanRetryRead() const noexcept;
};

/**
 * @brief A value or an actionable sensor error.
 */
template <class T>
using Result = Common::Result<T, Error>;

}  // namespace XOS::Sensors

#endif
