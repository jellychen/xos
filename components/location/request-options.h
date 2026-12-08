/**
 * @file request-options.h
 * @brief Defines deadlines, quality preferences, and custom positioning sources.
 */

#ifndef XOS_LOCATION_REQUEST_OPTIONS_H
#define XOS_LOCATION_REQUEST_OPTIONS_H

#include "cancellation.h"
#include "position.h"

#include <functional>
#include <string>

namespace XOS::Location {

struct RequestOptions;

/**
 * @brief Receives a single fix or failure from a custom provider.
 */
using PositionCallback = std::function<void(PositionResult)>;

/**
 * @brief Called to obtain a fix from a host API or external GPS receiver.
 * @details Observe the deadline and cancellation token. Concurrent requests can invoke the
 *          provider concurrently. The options are borrowed for the duration of the call.
 */
using PositionProvider = std::function<PositionResult(
    const RequestOptions&,
    std::chrono::steady_clock::time_point,
    const Cancellation&)>;

/**
 * @brief Selects how a one-shot position request is handled.
 */
struct RequestOptions {
    /**
     * @brief Time budget from submission, in the range 1 ms to 24 hours.
     */
    std::chrono::milliseconds timeout_ = std::chrono::seconds(15);

    /**
     * @brief Age limit for cached fixes. Zero requests a fresh fix.
     */
    std::chrono::milliseconds maximum_age_{};

    /**
     * @brief Ask the system for its high accuracy mode when available.
     */
    bool high_accuracy_ = false;

    /**
     * @brief GeoClue desktop ID without the .desktop suffix, required on GeoClue.
     */
    std::string desktop_id_;

    /**
     * @brief Optional custom source. An empty function selects the platform backend.
     */
    PositionProvider provider_;
};

}  // namespace XOS::Location

#endif  // XOS_LOCATION_REQUEST_OPTIONS_H
