/**
 * @file body-compound.h
 * @brief Retains independent solid snapshots and their per-piece provenance.
 * @details C++20 adaptation of SolidCraft kernel-api topology. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_BODY_COMPOUND_H
#define TS_SOLID_TOPO_BODY_COMPOUND_H

#include "body.h"
#include "topology.h"

namespace XOS::TS::Solid {

/**
 * @brief Immutable grouping of already separate closed bodies, without cutting or welding.
 */
class BodyCompound {
public:

    /**
     * @brief Joins independent pieces, preserving each native face, edge and vertex.
     * @param bodies At least two valid, mutually disjoint and non-touching body snapshots.
     * @pre The caller has established separation. This operation does no intersection tests.
     * @return A shared snapshot group, or no value for invalid handles or unsupported counts.
     */
    [[nodiscard]] static std::optional<BodyCompound> JoinPieces(std::span<const Body> bodies);

    /**
     * @brief Selects independent groups without changing the source or duplicating geometry.
     * @param groups Nonempty lists of distinct indices into Pieces(), in desired order.
     * @return One compound per list, or no value if any selection is invalid.
     */
    [[nodiscard]] std::optional<std::vector<BodyCompound>> Parts(
        std::span<const std::vector<std::size_t>> groups) const;

    /**
     * @brief Reads the retained pieces.
     * @return Borrowed closed snapshots in selection order.
     */
    [[nodiscard]] std::span<const Body> Pieces() const noexcept {
        return pieces_;
    }

    /**
     * @brief Resolves the original input of every piece after any number of selections.
     * @return Borrowed original piece indices, parallel to Pieces().
     */
    [[nodiscard]] std::span<const std::uint32_t> Sources() const noexcept {
        return sources_;
    }

    /**
     * @brief Builds a numbered record on demand, retaining original input identity.
     * @return Topology or no value on index overflow. The upper 32 bits of each entity
     * identifier name its original input piece and the lower 32 bits its native index.
     */
    [[nodiscard]] std::optional<Topology> Numbered() const;

private:

    friend class HeldKernel;

    /**
     * @brief Starts an unpublished group for checked construction.
     */
    BodyCompound() = default;

    /**
     * @brief Ordered handles with unchanged local geometry and native entity indices.
     */
    std::vector<Body> pieces_;

    /**
     * @brief Original piece ordinal of each handle, stable across nested selections.
     */
    std::vector<std::uint32_t> sources_;
};

}

#endif
