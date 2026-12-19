/**
 * @file solidify.h
 * @brief Shell generation on open sheets and closed solids.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_SOLIDIFY_H
#define TS_SURFACE_OPERATOR_DEFORMATION_SOLIDIFY_H

#include "solidify-map.h"

#include <memory>

namespace XOS::TS::Surface::DeformationOps {

class OPSubstantializeContext;

/**
 * @brief Builds two offset surfaces, reversing the back and joining every boundary loop.
 * @details Both distances are nonnegative in model units. Supply at least one positive
 * distance. On a closed source the back creates a cavity. Use as a modifier or standalone.
 * @code
 * Solidify shell{.front_ = 0, .back_ = 0.1f, .even_thickness_ = true};
 * SolidifyMap mapping;
 * auto preview = shell.Preview(source, &mapping);
 * @endcode
 */
struct Solidify {
    /**
     * @brief Outward and inward displacements from the original control surface.
     */
    Scalar front_ = Scalar(.1);
    Scalar back_  = Scalar(.1);

    /**
     * @brief Fit offsets to incident face planes instead of stepping along the vertex normal.
     */
    bool even_thickness_ = false;

    /**
     * @brief Reject an even offset when the displacement exceeds this multiple of the distance.
     */
    double max_miter_ = 8;

    /**
     * @brief Computes a verified private shell with independent UVs on each wall strip.
     * @param source Immutable control surface.
     * @param mapping Optional accepted handle correspondence, untouched on failure.
     * @return Closed shell or null if the offsets or local shell construction fail.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Preview(const Mesh& source, SolidifyMap* mapping = nullptr)
        const;

    /**
     * @brief Publishes a shell in one COW transaction.
     * @param mesh Active surface, unchanged on rejection.
     * @param mapping Optional handle correspondence for the accepted shell.
     * @return Whether both layers and all wall strips were accepted.
     */
    [[nodiscard]] bool Apply(Mesh& mesh, SolidifyMap* mapping = nullptr) const;

    /**
     * @brief Evaluates this operation as a modifier stack callback.
     * @param work Private mesh replaced only after successful evaluation.
     * @return False on a missing or unsafe candidate.
     */
    [[nodiscard]] bool operator()(std::shared_ptr<Mesh>& work) const;

private:

    friend class OP;

    /**
     * @brief Records interactive controls only when the legacy caller needs them.
     * @param source Immutable parent surface.
     * @param mapping Private output handles, discarded if evaluation fails.
     * @param session Optional unpublished drag records.
     * @return Verified private shell or null.
     */
    [[nodiscard]] std::shared_ptr<Mesh>
    Build(const Mesh& source, SolidifyMap& mapping, OPSubstantializeContext* session) const;
};

}

#endif
