/**
 * @file repair-diff.h
 * @brief Share immutable repair comparison buffers between viewport frames.
 */
#ifndef APP_SR3D_MODEL_REPAIR_DIFF_H
#define APP_SR3D_MODEL_REPAIR_DIFF_H

#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>

namespace XOS::Nerion {
class Geometry;
}

namespace XOS::Sr3d::Detail {
struct Cage;

/**
 * @brief Before and after highlights use independent polygon numbering.
 */
struct RepairDiff {
    /** @brief Modified or removed source polygons. */
    std::shared_ptr<const Nerion::Geometry> source_;
    /** @brief New triangles on the rechecked candidate. */
    std::shared_ptr<const Nerion::Geometry> surface_;
    /** @brief Candidate perimeter shared by both views in object coordinates. */
    std::shared_ptr<const Nerion::Geometry> rim_;
};

/**
 * @brief Build sparse comparison buffers on the mesh worker.
 * @param original Source polygon numbering.
 * @param repaired Candidate polygon numbering.
 * @param changed Source polygons modified or removed.
 * @param inferred Candidate fills.
 * @param stop Current worker ticket.
 * @return Renderable difference, or null when no reliable overlay exists.
 */
[[nodiscard]] std::shared_ptr<const RepairDiff> BuildRepairDiff(
    const Cage&                    original,
    const Cage&                    repaired,
    std::span<const std::uint32_t> changed,
    std::span<const std::uint32_t> inferred,
    std::stop_token                stop = {});

}
#endif
