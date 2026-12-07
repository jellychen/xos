/**
 * @file pointer-internal.h
 * @brief Declares the desktop pointer adapters selected by the native status backend.
 */

#ifndef NXR_PLATFORM_BACKEND_POINTER_INTERNAL_H
#define NXR_PLATFORM_BACKEND_POINTER_INTERNAL_H

#include "status-internal.h"

namespace XOS::Platform::Internal {

/**
 * @brief Reads the current pointer location from the desktop session.
 * @return Global desktop coordinates or a native availability error.
 */
Result<PointerPosition> ReadNativePointerPosition();

/**
 * @brief Reports the preferred observation mode before a subscription attaches.
 * @return Native notifications with sampling when available, or sampling alone.
 */
ObservationSource NativePointerObservationSource();

/**
 * @brief Registers a native listener for pointer movement within the desktop session.
 * @param signal Wake callback for the owning status worker.
 * @return Native observation token, or an empty token when registration is unavailable.
 */
NativeObservation ObserveNativePointer(SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_POINTER_INTERNAL_H
