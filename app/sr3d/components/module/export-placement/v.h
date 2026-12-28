/**
 * @file v.h
 * @brief Place a copy without touching the active project.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_EXPORT_PLACEMENT_V_H
#define APP_SR3D_COMPONENTS_MODULE_EXPORT_PLACEMENT_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Distinguish the optional coordinate adjustment from scope choices.
 * @param centered Whether the output copy will be centered on the bed.
 * @param enabled Whether the export snapshot is available for editing.
 * @param send Window-local command publisher.
 * @return One keyboard-accessible toggle.
 */
[[nodiscard]] Node ExportPlacement(bool centered, bool enabled, const Dispatch& send);

}
#endif
