/**
 * @file v.h
 * @brief Describe the image-export form using shared native controls.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_IMAGE_EXPORT_V_H
#define APP_SR3D_COMPONENTS_ACT_IMAGE_EXPORT_V_H

#include "m.h"
#include "../../module/base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Compose the image-export window without accessing its owner.
 * @param model Window state borrowed during composition.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node BuildImageExportView(const ImageExportModel& model, const Dispatch& send);

}

#endif
