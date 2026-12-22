/**
 * @file side-field.h
 * @brief Prepares oriented supports once for a batch of split face probes.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_SIDE_FIELD_H
#define TS_SOLID_SPLIT_SIDE_FIELD_H

#include "piece-sides.h"
#include "sketch-cuts.h"
#include "swept-curve.h"
#include "solid/surface/projector.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief A surface with optional strip limits and a shared projection seed grid.
 */
class SidePatch {
public:

    /**
     * @brief Prepares a valid support for nearest point queries.
     * @param surface Underlying surface.
     * @param flip Reverse its positive side.
     * @param strip Restrict the angle of a cylinder or the length of a plane.
     */
    explicit SidePatch(Surface surface, bool flip = false, std::optional<glm::dvec2> strip = {});

    /**
     * @brief Projects onto the support before restricting to the patch domain.
     * @param point Interior point of a split face.
     * @return Euclidean distance and signed normal offset, absent on singularities.
     */
    [[nodiscard]] std::optional<glm::dvec2> Measure(glm::dvec3 point) const noexcept;

    /**
     * @brief Reads an affine strip support after the caller verifies that its ends extend.
     * @return Borrowed plane or null for a curved surface.
     */
    [[nodiscard]] const PlaneForm* Plane() const noexcept {
        return std::get_if<PlaneForm>(surface_.Form());
    }

private:

    /**
     * @brief Parameterization and cached projection starts.
     */
    Surface          surface_;
    SurfaceProjector projector_;

    /**
     * @brief Domain including strip limits and orientation relative to the surface.
     */
    ParameterDomain domain_;
    bool            flip_;
};

/**
 * @brief One independent oriented cutting field with ordered patches.
 */
struct SideField {
    /**
     * @brief Side convention and orientation, absent for a projected loop without a unique turn.
     */
    FieldKind           kind_  = FieldKind::PLANE;
    std::optional<bool> ahead_ = true;

    /**
     * @brief Ties are resolved in input order.
     */
    std::vector<SidePatch> patches_;
};

/**
 * @brief Builds one set of support strips per sketch chain.
 * @param tool Sketch projection and borrowed chains.
 * @param bounds Body bounds before expansion.
 * @return Ordered fields or no result on malformed input.
 */
[[nodiscard]] std::optional<std::vector<SideField>> SketchFields(
    const SketchCuts&                        tool,
    const std::pair<glm::dvec3, glm::dvec3>& bounds);

/**
 * @brief Prepares one oriented field per wire using its own direction.
 * @param wires Borrowed spatial curves.
 * @param bounds Target bounds before expansion.
 * @return Fields in input order or no value if a strip cannot be constructed.
 */
[[nodiscard]] std::optional<std::vector<SideField>> WireFields(
    std::span<const SweptCurve>              wires,
    const std::pair<glm::dvec3, glm::dvec3>& bounds);

}

#endif
