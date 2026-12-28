/**
 * @file v.h
 * @brief Declare the application appearance selector.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_THEME_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_THEME_MENU_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Localized label key for the checked preference in the tab strip tooltip.
 * @return Borrowed catalog key.
 */
[[nodiscard]] Key ThemeCaption() noexcept;

/**
 * @brief Build a localized, content-sized menu with the saved mode checked.
 * @param send Command sink for the active workspace.
 * @return Detached menu rows.
 */
[[nodiscard]] Node ThemeMenu(const Dispatch& send);

}

#endif
