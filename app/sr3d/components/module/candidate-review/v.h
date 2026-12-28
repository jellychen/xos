/**
 * @file v.h
 * @brief Review a verified mesh before replacing the current object.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_CANDIDATE_REVIEW_V_H
#define APP_SR3D_COMPONENTS_MODULE_CANDIDATE_REVIEW_V_H
#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {
/** @brief Compare the active object with the isolated result. */
[[nodiscard]] Node CandidateStats(const State& state);
/** @brief Commit or discard one independent candidate. */
[[nodiscard]] Node CandidateActions(const Dispatch& send);
}
#endif
