/**
 * @file appearance.h
 * @brief Keep appearance requests separate from notifications to attached modal views.
 */

#ifndef APP_SR3D_EVENT_APPEARANCE_H
#define APP_SR3D_EVENT_APPEARANCE_H

#include "app/sr3d/model/theme.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Ask the desktop coordinator to apply one explicit preference across all windows.
 */
struct ThemeRequest {
    /**
     * @brief Requested choice, distinct from the effective desktop colors.
     */
    ThemeMode mode_;
};

/**
 * @brief Notify an attached view only after its owner has applied a new palette.
 */
struct AppearanceChanged {};

}

#endif
