/**
 * @file uncut-regions.cc
 * @brief Classifies connected uncut regions without crossing an intersection curve.
 */

#include "uncut-regions.h"

namespace XOS::TS::Detail {

/**
 * @brief Marks shared corners near clipping as unsafe for label propagation.
 * @param source Current operand.
 * @param other Target used for containment queries.
 * @param bounds Complete target extent.
 * @param cuts All contacted parents including coplanar and point contacts.
 */
UncutRegions::UncutRegions(
    const FaceIndex& source,
    const FaceIndex& other,
    const Bounds&    bounds,
    const Cuts&      cuts)
    : source_(source), other_(other), bounds_(bounds) {
    if (source.Count() <= cuts.size()) {
        return;
    }
    labels_.assign(source.PointCount(), kUnknown);
    for (const auto& entry : cuts) {
        for (auto id : source.Outline(entry.first)) {
            labels_[id] = kBlocked;
        }
    }
}

/**
 * @brief Reuses a local witness or takes one sample inside a convex component of the parent.
 * @param face Uncut parent primitive.
 * @return Oriented contact or material occupancy.
 */
int UncutRegions::Classify(unsigned face) {
    const auto ring = source_.Loop(face);
    int        side = kUnknown;
    if (!source_.Box(face).Overlaps(bounds_, other_.Tolerance())) {
        side = 0;
    } else {
        for (int id : ring) {
            if (labels_[id] >= 0) {
                side = labels_[id];
                break;
            }
        }
    }
    if (side == kUnknown) {
        glm::dvec3 center(0);
        for (int id : ring) {
            center += source_.Point(id);
        }
        center /= static_cast<double>(ring.size());
        side = other_.Classify(center, source_.Normal(face));
    }

    /*
     * A coplanar contact describes a particular normal. It is never an
     * occupancy label for another polygon, even on the same component.
     */
    if (side == 0 || side == 1) {
        for (int id : ring) {
            if (labels_[id] != kBlocked) {
                labels_[id] = static_cast<int8_t>(side);
            }
        }
    }
    return side;
}

}
