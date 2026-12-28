/**
 * @file assembly-face-history.h
 * @brief Records the causes of each assembled face.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_ASSEMBLY_FACE_HISTORY_H
#define TS_SOLID_HELD_ASSEMBLY_FACE_HISTORY_H

#include "assembly-origin.h"

#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Source list and change for one surviving or newly created face.
 */
struct AssemblyFaceHistory {
    /**
     * @brief Keeps, retrims, subdivides, combines or creates a face.
     */
    enum class Change : std::uint8_t {
        KEPT,
        MODIFIED,
        SPLIT,
        MERGED,
        GENERATED
    };

    /**
     * @brief Origins in caller order and their relation to this face.
     */
    std::vector<AssemblyOrigin> origins_;
    Change                      change_ = Change::GENERATED;
};

}

#endif
