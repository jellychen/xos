/**
 * @file layout-paint.h
 * @brief Compile a declarative Paint node into a view decoration.
 */

#ifndef NXR_UI_BUILDER_LAYOUT_PAINT_H
#define NXR_UI_BUILDER_LAYOUT_PAINT_H

#include <string>

namespace XOS::UI {
class Element;
class Theme;
struct LayoutNode;

namespace Detail {
/**
 * @brief Compile a Paint child before installing the component's regular children.
 * @param view View involved in this operation.
 * @param paint Paint parameters for drawing.
 * @param theme Palette and metrics for the current appearance.
 * @param error Receives diagnostic text on failure.
 * @return True if the operation succeeds.
 */
[[nodiscard]] bool
ApplyLayoutPaint(Element& view, const LayoutNode& paint, const Theme* theme, std::string& error);
}
}
#endif
