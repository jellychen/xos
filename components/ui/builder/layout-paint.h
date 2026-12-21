#ifndef NXR_UI_BUILDER_LAYOUT_PAINT_H
#define NXR_UI_BUILDER_LAYOUT_PAINT_H

#include <string>

namespace XOS::UI {
class Element;
class Theme;
struct LayoutNode;

namespace Detail {
/** @brief Compile a Paint child before installing the component's regular children. */
[[nodiscard]] bool ApplyLayoutPaint(
    Element& view, const LayoutNode& paint, const Theme* theme, std::string& error);
}
}
#endif
