/**
 * @file sheet-parts.h
 * @brief Collects independently retained faces and their optional remainder.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_SHEET_PARTS_H
#define TS_SOLID_HELD_SHEET_PARTS_H

#include "held-sheet.h"

namespace XOS::TS::Solid {

/**
 * @brief Atomic result of separating selected faces from a shell.
 */
struct SheetParts {
    /**
     * @brief Individual sheets in deduplicated pick order.
     */
    std::vector<HeldSheet> pieces_;

    /**
     * @brief Remaining faces, absent when all faces were separated.
     */
    std::optional<HeldSheet> rest_;
};

}

#endif
