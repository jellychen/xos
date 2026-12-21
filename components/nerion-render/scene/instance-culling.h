/**
 * @file instance-culling.h
 * @brief Visit drawable mesh instances in authored order without scanning excluded subtrees.
 */

#ifndef NXR_RENDER_SCENE_INSTANCE_CULLING_H
#define NXR_RENDER_SCENE_INSTANCE_CULLING_H

#include "../renderable/instance-bounds-index.h"
#include "../renderable/instanced-mesh.h"
#include "camera/frustum.h"

#include <algorithm>
#include <optional>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Prune inherited instances in groups and merge explicit Morph poses in slot order.
 */
class InstanceCulling final {
public:

    /**
     * @brief Fine culling result for an active placement range in authored order.
     */
    struct Selection {
        /**
         * @brief Surviving offsets when some slots are rejected. Empty when none survive.
         */
        std::vector<std::size_t> slots_;

        /**
         * @brief True when the whole range survives and does not require an explicit slot list.
         */
        bool all_visible_{};
    };

    /**
     * @brief Check whether any slot in the active prefix owns independent Morph weights.
     * @param mesh Mesh whose authored placements and weights remain stable during collection.
     * @return True when the inherited bounds or pose cannot describe every slot.
     */
    [[nodiscard]] static bool HasActiveOverrides(const InstancedMesh& mesh) noexcept;

    /**
     * @brief Check whether another owner may render the same authored placement array.
     * @param mesh Mesh to inspect before enabling cross-primitive placement reuse.
     * @return True when the placement source is shared with another mesh or asset owner.
     */
    [[nodiscard]] static bool SharesPlacements(const InstancedMesh& mesh) noexcept;

    /**
     * @brief Compact the visible slots of a large inherited range using the per-slot culler.
     * @param placements Consecutive active placements with no independent Morph weights.
     * @param inherited Geometry extent for the inherited pose.
     * @param world Mesh-local to world transform before the individual placements.
     * @param frustum Camera volume used for the fine culling tests.
     * @return Visible slots, or no result for a small range, serial build, or unavailable scratch.
     */
    [[nodiscard]] static std::optional<Selection> SelectSlots(
        std::span<const MeshInstance> placements,
        const GeometryBounds&         inherited,
        const Matrix&                 world,
        const CameraFrustum&          frustum);

    /**
     * @brief Visit consecutive ranges in authored order using bounds from the inherited pose.
     * @param mesh Mesh whose placement data remains stable during collection.
     * @param inherited Local box for the inherited pose, or null when it is unbounded.
     * @param world Mesh-local to world transform before placement.
     * @param frustum Camera allowed to reject placements, or null for conservative full submission.
     * @param visit Receives the first slot, exclusive end, and conservative range coverage.
     */
    static void VisitRanges(
        const InstancedMesh&  mesh,
        const GeometryBounds* inherited,
        const Matrix&         world,
        const CameraFrustum*  frustum,
        const auto&           visit) {
        using Coverage    = CameraFrustum::Coverage;
        const auto active = mesh.Count();
        if (!active) {
            return;
        }
        if (!frustum || !inherited) {
            // The inherited geometry has no finite culling test in this view.
            visit(0, active, Coverage::INSIDE);
            return;
        }
        const auto* index = mesh.data_->bounds_.get();
        const bool  affine =
            world[0].w == 0 && world[1].w == 0 && world[2].w == 0 && world[3].w == 1;
        if (!index || active <= index->leaf_capacity_ || !affine) {
            // The transform hierarchy only bounds affine positions. An explicit projective
            // node matrix keeps the original per-slot culler without building unused bounds.
            visit(0, active, Coverage::INTERSECTING);
            return;
        }

        const auto instances = mesh.data_->Instances();
        const auto tree      = index->Resolve(instances, active);
        // Merge adjacent runs with equal coverage before choosing a bulk or per-slot consumer.
        auto       firstRun = std::size_t{0};
        auto       endRun   = std::size_t{0};
        Coverage   coverage = Coverage::INTERSECTING;
        const auto append   = [&](std::size_t first, std::size_t end, Coverage current) {
            if (endRun && coverage != current) {
                visit(firstRun, endRun, coverage);
                firstRun = first;
            }
            endRun   = end;
            coverage = current;
        };
        const auto walk =
            [&](const auto& self, std::size_t node, std::size_t first, std::size_t width) {
                const auto end = std::min(first + width, instances.size());
                // A partial subtree has no published bound. Descend until its complete children or
                // its final partial leaf can be evaluated.
                const auto cover = end <= active ? Classify(tree[node], *inherited, world, *frustum)
                                                 : Coverage::INTERSECTING;
                if (cover != Coverage::INTERSECTING || width == index->leaf_capacity_) {
                    append(first, std::min(end, active), cover);
                    return;
                }

                const auto half = width / 2;
                self(self, 2 * node, first, half);
                if (first + half < active) {
                    self(self, 2 * node + 1, first + half, half);
                }
            };
        walk(walk, 1, 0, index->Width());
        visit(firstRun, endRun, coverage);
    }

    /**
     * @brief Traverse a stable placement prefix, borrowing explicit coefficients when present.
     * @param mesh Mesh whose placement data and weights remain unchanged throughout the visit.
     * @param inherited Local geometry bound for inherited weights, or null when unbounded.
     * @param world Owning node's local-to-world matrix before its placement transforms.
     * @param frustum Camera allowed to cull this group, or null for conservative full submission.
     * @param visit Receives the slot, placement, explicit weights or empty span, and a fine-test
     * flag.
     * @param keepOffscreen Whether rejected placements still need to enter the shadow queue.
     */
    static void Visit(
        const InstancedMesh&  mesh,
        const GeometryBounds* inherited,
        const Matrix&         world,
        const CameraFrustum*  frustum,
        const auto&           visit,
        bool                  keepOffscreen = false) {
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
            const bool testInherited =
                frustum && (keepOffscreen || cover != CameraFrustum::Coverage::INSIDE);
            for (auto index = first; index < last; ++index) {
                if (override != end && override->first == index) {
                    const auto weights = override++->second.ResolvedValues();
                    visit(index, placements[index], weights, frustum != nullptr);
                } else {
                    visit(index, placements[index], std::span<const float>{}, testInherited);
                }
            }
        };
        // A separate shadow queue requires every slot. Leave the camera test to the consumer
        // so it can keep rejected slots without resolving the shared placement hierarchy.
        VisitRanges(mesh, inherited, world, keepOffscreen ? nullptr : frustum, emit);
    }

private:

    /**
     * @brief Test a transform interval over every local vertex in the inherited triangle box.
     * @param transforms Extrema of affine placement coefficients in an authored range.
     * @param local Finite deformed geometry bound before instance placement.
     * @param world Owning node's local-to-world matrix, including ancestors.
     * @param frustum Camera volume for the current View.
     * @return Intersecting on ambiguity so the placement tests can keep coverage conservative.
     * @pre The owning node's world transform is affine.
     */
    [[nodiscard]] static CameraFrustum::Coverage Classify(
        const InstanceTransformBounds& transforms,
        const GeometryBounds&          local,
        const Matrix&                  world,
        const CameraFrustum&           frustum) noexcept;
};

}  // namespace XOS::Nerion::Detail
#endif
