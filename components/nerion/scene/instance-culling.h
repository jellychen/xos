/**
 * @file instance-culling.h
 * @brief Visit drawable mesh instances in authored order without scanning excluded subtrees.
 */

#ifndef NXR_SCENE_INSTANCE_CULLING_H
#define NXR_SCENE_INSTANCE_CULLING_H

#include "../renderable/instance-bounds-index.h"
#include "../renderable/instanced-mesh.h"
#include "camera/frustum.h"

#include <algorithm>

namespace XOS::Nerion::Detail {

/**
 * @brief Prune inherited instances in groups and merge explicit Morph poses in slot order.
 */
class InstanceCulling final {
public:

    /**
     * @brief Borrow the entire active prefix when one inherited pose and culling decision apply.
     * @param mesh Mesh whose instances and coefficients remain stable during collection.
     * @param inherited Local box for the inherited pose, or null if no finite bound applies.
     * @param world Mesh-local to world transform before placement.
     * @param frustum Camera allowed to reject placements, or null for uncullable geometry.
     * @return Active placements in authored order, or an empty span for individual processing.
     */
    [[nodiscard]] static std::span<const MeshInstance> SharedPlacements(
        const InstancedMesh&  mesh,
        const GeometryBounds* inherited,
        const Matrix&         world,
        const CameraFrustum*  frustum);

    /**
     * @brief Traverse a stable placement prefix, borrowing explicit coefficients when present.
     * @param mesh Mesh whose placement data and weights remain unchanged throughout the visit.
     * @param inherited Local geometry bound for inherited weights, or null when unbounded.
     * @param world Owning node's local-to-world matrix before its placement transforms.
     * @param frustum Camera allowed to cull this group, or null for conservative full submission.
     * @param visit Receives the slot, placement, explicit weights or empty span, and a fine-test flag.
     */
    static void Visit(const InstancedMesh& mesh, const GeometryBounds* inherited,
                      const Matrix& world, const CameraFrustum* frustum, const auto& visit) {
        const auto placements = mesh.Instances();
        auto       override   = mesh.morph_overrides_.begin();
        const auto end        = mesh.morph_overrides_.end();

        // Each emitted interval advances the same override iterator, including rejected ones.
        const auto emit = [&](std::size_t first, std::size_t last, CameraFrustum::Coverage cover) {
            if (cover == CameraFrustum::Coverage::OUTSIDE) {
                // Inherited bounds say nothing about slots with distinct positional coefficients.
                for (; override != end && override->first < last; ++override) {
                    const auto index = override->first;
                    visit(index, placements[index], override->second.ResolvedValues(), true);
                }
                return;
            }
            const bool testInherited = frustum && cover != CameraFrustum::Coverage::INSIDE;
            for (auto index = first; index < last; ++index) {
                if (override != end && override->first == index) {
                    const auto weights = override++->second.ResolvedValues();
                    visit(index, placements[index], weights, frustum != nullptr);
                } else {
                    visit(index, placements[index], std::span<const float>{}, testInherited);
                }
            }
        };
        const auto* index = mesh.data_->bounds_.get();
        if (!frustum || !inherited || !index || placements.size() <= index->leaf_capacity_) {
            emit(0, placements.size(), CameraFrustum::Coverage::INTERSECTING);
            return;
        }

        const auto tree = index->Resolve(mesh.data_->Instances());
        const auto walk = [&](const auto& self, std::size_t node, std::size_t first,
                              std::size_t width) {
            const auto cover = Classify(tree[node], *inherited, world, *frustum);
            if (cover != CameraFrustum::Coverage::INTERSECTING || width == index->leaf_capacity_) {
                emit(first, std::min(first + width, placements.size()), cover);
                return;
            }

            // Visit the earlier child first to keep batching, sorting ties and slot IDs intact.
            const auto half = width / 2;
            self(self, 2 * node, first, half);
            if (first + half < placements.size()) {
                self(self, 2 * node + 1, first + half, half);
            }
        };
        walk(walk, 1, 0, index->Width());
    }

private:

    /**
     * @brief Test a transform interval over every local vertex in the inherited triangle box.
     * @param transforms Extrema of affine placement coefficients in an authored range.
     * @param local Finite deformed geometry bound before instance placement.
     * @param world Owning node's local-to-world matrix, including ancestors.
     * @param frustum Camera volume for the current View.
     * @return Intersecting on ambiguity so the placement tests can keep coverage conservative.
     */
    [[nodiscard]] static CameraFrustum::Coverage Classify(
        const InstanceTransformBounds& transforms, const GeometryBounds& local,
        const Matrix& world, const CameraFrustum& frustum) noexcept;
};

}  // namespace XOS::Nerion::Detail
#endif
