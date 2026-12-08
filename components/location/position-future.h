/**
 * @file position-future.h
 * @brief Defines the promise-backed handle returned by asynchronous position reads.
 */

#ifndef XOS_LOCATION_POSITION_FUTURE_H
#define XOS_LOCATION_POSITION_FUTURE_H

#include "position.h"
#include "request-future.h"

namespace XOS::Location {

/**
 * @brief Future that resolves to an owned position or a location error.
 */
using PositionFuture = RequestFuture<Position>;

}  // namespace XOS::Location

#endif  // XOS_LOCATION_POSITION_FUTURE_H
