/**
 * @file v.h
 * @brief Align inspector headings and their accessories across workspaces.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SECTION_HEADER_V_H
#define APP_SR3D_COMPONENTS_MODULE_SECTION_HEADER_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Fit a static heading in the space left by independent actions.
 * @param title Localized name or display text.
 * @param icon White SVG icon key.
 * @return A flexible leading header region.
 */
[[nodiscard]] Node SectionHeader(Key title, Key icon);
}

#endif
