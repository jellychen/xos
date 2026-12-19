/**
 * @file mirror.h
 * @brief Editable axis mirrors with a shared seam and optional transform clipping.
 */

#ifndef TS_SURFACE_MODIFIER_MIRROR_H
#define TS_SURFACE_MODIFIER_MIRROR_H

#include "surface/mesh.h"

#include <memory>
#include <span>

#include <glm/vec3.hpp>

namespace XOS::TS::Surface {

struct MirrorSelection;

namespace Detail {
struct MirrorMotion;
}

/**
 * @brief Reflects a control cage on one or more model axes as a single modifier.
 * @details Edit methods update only the control cage and return its independent evaluated mesh.
 * Provide a snapshot of the drag start for each absolute interactive update.
 */
struct Mirror {
    /**
     * @brief Active X, Y and Z reflections about the corresponding origin coordinates.
     */
    glm::bvec3 axes_{true, false, false};
    glm::dvec3 origin_{0};

    /**
     * @brief Bisect a crossing control on selected axes. Flip retains the negative side.
     */
    glm::bvec3 bisect_{false};
    glm::bvec3 flip_{false};

    /**
     * @brief Maximum source-to-copy separation for merging and edit-mode clipping tolerance.
     */
    double merge_distance_ = .001;

    /**
     * @brief Pin seam samples during edits and stop motion through enabled mirror planes.
     */
    bool clipping_ = false;

    /**
     * @brief Demand a solid even for an open control cage. Closed inputs always stay closed.
     */
    bool require_closed_ = false;

    /**
     * @brief Reverse the chosen texture axes on each reflected copy.
     */
    bool flip_u_ = false;
    bool flip_v_ = false;

    /**
     * @brief Constrains an absolute target relative to the position at transform start.
     * @param start Original control coordinate.
     * @param target Proposed coordinate before clipping.
     * @return Constrained coordinate. Unselected axes retain the proposed values.
     */
    [[nodiscard]] Point ClipPosition(const Point& start, Point target) const noexcept;

    /**
     * @brief Updates a batch of control positions as one checked edit.
     * @param cage Editable source, unchanged on failure.
     * @param vertices Distinct control handles at transform start.
     * @param targets Absolute model-space destinations in the same order.
     * @return Evaluated mirror or null on rejection.
     */
    [[nodiscard]] std::shared_ptr<Mesh>
    Edit(Mesh& cage, std::span<const Vertex> vertices, std::span<const Point> targets) const;

    /**
     * @brief Extrudes a selected region, omitting side walls along clipped seams.
     * @param cage Editable control cage.
     * @param faces Selected control polygons.
     * @param offset Model-space translation of the selected region.
     * @return Verified mirror and updated cage on success, null with no edit otherwise.
     */
    [[nodiscard]] std::shared_ptr<Mesh>
    Extrude(Mesh& cage, std::span<const Face> faces, const Point& offset) const;

    /**
     * @brief Raises each connected region along its own uniform normal in a single edit.
     * @param cage Authored mesh updated only when every region can move safely.
     * @param faces Distinct control polygons.
     * @param distance Signed displacement in model units.
     * @return Verified mirror or null if any region is ambiguous or unsafe.
     */
    [[nodiscard]] std::shared_ptr<Mesh>
    ExtrudeAlongNormals(Mesh& cage, std::span<const Face> faces, float distance) const;

    /**
     * @brief Insets a region without an extra strip at an open mirror seam by default.
     * @param cage Editable control cage.
     * @param faces Selected control polygons.
     * @param thickness Positive perpendicular offset in model units.
     * @param boundary Include open edges as inset borders, as with Blender's Boundary option.
     * @return Verified mirror and updated cage on success, null with no edit otherwise.
     */
    [[nodiscard]] std::shared_ptr<Mesh>
    Inset(Mesh& cage, std::span<const Face> faces, double thickness, bool boundary = false) const;

    /**
     * @brief Evaluates all enabled axes without modifying the control.
     * @param source Mesh in model space.
     * @return Independent checked version or null if the result cannot be a manifold.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Preview(const Mesh& source) const;

    /**
     * @brief Replaces a control with its evaluated surface in one commit.
     * @param mesh Active version, unchanged on rejection.
     * @return True after the complete mirror passes inspection.
     */
    [[nodiscard]] bool Apply(Mesh& mesh) const;

    /**
     * @brief Evaluates this stage in a modifier stack.
     * @param work Private stack version.
     * @return True when the replacement is valid.
     */
    [[nodiscard]] bool operator()(std::shared_ptr<Mesh>& work) const;

private:

    friend class MirrorEditor;

    /**
     * @brief Evaluates all copies and optionally propagates a private selection.
     * @param source Editable control.
     * @param selection Optional temporary source selection, extended per reflection.
     * @param motion Optional storage for a fixed-topology drag on an untrimmed control.
     * @return Independent evaluated surface.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Evaluate(
        const Mesh&           source,
        MirrorSelection*      selection,
        Detail::MirrorMotion* motion = nullptr) const;

    /**
     * @brief Applies absolute targets with an optional precomputed drag session.
     * @param cage Original control.
     * @param edited Private clipped control, assigned only after successful evaluation.
     * @param vertices Selected distinct control handles.
     * @param targets Target positions before clipping.
     * @param motion Optional immutable stage indices for the same policy.
     * @param verified Optional control providing the last accepted geometric state.
     * @return Valid evaluated mesh and updated control, or null on refusal.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Move(
        const Mesh&                 cage,
        std::shared_ptr<Mesh>&      edited,
        std::span<const Vertex>     vertices,
        std::span<const Point>      targets,
        const Detail::MirrorMotion* motion,
        const Mesh*                 verified = nullptr) const;

    /**
     * @brief Builds a region offset using an optional inspected starting version.
     * @param cage Authoring mesh.
     * @param faces Selected polygons.
     * @param amount Inset thickness or signed extrusion distance.
     * @param inset True for an inset.
     * @param boundary Include open sides in the inset.
     * @param verified Optional previously inspected control.
     * @return Complete checked result or null without modifying the cage.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Offset(
        Mesh&                 cage,
        std::span<const Face> faces,
        double                amount,
        bool                  inset,
        bool                  boundary,
        const Mesh*           verified) const;

    /**
     * @brief Retains the original control sector after a joint operation.
     * @param mesh Private evaluated result with all copies.
     * @param source Original editable control.
     * @return True after restoring open seams or closed lids as appropriate.
     */
    [[nodiscard]] bool Recover(Mesh& mesh, const Mesh& source) const;
};

}

#endif
