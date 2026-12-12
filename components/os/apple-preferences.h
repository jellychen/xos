/**
 * @file apple-preferences.h
 * @brief Bridges SwiftUI appearance updates to the OS theme channel.
 */

#ifndef NXR_OS_APPLE_PREFERENCES_H
#define NXR_OS_APPLE_PREFERENCES_H

#ifdef __APPLE__
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Publish the active SwiftUI color scheme, including on watchOS.
 * @param dark True for a dark appearance and false for a light appearance.
 */
void XOSUpdateSystemDarkMode(bool dark);

/**
 * @brief Release the host appearance and resume native theme queries.
 */
void XOSResetSystemDarkMode(void);

#ifdef __cplusplus
}
#endif
#endif

#endif  // NXR_OS_APPLE_PREFERENCES_H
