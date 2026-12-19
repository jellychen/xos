/**
 * @file op-extrusion.cc
 * @brief Op extrusion for halfedge mesh.
 */

#include "op.h"

#include "corner-cut.h"

#include "op-extrusion-face-context.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Applies the extrusion face operation to the current selection.
 * @param context Shared operation extrusion face context handle.
 * @param percentOffset Relative offset as a fraction of the reference length.
 * @return True if the requested operation succeeds.
 */
bool OP::ExtrusionFace(std::shared_ptr<OPExtrusionFaceContext> context, float percentOffset) {
    if (!mesh_ || (context && context->related_mesh_ != mesh_)) {
        return false;
    }
    std::vector<OPExtrusionFaceContext::V> entries;
    auto                                   candidate =
        Detail::CutCorners(*mesh_, nullptr, percentOffset, false, context ? &entries : nullptr);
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
 * @brief Applies the extrusion face operation to the current selection.
 * @param vertex Vertex handle in the active mesh.
 * @param context Shared operation extrusion face context handle.
 * @param percentOffset Relative offset as a fraction of the reference length.
 * @return True if the requested operation succeeds.
 */
bool OP::ExtrusionFace(
    const Vertex                            vertex,
    std::shared_ptr<OPExtrusionFaceContext> context,
    float                                   percentOffset) {
    if (!mesh_ || (context && context->related_mesh_ != mesh_)) {
        return false;
    }
    std::vector<OPExtrusionFaceContext::V> entries;
    auto                                   candidate =
        Detail::CutCorners(*mesh_, &vertex, percentOffset, false, context ? &entries : nullptr);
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
