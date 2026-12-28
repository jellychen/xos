/**
 * @file proof-definition.h
 * @brief Keeps the definition next to the immutable tensor supplied by a fast construction.
 * @details C++20 adaptation of SolidCore offset_definition. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_PROOF_DEFINITION_H
#define TS_SOLID_HELD_PROOF_DEFINITION_H

#include "proof.h"

namespace XOS::TS::Solid::Detail {

class BodyMotion;

/**
 * @brief Sampled offset metadata. A lost normal under non-uniform scale remains unverified.
 */
struct ProofDefinition {
    /**
     * @brief Exact original tensor, absent after a nonuniform deformation.
     */
    Surface base_;

    /**
     * @brief Signed offset and claimed error, both in model units.
     */
    double distance_, bound_;

    /**
     * @brief Borrows a definition for as long as its net lives.
     * @param net Original support.
     * @return Attached definition or null for a surface without pending proof.
     */
    [[nodiscard]] static const ProofDefinition* Find(const Surface& net) noexcept;

    /**
     * @brief Creates an independent support retaining this definition.
     * @param net New or reparameterized tensor sheet.
     * @return Detached handle or an invalid surface.
     */
    [[nodiscard]] Surface Bind(const Surface& net) const;

    /**
     * @brief Carries an unverified claim through a placement.
     * @param net Placed tensor.
     * @param motion Applied affine transformation.
     * @return Placed support with the original claim transformed or marked unprovable.
     */
    [[nodiscard]] Surface Placed(const Surface& net, const BodyMotion& motion) const;

    /**
     * @brief Computes the Bernstein offset bound on every span.
     * @param net Tensor being checked.
     * @return Finite proved error, or infinity if the claim cannot be proved.
     */
    [[nodiscard]] double Error(const Surface& net) const;
};

}

#endif
