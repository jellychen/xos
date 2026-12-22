/**
 * @file net-check.h
 * @brief Combines control net diagnostics without modifying the source.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_NET_CHECK_H
#define TS_SOLID_NET_NET_CHECK_H

#include "crease-run.h"
#include "knot-check.h"
#include "near-pair.h"

namespace XOS::TS::Solid {

/**
 * @brief Read result and geometric findings for one face.
 */
struct NetCheck {
    /**
     * @brief The original unmodified control net and its read status.
     */
    ControlNet net_;

    /**
     * @brief Median nonzero step and detection thresholds in model units.
     */
    double spacing_ = 0., near_limit_ = 0., crease_limit_ = 0.;

    /**
     * @brief Nearby unrelated pairs in index order.
     */
    std::vector<NearPair> near_;

    /**
     * @brief True if more than one thousand qualifying pairs were found.
     */
    bool near_truncated_ = false;

    /**
     * @brief Irregular runs ordered by direction, line and first index.
     */
    std::vector<CreaseRun> creases_;

    /**
     * @brief Result of certified knot removal.
     */
    KnotCheck knots_;
};

}

#endif
