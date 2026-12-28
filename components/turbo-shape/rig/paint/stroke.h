/**
 * @file stroke.h
 * @brief Stashes pending strokes separately from saved versions.
 */

#ifndef TS_RIG_PAINT_STROKE_H
#define TS_RIG_PAINT_STROKE_H

#include "rig/state.h"
#include "rig/transfer/surface.h"

namespace XOS::TS::Rig::Detail {

/**
 * @brief A frozen posed surface and a private COW working version.
 */
struct Stroke {
    /**
     * @brief Candidate and active weight group.
     */
    std::shared_ptr<State> candidate_;
    BoneId                 bone_ = kNoBone;
    Brush                  brush_;

    /**
     * @brief The session pins the posed mesh until cancellation or commit.
     */
    SurfaceIndex surface_;

    /**
     * @brief First checked triangle of each logical face in the frozen preview.
     */
    std::vector<uint32_t> first_triangles_;

    /**
     * @brief Logical edge adjacency for local falloff and smoothing.
     */
    std::vector<std::vector<uint32_t>> neighbors_;

    /**
     * @brief Reusable geodesic distance scratch.
     */
    std::vector<double> distance_;

    /**
     * @brief Whether any sample modified a row.
     */
    bool changed_ = false;
};

}

#endif
