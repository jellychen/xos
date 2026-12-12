/**
 * @file system-preferences.h
 * @brief Declares the preference queries supplied by the selected backend.
 */

#ifndef NXR_OS_BACKEND_SYSTEM_PREFERENCES_H
#define NXR_OS_BACKEND_SYSTEM_PREFERENCES_H

#include "../system-preferences.h"

namespace XOS::OS::Detail {

#if defined(__ANDROID__) && defined(NXR_OS_HAS_POSIX)
/**
 * @brief Check the current Android configuration for the watch device type.
 * @return True for a watch or a dedicated Wear OS build.
 */
[[nodiscard]] bool IsAndroidWatch();

/**
 * @brief Read the system's first configured locale through Android Resources.
 * @return BCP 47 language tag or an error.
 */
[[nodiscard]] Result<std::string> ReadAndroidLanguage();

/**
 * @brief Read the resolved night mode from Android Resources.
 * @return Explicit appearance or an error.
 */
[[nodiscard]] Result<SystemTheme> ReadAndroidTheme();
#endif

/**
 * @brief Read the native product or runtime name.
 * @return Owned name or an error.
 */
[[nodiscard]] Result<std::string> ReadSystemName();

/**
 * @brief Read the native product or kernel release.
 * @return Owned release or an error.
 */
[[nodiscard]] Result<std::string> ReadSystemVersion();

/**
 * @brief Read the primary display language from the native provider.
 * @return Owned language tag or an error.
 */
[[nodiscard]] Result<std::string> ReadSystemLanguage();

/**
 * @brief Read the light or dark preference from the native provider.
 * @return Explicit preference or an error.
 */
[[nodiscard]] Result<SystemTheme> ReadSystemTheme();

/**
 * @brief Read an explicit desktop portal appearance preference.
 * @return The appearance or an unsupported error at or before the query deadline.
 */
[[nodiscard]] Result<SystemTheme> ReadDesktopPortalTheme();

/**
 * @brief Start the native preference monitor.
 * @param poll Function that refreshes active observations.
 * @return Success or a thread creation error.
 */
[[nodiscard]] Result<void> StartSystemPreferenceMonitor(void (*poll)());

/**
 * @brief Wake native polling on demand or park the worker while no provider is observed.
 * @param active Whether at least one subscription depends on a native provider.
 */
void SetSystemPreferencePolling(bool active) noexcept;

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_SYSTEM_PREFERENCES_H
