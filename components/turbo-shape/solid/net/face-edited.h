/**
 * @file face-edited.h
 * @brief Describes the certified change to an individual face.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_FACE_EDITED_H
#define TS_SOLID_NET_FACE_EDITED_H

#include "net-shape.h"

namespace XOS::TS::Solid {

/**
 * @brief Face result in request order.
 */
struct FaceEdited {
    /**
     * @brief Face index preserved by the edit.
     */
    std::size_t face_ = 0;

    /**
     * @brief Original and resulting net shapes.
     */
    NetShape before_, after_;

    /**
     * @brief Whole-domain upper bound on displacement in model units.
     */
    double bound_ = 0.;
};

}

#endif
