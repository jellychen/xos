/**
 * @file knife-preview.h
 * @brief Reuses one indexed surface version for successive independent knife previews.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_KNIFE_PREVIEW_H
#define TS_SURFACE_OPERATOR_FACE_KNIFE_PREVIEW_H

#include "knife.h"

#include <memory>

namespace XOS::TS::Surface::Detail {
struct ContactIndex;
}

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Holds a COW snapshot and its immutable model-space contact hierarchy.
 * @details Every call starts from that snapshot and returns a separate editable result.
 * Use IsCurrent before applying it to a live mesh. Rebuild the preview after accepting an edit.
 */
class KnifePreview final {
public:

    /**
     * @brief Indexes the input once, retaining no version on failure.
     * @param source Surface to hold for the lifetime of this preview.
     */
    explicit KnifePreview(const Mesh& source);

    /**
     * @brief Checks source identity including edits to user property columns.
     * @param mesh Live mesh to compare with the captured version.
     * @return True for a valid preview whose source has not changed.
     */
    [[nodiscard]] bool IsCurrent(const Mesh& mesh) const noexcept;

    /**
     * @brief Evaluates one surface stroke without mutating any earlier result.
     * @param path Points on the source faces, including each fold crossing.
     * @param closed Join the endpoints.
     * @return Edited branch or null on a miss, invalid source or failed edit.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Cut(std::span<const glm::vec3> path, bool closed = false)
        const;

    /**
     * @brief Projects a wire using parallel rays on the captured surface.
     * @param path Wire in model space.
     * @param direction Nonzero view direction.
     * @param options Wire closure and depth selection.
     * @return Edited branch or null on failure.
     */
    [[nodiscard]] std::shared_ptr<Mesh>
    Project(std::span<const glm::vec3> path, glm::vec3 direction, KnifeOptions options = {}) const;

    /**
     * @brief Projects a wire with rays from a common eye.
     * @param path Wire in front of the eye.
     * @param eye Projection center in model space.
     * @param options Wire closure and depth selection.
     * @return Edited branch or null on failure.
     */
    [[nodiscard]] std::shared_ptr<Mesh>
    ProjectFrom(std::span<const glm::vec3> path, glm::dvec3 eye, KnifeOptions options = {}) const;

    /**
     * @brief Evaluates an infinite plane section against the captured version.
     * @param point Point on the plane in model units.
     * @param normal Nonzero plane normal.
     * @param keep Both sides or a capped half of a closed solid.
     * @param tolerance Additional on-plane distance in model units.
     * @return Edited branch or null on failure.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Bisect(
        glm::dvec3 point,
        glm::dvec3 normal,
        KnifeSide  keep      = KnifeSide::BOTH,
        double     tolerance = 0) const;

private:

    /**
     * @brief The source mesh and spatial data always belong to a single version.
     */
    std::shared_ptr<const Surface::Detail::ContactIndex> index_;
};

}

#endif
