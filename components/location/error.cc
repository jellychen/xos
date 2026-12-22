/**
 * @file error.cc
 * @brief Provides stable diagnostics for location failures.
 */

#include "error.h"

namespace XOS::Location {

/**
 * @brief Describe a failure in English.
 * @param error Failure to describe.
 * @return A message with static storage duration.
 */
std::string_view DescribeError(Error error) noexcept {
    switch (error) {
    case Error::UNSUPPORTED:          return "This system does not support the requested location source.";
    case Error::INVALID_ARGUMENT:     return "The location request contains an invalid argument.";
    case Error::PERMISSION_REQUIRED:  return "The application must request location permission.";
    case Error::PERMISSION_DENIED:    return "Location access was denied.";
    case Error::LOCATION_SERVICE_DISABLED: return "Location services are turned off.";
    case Error::PROVIDER_UNAVAILABLE: return "The location provider is unavailable.";
    case Error::INVALID_DATA:         return "The location provider returned invalid data.";
    case Error::TIMED_OUT:            return "No usable position arrived before the deadline.";
    case Error::CANCELLED:            return "The location request was cancelled.";
    case Error::WOULD_BLOCK:          return "Wait for location asynchronously on this event loop.";
    case Error::PLATFORM_ERROR:       return "The location provider failed.";
    }
    return "Unknown location error.";
}

}  // namespace XOS::Location
