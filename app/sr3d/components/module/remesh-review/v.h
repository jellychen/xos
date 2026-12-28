/**
 * @file v.h
 * @brief Present an active job, a verified result or actionable failure feedback.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_REMESH_REVIEW_V_H
#define APP_SR3D_COMPONENTS_MODULE_REMESH_REVIEW_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Present an active job, a verified result or actionable failure feedback.
 * @param state Immutable active document snapshot.
 * @param send Window-local command publisher.
 * @return Detached inspector content.
 */
[[nodiscard]] Node RemeshReview(const State& state, const Dispatch& send);

}

#endif
