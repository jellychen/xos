/**
 * @file system-preferences.h
 * @brief Queries system identification and observes user preferences.
 */

#ifndef NXR_OS_SYSTEM_PREFERENCES_H
#define NXR_OS_SYSTEM_PREFERENCES_H

#include "system-preference-subscription.h"

#include <optional>
#include <string_view>

#ifdef __ANDROID__
#include <jni.h>
#endif

namespace XOS::OS {

#ifdef __ANDROID__
/**
 * @brief Enable Android and Wear OS system configuration queries from native threads.
 * @param vm Process VM supplied to JNI_OnLoad, or null to stop using it.
 * @details The VM must remain valid while queries and subscriptions are active.
 *          No application, activity or thread-local JNI environment is retained.
 */
void SetAndroidJavaVM(JavaVM* vm) noexcept;
#endif

/**
 * @brief Read the operating system or runtime name.
 * @return Owned product name or an unsupported error.
 */
[[nodiscard]] Result<std::string> GetSystemName();

/**
 * @brief Read the operating system release visible to the process.
 * @return Owned version string or an unsupported error.
 */
[[nodiscard]] Result<std::string> GetSystemVersion();

/**
 * @brief Read the primary display language of the current user or application context.
 * @return Owned language tag, such as en-US, or an unsupported error.
 */
[[nodiscard]] Result<std::string> GetSystemLanguage();

/**
 * @brief Read the explicit light or dark appearance preference.
 * @return The current theme or an unsupported error when no preference is available.
 */
[[nodiscard]] Result<SystemTheme> GetSystemTheme();

/**
 * @brief Observe changes to the primary display language.
 * @param callback Receives a language tag borrowed for the duration of the callback.
 * @return A subscription that cancels on destruction, or an error.
 * @details An existing value establishes a baseline without a callback. If the value
 *          is unavailable when subscribing, its first available value is delivered.
 *          Callbacks can run on a native worker, the main queue, the browser event loop,
 *          or during a host update.
 *          Updates that arrive during delivery can be coalesced to the latest language.
 */
[[nodiscard]] Result<SystemPreferenceSubscription> SubscribeSystemLanguage(
    std::function<void(const std::string&)> callback);

/**
 * @brief Observe changes to the explicit appearance preference.
 * @param callback Receives the new light or dark theme.
 * @return A subscription that cancels on destruction, or an error.
 * @details An existing value establishes a baseline without a callback. If the value
 *          is unavailable when subscribing, its first available value is delivered.
 *          Callbacks can run on a native worker, the main queue, the browser event loop,
 *          or during a host update.
 *          Updates that arrive during delivery can be coalesced to the latest theme.
 */
[[nodiscard]] Result<SystemPreferenceSubscription> SubscribeSystemTheme(
    std::function<void(SystemTheme)> callback);

/**
 * @brief Publish the language supplied by the host application's system configuration.
 * @param language Borrowed language tag to copy, or empty or null to resume native queries.
 * @details Use this when system configuration arrives through the host application.
 */
void UpdateSystemLanguage(std::optional<std::string_view> language);

/**
 * @brief Publish the appearance supplied by the host application's system configuration.
 * @param theme The system appearance, or null to resume native queries.
 * @details Use this when system configuration arrives through the host application.
 */
void UpdateSystemTheme(std::optional<SystemTheme> theme);

}  // namespace XOS::OS

#endif  // NXR_OS_SYSTEM_PREFERENCES_H
