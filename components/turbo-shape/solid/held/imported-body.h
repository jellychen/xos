/**
 * @file imported-body.h
 * @brief Tracks native entity indices after reconstruction.
 * @details C++20 adaptation of SolidCore held geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_IMPORTED_BODY_H
#define TS_SOLID_HELD_IMPORTED_BODY_H

#include "held-body.h"

namespace XOS::TS::Solid {

/**
 * @brief Reconstruction and maps from record indices to the new snapshot.
 */
struct ImportedBody {
    /**
     * @brief Independent, inspected reconstruction.
     */
    HeldBody body_;

    /**
     * @brief Destination face ids followed by destination edge ids, each in source order.
     */
    std::vector<std::uint64_t> faces_, edges_;
};

}

#endif
