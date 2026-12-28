/**
 * @file tapered-fillet.h
 * @brief Returns the checked fillet and the profile assigned to each pick.
 * @details Adapted from SolidCraft HeldKernel::fillet_tapered. See solid/NOTICE.
 */
#ifndef TS_SOLID_HELD_TAPERED_FILLET_H
#define TS_SOLID_HELD_TAPERED_FILLET_H
#include "held-body.h"
#include "solid/blend/fillet-taper.h"

namespace XOS::TS::Solid {

/**
 * @brief A retained round and its ordered edge laws.
 */
struct TaperedFillet {
    /**
     * @brief Inspected result and one optional law per input, empty for constant radii.
     */
    HeldBody                                body_;
    std::vector<std::optional<FilletTaper>> tapers_;
};
}
#endif
