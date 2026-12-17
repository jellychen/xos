/**
 * @file subdivision.cc
 * @brief Publishes complete Catmull-Clark buffers only after a successful evaluation.
 */

#include "subdivision.h"

#include "subdivision-consecutiveness.h"

namespace XOS::TS::Parallel {

/**
 * @brief Validates the subdivision invariants.
 * @param desc Geometry buffers and associated counts.
 * @return True if the requested invariants hold.
 */
bool Subdivision::Check(const Desc& desc) const {
    return desc.nverts_ >= 3 && desc.nfaces_ > 0 && desc.verts_ && desc.vertes_pre_face_ &&
           desc.vert_indices_;
}

/**
 * @brief Refines a control cage and publishes the result only after every level succeeds.
 * @param desc Geometry buffers and associated counts.
 * @param level Refinement or hierarchy level.
 * @return True on successful refinement. Invalid control nets leave the last output intact.
 */
bool Subdivision::CheckAndExec(const Desc& desc, int level) {
    if (!Check(desc) || level < 1) {
        return false;
    }
    SubdivisionConsecutiveness plan;
    if (!plan.BuildTopo(
            {desc.nverts_,
             desc.nfaces_,
             desc.vertes_pre_face_,
             desc.vert_indices_,
             desc.uv_,
             desc.use_threads_},
            level) ||
        !plan.Evaluate(desc.verts_, desc.nverts_, desc.use_threads_)) {
        return false;
    }
    nverts_          = plan.nverts_;
    nfaces_          = plan.nfaces_;
    verts_           = std::move(plan.verts_);
    vertes_pre_face_ = std::move(plan.vertes_pre_face_);
    vert_indices_    = std::move(plan.vert_indices_);
    uv_              = std::move(plan.uv_);
    return true;
}
}
