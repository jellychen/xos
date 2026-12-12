/**
 * @file error.cc
 * @brief Supplies static descriptions of portable sensor errors.
 */

#include "error.h"

namespace XOS::Sensors {

/**
 * @brief Describes the error without allocating or losing the native diagnostic.
 * @return Static human-readable error message.
 */
std::string_view Error::Message() const noexcept {
    switch (code_) {
    case ErrorCode::UNSUPPORTED_PLATFORM: return "No sensor provider for this platform";
    case ErrorCode::UNSUPPORTED_FEATURE:  return "Feature unavailable on this sensor or runtime";
    case ErrorCode::NOT_FOUND:            return "No matching sensor is available";
    case ErrorCode::PERMISSION_DENIED:    return "The system denied access to the sensor";
    case ErrorCode::BUSY:                 return "The sensor is temporarily busy";
    case ErrorCode::NOT_RUNNING:          return "The sensor is not running";
    case ErrorCode::TIMEOUT:              return "No accepted sample arrived before the deadline";
    case ErrorCode::INVALID_ARGUMENT:     return "Invalid sensor identifier or option";
    case ErrorCode::INVALID_READING:      return "The provider returned an invalid sample";
    case ErrorCode::DISCONNECTED:         return "The sensor was disconnected";
    case ErrorCode::DEVICE_ERROR:         return "The sensor or sensor service failed";
    case ErrorCode::CALLBACK_FAILED:      return "The sensor callback threw an exception";
    case ErrorCode::RESOURCE_EXHAUSTED:   return "Could not allocate sensor resources";
    case ErrorCode::CANCELLED:            return "The sensor operation was cancelled";
    }
    return "Unknown sensor error";
}

/**
 * @brief Classifies transient errors that should not end a bounded wait for a sample.
 * @return True if the error can clear while the sensor remains open.
 */
bool Error::CanRetryRead() const noexcept {
    return code_ == ErrorCode::BUSY || code_ == ErrorCode::INVALID_READING ||
           code_ == ErrorCode::TIMEOUT;
}

}  // namespace XOS::Sensors
