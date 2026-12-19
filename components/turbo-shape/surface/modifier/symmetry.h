/**
 * @file symmetry.h
 * @brief Non-destructive planar symmetry for single-sided polygon cages.
 */

#ifndef TS_SURFACE_MODIFIER_SYMMETRY_H
#define TS_SURFACE_MODIFIER_SYMMETRY_H

#include "symmetry-map.h"

#include <memory>

#include <glm/vec3.hpp>

namespace XOS::TS::Surface {

namespace Detail {
struct ContactIndex;
}

/**
 * @brief Mirrors a cage on either side of a plane and welds coincident boundary edges.
 * @details All off-plane vertices must lie on one side. Cut crossing faces before use.
 * @code
 * ModifierStack stack;
 * stack.Append(Symmetry{.normal_ = {0, 0, 1}, .weld_distance_ = 1e-6});
 * auto solid = stack.Preview(cage);
 * @endcode
 */
struct Symmetry {
    /**
     * @brief Plane normal, normalized internally. Its signed distance from the origin is offset_.
     */
    glm::dvec3 normal_{1, 0, 0};
    double     offset_ = 0;

    /**
     * @brief Absolute distance within which boundary samples project onto the plane.
     */
    double weld_distance_ = 0;

    /**
     * @brief Require a complete solid, including shell orientation and cavity parity.
     */
    bool require_closed_ = true;

    /**
     * @brief Reflect texture axes about 0.5 on the copy. Seam values live on corners.
     */
    bool flip_u_ = false;
    bool flip_v_ = false;

    /**
     * @brief Builds an independent reflected version with a full contact check.
     * @param source Valid single-sided cage, read only during evaluation.
     * @param mapping Optional destination for accepted handle correspondence only.
     * @return New surface or null if the requested symmetry is inadmissible.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Preview(const Mesh& source, SymmetryMap* mapping = nullptr)
        const;

    /**
     * @brief Publishes a verified result once, preserving all original live handles.
     * @param mesh Active control cage, unchanged on refusal.
     * @param mapping Optional accepted correspondence, unchanged on refusal.
     * @return True after publishing the complete version.
     */
    [[nodiscard]] bool Apply(Mesh& mesh, SymmetryMap* mapping = nullptr) const;

    /**
     * @brief Evaluates this modifier directly as a ModifierStack callback.
     * @param work Private stage version replaced only on success.
     * @return True after a successful evaluation.
     */
    [[nodiscard]] bool operator()(std::shared_ptr<Mesh>& work) const;

private:

    friend struct Mirror;

    /**
     * @brief Uses the preceding mirror stage's inspection on that exact version.
     * @param source Control with clean connectivity and no invalid contact.
     * @param mapping Optional reflected slot correspondence.
     * @param index Optional retained inspection for repeated position updates.
     * @return Fully inspected child, or null on rejection.
     */
    [[nodiscard]] std::shared_ptr<Mesh> PreviewChecked(
        const Mesh&           source,
        SymmetryMap*          mapping,
        Detail::ContactIndex* index = nullptr) const;
};

}

#endif
