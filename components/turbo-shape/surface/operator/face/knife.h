/**
 * @file knife.h
 * @brief Atomic freehand cuts, projection and infinite plane sections.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_KNIFE_H
#define TS_SURFACE_OPERATOR_FACE_KNIFE_H

#include "surface/mesh.h"

#include <span>

#include <glm/vec3.hpp>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Distinguishes a successful plane query with no new edges from an unsafe edit.
 */
enum class PlaneCutStatus {
    /**
     * @brief A section or capped half was committed.
     */
    CUT,

    /**
     * @brief The plane missed, touched, coincided with existing edges or would leave no solid.
     */
    UNCHANGED,

    /**
     * @brief Invalid parameters, invalid input geometry or an unsupported open half-solid.
     */
    INVALID_INPUT,

    /**
     * @brief The requested result could not be represented by the local halfedge edits.
     */
    UNSAFE_RESULT
};

/**
 * @brief Selects which material survives an infinite plane cut.
 */
enum class KnifeSide {
    /**
     * @brief Insert the section and retain the connected surface on both sides.
     */
    BOTH,

    /**
     * @brief Keep the closed half on the side pointed to by the plane normal.
     */
    POSITIVE,

    /**
     * @brief Keep the closed half opposite the plane normal.
     */
    NEGATIVE
};

/**
 * @brief Controls wire closure and depth selection during projection.
 */
struct KnifeOptions {
    /**
     * @brief Connect the last point to the first without repeating it.
     */
    bool closed_ = false;

    /**
     * @brief Cut every depth layer, including back faces.
     */
    bool through_ = false;
};

/**
 * @brief Cuts polygonal surfaces with strokes or infinite planes on a private COW branch.
 */
class Knife final {
public:

    /**
     * @brief Cuts a 3D stroke lying on the surface. Include a point at each fold.
     * @param mesh Live editable surface.
     * @param path Piecewise linear object-space stroke.
     * @param closed Join its last and first positions.
     * @return True on a topology change. A miss or failed cut leaves mesh unchanged.
     */
    [[nodiscard]] static bool Cut(Mesh& mesh, std::span<const glm::vec3> path, bool closed = false);

    /**
     * @brief Projects a wire along parallel rays and clips it against the target surface.
     * @param mesh Live editable surface.
     * @param path Object-space wire. Depth along direction is ignored.
     * @param direction View direction from the observer toward the mesh.
     * @param options Open or closed outline and visible or through cut.
     * @return True only after all selected cuts have been embedded.
     */
    [[nodiscard]] static bool Project(
        Mesh&                      mesh,
        std::span<const glm::vec3> path,
        glm::vec3                  direction,
        KnifeOptions               options = {});

    /**
     * @brief Casts rays from one eye through a finite wire in object space.
     * @param mesh Editable surface.
     * @param path Points in front of the eye. Consecutive rays must span a nonzero angle.
     * @param eye Finite projection center. Surfaces behind the eye are excluded.
     * @param options Wire closure and whether to include occluded layers.
     * @return True after committing a subdivision, false on a miss or invalid cut.
     */
    [[nodiscard]] static bool ProjectFrom(
        Mesh&                      mesh,
        std::span<const glm::vec3> path,
        glm::dvec3                 eye,
        KnifeOptions               options = {});

    /**
     * @brief Inserts a section on the entire infinite plane without a finite cutting polygon.
     * @param mesh Surface to edit, including all disconnected components.
     * @param point Any finite point on the plane in model coordinates.
     * @param normal Nonzero plane normal of arbitrary length.
     * @param keep Both connected sides by default, or a capped half of a closed solid.
     * @param tolerance Additional on-plane tolerance in model units.
     * @return CUT on publication, UNCHANGED for a no-op, or an explicit safety failure.
     */
    [[nodiscard]] static PlaneCutStatus CutPlane(
        Mesh&      mesh,
        glm::dvec3 point,
        glm::dvec3 normal,
        KnifeSide  keep      = KnifeSide::BOTH,
        double     tolerance = 0);

    /**
     * @brief Cuts every component with an unbounded plane. Single-sided cuts cap closed solids.
     * @param mesh Editable solid or, for BOTH only, an open surface.
     * @param point Any point on the plane, in model units.
     * @param normal Nonzero plane normal. Its magnitude does not affect the result.
     * @param keep Retain the entire subdivided mesh or one closed half.
     * @param tolerance Additional distance in model units for treating vertices as on the plane.
     * @return True on a completed edit. Tangencies, empty results and failed cuts leave mesh
     * intact.
     */
    [[nodiscard]] static bool Bisect(
        Mesh&      mesh,
        glm::dvec3 point,
        glm::dvec3 normal,
        KnifeSide  keep      = KnifeSide::BOTH,
        double     tolerance = 0);
};

}

#endif
