/**
 * @file base.h
 * @brief Share the native declarative vocabulary across modules.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_BASE_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_BASE_H

#include "metrics.h"
#include "palette.h"
#include "app/sr3d/event/command.h"
#include "../../res/assets.h"
#include "components/ui/ui.h"
#include <string_view>

namespace XOS::Sr3d::Detail {

namespace Build = UI::Builder;
/**
 * @brief Owned layout description, independent of the native tree.
 */
using Node = UI::LayoutNode;
/**
 * @brief Short borrowed text for keys, SVG names and numeric labels.
 */
using Key = std::string_view;
}

#endif
