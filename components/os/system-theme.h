/**
 * @file system-theme.h
 * @brief Defines the light and dark system appearances.
 */

#ifndef NXR_OS_SYSTEM_THEME_H
#define NXR_OS_SYSTEM_THEME_H

namespace XOS::OS {

/**
 * @brief An explicit light or dark appearance preference.
 */
enum class SystemTheme {
    /**
     * @brief Light appearance.
     */
    LIGHT,
    /**
     * @brief Dark appearance.
     */
    DARK,
};

}  // namespace XOS::OS

#endif  // NXR_OS_SYSTEM_THEME_H
