/**
 * @file input-method.h
 * @brief Declares read and observation operations for Windows text service profiles.
 */

#ifndef NXR_PLATFORM_BACKEND_WINDOWS_INPUT_METHOD_H
#define NXR_PLATFORM_BACKEND_WINDOWS_INPUT_METHOD_H

#include "../../native-observation.h"
#include "../../result.h"
#include "../../status/input-method-status.h"

namespace XOS::Platform::Internal {

/**
 * @brief Checks whether the system exposes the Text Services Framework profile manager.
 * @return False when the API is explicitly absent.
 */
bool HasWindowsInputMethodProvider();

/**
 * @brief Reads the active keyboard profile exposed to this process by Text Services Framework.
 * @return Active profile identity or an access or support error.
 */
Result<InputMethodStatus> ReadWindowsInputMethod();

/**
 * @brief Receives text service profile activation notifications.
 * @param signal Callback that marks the owning subscription ready to refresh.
 * @return Owning notification registration or an empty token.
 */
NativeObservation ObserveWindowsInputMethod(SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_WINDOWS_INPUT_METHOD_H
