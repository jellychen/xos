/**
 * @file guidance.h
 * @brief Carries one attempt's explicit closures through the private repair pipeline.
 */

#ifndef TS_SOUP_DOCTOR_ASSIST_GUIDANCE_H
#define TS_SOUP_DOCTOR_ASSIST_GUIDANCE_H

#include "choice.h"
#include "soup/doctor/closure-plan.h"

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Temporary state borrowed only for a single preview, never stored in a Soup.
 */
struct Guidance final : ClosurePlan {
    /**
     * @brief Original vertex cycles from the session's selection index.
     */
    std::span<const std::vector<uint32_t>> boundaries_;

    /**
     * @brief One assignment per original cycle, indexed like boundaries_.
     */
    std::span<const Choice> choices_;

    /**
     * @brief Sorted corner triples used to detect later loss of a requested patch.
     */
    std::vector<std::array<float, 9>> required_;

    /**
     * @brief Separates chosen rims from automatic profile fitting and creates checked patches.
     * @param map Private candidate with provisional caps.
     * @param firstCap First provisional cap.
     * @param details Receives actual closure statistics.
     * @param patches Receives validated manual patches for insertion after automatic fitting.
     * @return False on an absent, duplicated, deferred or incompatible selection.
     */
    [[nodiscard]] bool Apply(
        PolygonMap&           map,
        size_t                firstCap,
        RepairDetails&        details,
        std::vector<Polygon>& patches) override;

    /**
     * @brief Checks that all requested triangle surfaces survived later repair stages.
     * @param map Working face ancestry.
     * @param geometry Final checked triangle stream.
     * @return True only when every requested surface is intact.
     */
    [[nodiscard]] bool Matches(const PolygonMap& map, const Geometry& geometry) const override;
};

}

#endif
