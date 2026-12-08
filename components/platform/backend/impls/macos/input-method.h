/**
 * @file input-method.h
 * @brief Declares macOS input source snapshots and observation.
 */

#ifndef NXR_PLATFORM_BACKEND_MACOS_INPUT_METHOD_H
#define NXR_PLATFORM_BACKEND_MACOS_INPUT_METHOD_H

#include "../../native-observation.h"
#include "../../result.h"
#include "../../status/input-method-status.h"

namespace XOS::Platform::Internal {

/**
 * @brief Reads the selected keyboard source on the main thread.
 * @return Source identity or an availability error when the desktop cannot provide one.
 */
Result<InputMethodStatus> ReadMacInputMethod();

/**
 * @brief Listens for distributed notifications of a selected source change.
 * @param signal Callback that wakes the subscription worker.
 * @return Owning registration token or an empty registration.
 */
NativeObservation ObserveMacInputMethod(SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_MACOS_INPUT_METHOD_H
