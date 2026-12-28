/**
 * @file op-ringcut-context.cc
 * @brief Op ringcut context for halfedge mesh.
 */

#include "op-ringcut-context.h"

#include "surface/algorithms/edge-parameter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation ringcut context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPRingcutContext::OPRingcutContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Reports the current relative displacement.
 * @return Percent offset.
 */
float OPRingcutContext::PercentOffset() const {
    return percent_offset_;
}

/**
 * @brief Updates the displacement relative to the reference length.
 * @param percentOffset Relative offset as a fraction of the reference length.
 */
void OPRingcutContext::SetPercentOffset(float percentOffset) {
    if (vs_.empty() || percentOffset == percent_offset_ ||
        !(percentOffset > 0 && percentOffset < 1) ||
        vertex_slots_ != related_mesh_->VerticesSize()) {
        return;
    }
    auto&      mesh = *related_mesh_;
    const auto move = [&](size_t i) {
        const auto& rail = vs_[i];
        const float t    = i && i < reverse_end_ ? 1 - percentOffset : percentOffset;
        Point       p;
        for (int axis = 0; axis < 3; ++axis) {
            const auto a = rail.start_[axis];
            const auto b = rail.end_[axis];
            p[axis]      = t == .5f ? std::midpoint(a, b) : std::lerp(a, b, t);
        }
        mesh.SetPosition(rail.vertex_, p);
        return p;
    };
    if (attributes_.empty()) {
        for (size_t i = 0; i < vs_.size(); ++i) {
            move(i);
        }
    } else {
        /*
         * Use the same projection as InsertVertex, including rounding on short
         * edges. The two incident faces never borrow each other's UV coordinates.
         */
        auto uv      = mesh.GetVertexProperty<glm::vec2>("v:topo:uv");
        auto color   = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
        auto corner  = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
        auto origins = mesh.GetVertexProperty<Base::VertexStencil>(Base::kVertexStencil);
        for (size_t i = 0; i < vs_.size(); ++i) {
            const auto  p    = move(i);
            const auto& rail = vs_[i];
            auto&       attr = attributes_[i];
            const auto  t    = Surface::Detail::EdgeParameter(rail.start_, rail.end_, ToGLM(p));
            const bool  far  = t > .5;
            if (far != attr.far_) {
                mesh.CopyVertexCustomProperties(far ? attr.to_ : attr.from_, rail.vertex_);
            }
            if (origins) {
                /*
                 * Recompute from the original rail, including when the nearest endpoint
                 * changed and generic property copying replaced the previous stencil.
                 */
                const std::array<Base::VertexStencil, 2> endpoints{
                    origins[attr.from_], origins[attr.to_]};
                origins.Set(
                    rail.vertex_, Base::VertexStencil::Blend(endpoints, std::array{1 - t, t}));
            }
            if (uv) {
                uv.Set(
                    rail.vertex_,
                    glm::vec2(glm::mix(glm::dvec2(uv[attr.from_]), glm::dvec2(uv[attr.to_]), t)));
            }
            if (color) {
                color.Set(
                    rail.vertex_,
                    glm::vec3(
                        glm::mix(glm::dvec3(color[attr.from_]), glm::dvec3(color[attr.to_]), t)));
            }
            const auto update = [&](const Side& side) {
                if (mesh.IsBoundary(side.middle_)) {
                    return;
                }
                if (far != attr.far_) {
                    const auto source = far ? side.to_ : side.from_;
                    mesh.CopyHalfedgeCustomProperties(source, side.middle_);
                    if (side.copy_.IsValid()) {
                        mesh.CopyHalfedgeCustomProperties(source, side.copy_);
                    }
                }
                if (corner) {
                    const glm::vec2 value(
                        glm::mix(glm::dvec2(corner[side.from_]), glm::dvec2(corner[side.to_]), t));
                    corner.Set(side.middle_, value);
                    if (side.copy_.IsValid()) {
                        corner.Set(side.copy_, value);
                    }
                }
            };
            update(attr.left_);
            update(attr.right_);
            attr.far_ = far;
        }
    }
    normals_.Refresh(mesh);
    percent_offset_ = percentOffset;
}

}
