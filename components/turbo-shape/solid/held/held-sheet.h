/**
 * @file held-sheet.h
 * @brief Retains exact faces and their source identifiers independently of the owning solid.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_HELD_SHEET_H
#define TS_SOLID_HELD_HELD_SHEET_H

#include "held-body.h"
#include "solid/topo/topology.h"

namespace XOS::TS::Solid {

/**
 * @brief Immutable selection on a shared, checked boundary with independently numbered incidence.
 */
class HeldSheet {
public:

    /**
     * @brief One directed rim in local edge order. True traverses the stored endpoints forward.
     */
    using Rim = std::vector<std::pair<std::uint32_t, bool>>;

    /**
     * @brief Borrows the original solid, including tolerances and trim parameterization.
     * @return Immutable owner shared by all parts.
     */
    [[nodiscard]] const HeldBody& Source() const& noexcept {
        return source_;
    }

    /**
     * @brief Borrows topology whose face, edge and vertex identifiers map directly to the owner.
     * @return Numbered incidence, including disconnected components.
     */
    [[nodiscard]] const Topology& Incidence() const& noexcept {
        return topology_;
    }

    /**
     * @brief Lists the free edges as nonintersecting cycles in the displayed winding.
     * @return Rims in local edge indices.
     */
    [[nodiscard]] std::span<const Rim> Rims() const& noexcept {
        return rims_;
    }

    /**
     * @brief Tests a face against its original outward sense.
     * @param face Local face index.
     * @return True for a flipped face or no value outside this sheet.
     */
    [[nodiscard]] std::optional<bool> Reversed(std::size_t face) const noexcept;

    /**
     * @brief Looks up a retained analytic or rational face without changing its parameterization.
     * @param face Local face index.
     * @return Source support or no value outside this sheet.
     */
    [[nodiscard]] std::optional<FaceExact> ExactFace(std::size_t face) const;

    /**
     * @brief Resolves a sheet edge to its exact spatial curve.
     * @param edge Local edge index.
     * @return Original curve or no value for an invalid index.
     */
    [[nodiscard]] std::optional<HeldCurve> EdgeCurve(std::size_t edge) const noexcept;

    /**
     * @brief Recovers the checked solid only for complete, outward coverage.
     * @return Original closed snapshot or no value for an open or inverted selection.
     */
    [[nodiscard]] std::optional<HeldBody> ClosedBody() const;

    /**
     * @brief Packs only selected triangles with local face indices and a compact weld table.
     * @param tolerance Chord and packing error budget.
     * @param origin Reference point for float coordinates.
     * @return Oriented render data or an explicit failure.
     */
    [[nodiscard]] RenderMesh Triangulate(double tolerance = .01, const glm::dvec3& origin = {})
        const;

private:

    friend class HeldKernel;

    /**
     * @brief Exchanges the two uses of every selected face as a single edit.
     * @param faces Local indices or all faces when empty.
     * @return Reoriented copy with unchanged numbering or no value on a split fan.
     */
    [[nodiscard]] std::optional<HeldSheet> Flip(std::span<const std::size_t> faces) const;

    /**
     * @brief Binds one candidate to its immutable source.
     * @param source Owner of every original control and curve.
     */
    explicit HeldSheet(const HeldBody& source) : source_(source) {
    }

    /**
     * @brief Builds a face subset using source indices and a relative reversal flag.
     * @param source Checked solid.
     * @param faces Face identifiers paired with their orientation changes.
     * @return Validated candidate or no value on a pinch or inconsistent orientation.
     */
    [[nodiscard]] static std::optional<HeldSheet> Build(
        const HeldBody&                                 source,
        std::span<const std::pair<std::uint32_t, bool>> faces);

    /**
     * @brief Retained geometry and edge tolerances.
     */
    HeldBody source_;

    /**
     * @brief Compact topology with original identifiers.
     */
    Topology topology_;

    /**
     * @brief One relative reversal bit per local face.
     */
    std::vector<unsigned char> reversed_;

    /**
     * @brief Directed free rims without duplicate closing entries.
     */
    std::vector<Rim> rims_;
};

}

#endif
