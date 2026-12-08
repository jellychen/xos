/**
 * @file desktop-shortcut-binding.h
 * @brief Binds the HarmonyOS desktop shortcut adapter to the app's ArkTS ability.
 */

#ifndef NXR_PLATFORM_BACKEND_HARMONYOS_DESKTOP_SHORTCUT_BINDING_H
#define NXR_PLATFORM_BACKEND_HARMONYOS_DESKTOP_SHORTCUT_BINDING_H

#include <napi/native_api.h>

namespace XOS::Platform {

/**
 * @brief Registers or detaches the ArkTS host from an app-owned Node-API module.
 * @param env Node-API environment belonging to the ability thread.
 * @param info Callback arguments holding the host function, null for unsupported, or undefined
 * to detach. A second boolean reports support for shortcut inventory.
 * @return A JavaScript boolean reporting whether the binding was applied.
 * @details The host receives the UTF-8 display name and generated ID. Presence queries include
 * a third argument that accepts the result code and a boolean. Native callers can submit
 * requests from any thread once the host is bound.
 */
napi_value BindHarmonyDesktopShortcuts(napi_env env, napi_callback_info info);

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_HARMONYOS_DESKTOP_SHORTCUT_BINDING_H
