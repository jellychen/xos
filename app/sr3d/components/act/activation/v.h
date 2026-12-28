/**
 * @file v.h
 * @brief Describe the activation form using shared native controls.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_ACTIVATION_V_H
#define APP_SR3D_COMPONENTS_ACT_ACTIVATION_V_H

#include "m.h"
#include "../../module/base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Compose the activation window without accessing its owner.
 * @param model Window state borrowed during composition.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node BuildActivationView(const ActivationModel& model, const Dispatch& send);

}

#endif
