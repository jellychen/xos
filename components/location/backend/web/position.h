/**
 * @file position.h
 * @brief Declares browser requests that must return to the event loop.
 */

#ifndef XOS_LOCATION_BACKEND_WEB_POSITION_H
#define XOS_LOCATION_BACKEND_WEB_POSITION_H

#include "../backend.h"

namespace XOS::Location::Detail {

/**
 * @brief Start a Geolocation API request on the calling browser event loop.
 * @param callback Completion callback owned until the browser finishes.
 * @param options Browser accuracy and cache options, read before returning.
 * @param deadline End of the total wait, including any permission prompt.
 * @param stop Token retained for cancellation.
 */
void GetBrowserPosition(
    const PositionCallback& callback,
    const RequestOptions&   options,
    Deadline                deadline,
    const Cancellation&     stop);

/**
 * @brief Query browser site permissions without accessing location.
 * @param callback Completion retained until the permission query settles.
 */
void QueryBrowserStatus(const LocationStatusCallback& callback);

}  // namespace XOS::Location::Detail

#endif  // XOS_LOCATION_BACKEND_WEB_POSITION_H
