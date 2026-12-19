/**
 * @file uncut-regions.h
 * @brief Reuses inside and outside classifications away from Boolean intersection curves.
 */

#ifndef TS_BOOLEAN_UNCUT_REGIONS_H
#define TS_BOOLEAN_UNCUT_REGIONS_H

#include "face-cuts.h"

namespace XOS::TS::Detail {

/**
 * @brief Propagates a known occupancy through vertices with no incident cut.
 */
class UncutRegions final {
public:

    /**
     * @brief Treats every corner of every cut polygon as a barrier.
     * @param source Polygon index whose untouched regions are being classified.
     * @param other Oriented solid defining containment.
     * @param bounds Bounds of the complete other solid.
     * @param cuts Intersections keyed by original parent.
     */
    UncutRegions(
        const FaceIndex& source,
        const FaceIndex& other,
        const Bounds&    bounds,
        const Cuts&      cuts);

    /**
     * @brief Classifies one untouched polygon in source order.
     * @param face Parent primitive with no cut or boundary-contact entry.
     * @return Occupancy or an oriented coplanar contact.
     */
    [[nodiscard]] int Classify(unsigned face);

private:

    /**
     * @brief Borrowed indices and conservative bounds for this pass.
     */
    const FaceIndex& source_;
    const FaceIndex& other_;
    const Bounds&    bounds_;

    /**
     * @brief Negative states cannot act as occupancy witnesses.
     */
    static constexpr int8_t kBlocked = -2;
    static constexpr int8_t kUnknown = -1;

    /**
     * @brief Owner-specific occupancy at each original vertex.
     */
    std::vector<int8_t> labels_;
};

}

#endif
