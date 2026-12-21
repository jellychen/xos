/**
 * @file body-parts.h
 * @brief Groups closed components by the oriented cutting plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_BODY_PARTS_H
#define TS_SOLID_SPLIT_BODY_PARTS_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Owned immutable snapshots from a successful two-sided cut.
 * @details Each component has its own closed shell. Both groups are nonempty on success.
 */
struct BodyParts {
    /**
     * @brief Components behind the plane, then those along its positive normal.
     */
    std::vector<Body> back_, front_;
};

}

#endif
