/**
 * @file v.h
 * @brief Declare a proportional shape reference for the primitive inspector.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_PRIMITIVE_DIAGRAM_V_H
#define APP_SR3D_COMPONENTS_MODULE_PRIMITIVE_DIAGRAM_V_H

#include "../base/base.h"
#include "app/sr3d/event/window.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Reserve a flexible illustration column beside the numeric controls.
 * @param kind Built-in shape index.
 * @return A detached layout node without any scene ownership.
 */
[[nodiscard]] Node PrimitiveDiagram(int kind);

/**
 * @brief Listen for dimension highlights only while this illustration is mounted.
 * @param root Inspector containing the diagram.
 * @param index Document object represented by the current inspector.
 * @param events Channel of the owning window.
 */
void BindPrimitiveDiagram(UI::ElementGroup& root, int index, WindowEvents& events);

}

#endif
