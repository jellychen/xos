/**
 * @file v.h
 * @brief Compose flat inspector groups with a common edge, heading and content inset.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SECTION_V_H
#define APP_SR3D_COMPONENTS_MODULE_SECTION_V_H

#include "../base/base.h"
#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Apply the common finish without accumulating extra layout borders.
 * @return An empty inspector surface.
 */
[[nodiscard]] Node SectionSurface();

/**
 * @brief Keep essential actions and inspection results visible.
 * @param title Localized name or display text.
 * @param icon White SVG icon key.
 * @param content Body with its own row spacing.
 * @param accessory Optional controls aligned with the heading.
 * @return A permanently open panel.
 */
[[nodiscard]] Node Section(Key title, Key icon, Node&& content, std::optional<Node> accessory = {});

/**
 * @brief Paint a subtle single-device-pixel separator in either theme.
 * @param vertical Use a short upright separator in a row of actions.
 * @return A rule that leaves neighboring controls on the whole-point grid.
 */
[[nodiscard]] Node SectionRule(bool vertical = false);

}

#endif
