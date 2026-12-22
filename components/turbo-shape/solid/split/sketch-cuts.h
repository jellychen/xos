/**
 * @file sketch-cuts.h
 * @brief Borrows one or more sketch chains for projection along a common direction.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_SKETCH_CUTS_H
#define TS_SOLID_SPLIT_SKETCH_CUTS_H

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Each chain forms a separate field and follows its segment order.
 */
struct SketchCuts {
    /**
     * @brief Sketch placement.
     */
    PlaneForm plane_;

    /**
     * @brief Chains borrowed for the call.
     */
    std::span<const std::vector<SketchSegment>> curves_;

    /**
     * @brief Default to the sketch normal.
     */
    std::optional<glm::dvec3> along_{};
};

}

#endif
