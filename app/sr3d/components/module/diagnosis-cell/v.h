/**
 * @file v.h
 * @brief Link a diagnostic category to its focused inspection state.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DIAGNOSIS_CELL_V_H
#define APP_SR3D_COMPONENTS_MODULE_DIAGNOSIS_CELL_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Link a diagnostic category to its focused inspection state.
 * @param key Catalog key or literal text.
 * @param subtitle Secondary caption.
 * @param icon Packaged SVG stem.
 * @param ink Defect count color.
 * @param action Callback owned by the control.
 * @param active Whether the dashboard is following this row.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node
DiagnosisCell(Key key, Key subtitle, Key icon, Key ink, const Click& action, bool active = false);

}

#endif
