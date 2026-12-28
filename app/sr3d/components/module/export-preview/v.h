/**
 * @file v.h
 * @brief Show the exported asset separately from the editable scene.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_EXPORT_PREVIEW_V_H
#define APP_SR3D_COMPONENTS_MODULE_EXPORT_PREVIEW_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Show the exported asset separately from the editable scene.
 * @param image True for the image export preview.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node ExportPreview(bool image);

}

#endif
