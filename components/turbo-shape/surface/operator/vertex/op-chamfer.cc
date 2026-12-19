/**
 * @file op-chamfer.cc
 * @brief Op chamfer for halfedge mesh.
 */

#include "op.h"

#include "corner-cut.h"

#include "op-chamfer-context.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Builds a chamfer for the selection.
 * @param context Shared operation chamfer context handle.
 * @param percentOffset Relative offset as a fraction of the reference length.
 * @return True if the requested operation succeeds.
 */
bool OP::Chamfer(std::shared_ptr<OPChamferContext> context, float percentOffset) {
    if (!mesh_ || (context && context->related_mesh_ != mesh_)) {
        return false;
    }
    std::vector<OPChamferContext::V> entries;
    auto                             candidate =
        Detail::CutCorners(*mesh_, nullptr, percentOffset, true, context ? &entries : nullptr);
    if (!candidate) {
        return false;
    }
    if (context) {
        context->motion_.reset();
        context->vs_             = std::move(entries);
        context->percent_offset_ = percentOffset;
    }
    return true;
}

/**
 * @brief Builds a chamfer for the selection.
 * @param vertex Vertex handle in the active mesh.
 * @param context Shared operation chamfer context handle.
 * @param percentOffset Relative offset as a fraction of the reference length.
 * @return True if the requested operation succeeds.
 */
bool OP::Chamfer(
    const Vertex                      vertex,
    std::shared_ptr<OPChamferContext> context,
    float                             percentOffset) {
    if (!mesh_ || (context && context->related_mesh_ != mesh_)) {
        return false;
    }
    std::vector<OPChamferContext::V> entries;
    auto                             candidate =
        Detail::CutCorners(*mesh_, &vertex, percentOffset, true, context ? &entries : nullptr);
    if (!candidate) {
        return false;
    }
    if (context) {
        context->motion_.reset();
        context->vs_             = std::move(entries);
        context->percent_offset_ = percentOffset;
    }
    return true;
}

}
