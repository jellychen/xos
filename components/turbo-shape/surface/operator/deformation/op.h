/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_OP_H
#define TS_SURFACE_OPERATOR_DEFORMATION_OP_H

#include "shrink-wrap.h"
#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "base/math/spatial/coordinate-dir.h"
#include "base/math/spatial/ray.h"
#include "base/math/spatial/aabb/box.h"
#include "surface/mesh.h"
#include "surface/utilities.h"

namespace XOS::TS::Surface::DeformationOps {

class OPSphericizeContext;
class OPCubizationContext;
class OPLaplaceSmoothingContext;
class OPSubstantializeContext;
class OPContortContext;
class OPTaperContext;
class OPVertexNormalOffsetContext;

/**
 * @brief Applies deformation editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this deformation editing
     * operation.
     * @param mesh Shared mesh handle passed by reference.
     */
    OP(std::shared_ptr<Mesh>& mesh);

    /**
     * @brief Applies a nonsingular transformation to a valid surface.
     * @param matrix Transformation matrix.
     * @return True if the requested operation succeeds.
     */
    bool Transform(const glm::mat4& matrix);

    /**
     * @brief Reflects each live vertex about the YZ plane.
     * @return True if the requested operation succeeds.
     */
    bool MirrorX();

    /**
     * @brief Reflects each live vertex about the XZ plane.
     * @return True if the requested operation succeeds.
     */
    bool MirrorY();

    /**
     * @brief Reflects each live vertex about the XY plane.
     * @return True if the requested operation succeeds.
     */
    bool MirrorZ();

    /**
     * @brief Triangulates the selected boundary and refines the inserted patch.
     * @param h Halfedge handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool FillHole(const Halfedge h);

    /**
     * @brief Applies the fill hole advanced operation to the current selection.
     * @param h Halfedge handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool FillHoleAdvanced(const Halfedge h);

    /**
     * @brief Applies the laplace smoothing operation to the current selection.
     * @param percent Relative amount as a fraction of the reference value.
     * @param context Shared operation laplace smoothing context handle.
     * @return True if the requested operation succeeds.
     */
    bool LaplaceSmoothing(float percent, std::shared_ptr<OPLaplaceSmoothingContext> context);

    /**
     * @brief Applies the smoothing operation to the current selection.
     * @param iters Number of simultaneous smoothing half-steps.
     * @param useUniformLaplace Whether to use uniform Laplacian weights.
     * @return True if the requested operation succeeds.
     */
    bool Smoothing(unsigned int iters = 10, bool useUniformLaplace = false);

    /**
     * @brief Applies the vertex normal offset operation to the current selection.
     * @param offset Displacement or starting offset.
     * @return True if the requested operation succeeds.
     */
    bool VertexNormalOffset(float offset);

    /**
     * @brief Applies the vertex normal offset operation to the current selection.
     * @param offset Displacement or starting offset.
     * @param context Shared operation vertex normal offset context handle.
     * @return True if the requested operation succeeds.
     */
    bool VertexNormalOffset(float offset, std::shared_ptr<OPVertexNormalOffsetContext> context);

    /**
     * @brief Applies the cubization operation to the current selection.
     * @param percent Relative amount as a fraction of the reference value.
     * @param context Shared operation cubization context handle.
     * @return True if the requested operation succeeds.
     */
    bool Cubization(float percent, std::shared_ptr<OPCubizationContext> context);

    /**
     * @brief Applies the cubization operation to the current selection.
     * @param percent Relative amount as a fraction of the reference value.
     * @param box Axis-aligned bounds.
     * @param context Shared operation cubization context handle.
     * @return True if the requested operation succeeds.
     */
    bool Cubization(
        float                                percent,
        const XOS::TS::Math3D::AABB::Box&    box,
        std::shared_ptr<OPCubizationContext> context);

    /**
     * @brief Applies the sphericize operation to the current selection.
     * @param percent Relative amount as a fraction of the reference value.
     * @param context Shared operation sphericize context handle.
     * @return True if the requested operation succeeds.
     */
    bool Sphericize(float percent, std::shared_ptr<OPSphericizeContext> context);

    /**
     * @brief Applies the sphericize operation to the current selection.
     * @param percent Relative amount as a fraction of the reference value.
     * @param center Center in model coordinates.
     * @param r Radius in model units.
     * @param context Shared operation sphericize context handle.
     * @return True if the requested operation succeeds.
     */
    bool Sphericize(
        float                                percent,
        const glm::vec3&                     center,
        float                                r,
        std::shared_ptr<OPSphericizeContext> context);

    /**
     * @brief Binds the target of the parameterless projection, or clears it with null.
     * @param target Shared target in the same coordinate frame as the edited surface.
     */
    void SetShrinkTarget(std::shared_ptr<const Mesh> target) noexcept {
        shrink_target_ = std::move(target);
    }

    /**
     * @brief Applies nearest-surface projection to the previously bound target.
     * @return False for a missing target or a rejected candidate.
     */
    [[nodiscard]] bool ShrinkWrap();

    /**
     * @brief Projects the active vertices without modifying the target or source topology.
     * @param target Immutable manifold in the same local space, borrowed until return.
     * @param options Search, offset and optional vertex weight settings.
     * @return True for a valid evaluation, including a missed ray or unchanged surface.
     * @details Requires the BVH component. Invalid candidates leave the mesh unchanged.
     */
    [[nodiscard]] bool ShrinkWrap(const Mesh& target, const ShrinkWrapOptions& options = {});

    /**
     * @brief Retrieves the convex hull of the deformation editing operation.
     * @return Shared ownership of the resulting mesh.
     */
    std::shared_ptr<Mesh> ConvexHull();

    /**
     * @brief Thickens an open surface and commits only a verified closed shell.
     * @param context Shared operation substantialize context handle.
     * @param front Outward displacement, clamped to zero.
     * @param back Inward displacement, clamped to zero.
     * @return True if the requested operation succeeds.
     */
    bool Substantialize(
        std::shared_ptr<OPSubstantializeContext> context,
        float                                    front = 0.1,
        float                                    back  = 0.1);

    /**
     * @brief Applies the taper operation to the current selection.
     * @param context Shared operation taper context handle.
     * @param dir Direction vector.
     * @param percent Relative amount as a fraction of the reference value.
     * @return True if the requested operation succeeds.
     */
    bool Taper(
        std::shared_ptr<OPTaperContext> context,
        XOS::TS::Math3D::CoordinateDir  dir,
        float                           percent = 0);

    /**
     * @brief Applies the contort operation to the current selection.
     * @param context Shared operation contort context handle.
     * @param dir Direction vector.
     * @param angle Absolute twist angle in degrees.
     * @return True if the requested operation succeeds.
     */
    bool Contort(
        std::shared_ptr<OPContortContext> context,
        XOS::TS::Math3D::CoordinateDir    dir,
        float                             angle = 0);

private:

    /**
     * @brief Reverses all oriented rings after a negative determinant transformation.
     * @param candidate Private position edit sharing the original topology.
     * @return True if the reoriented result was published.
     */
    [[nodiscard]] bool CommitReflection(Mesh& candidate);

    /**
     * @brief Optional target retained for successive nearest-surface edits.
     */
    std::shared_ptr<const Mesh> shrink_target_;

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh>& mesh_;
};

}

#endif
