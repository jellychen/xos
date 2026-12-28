/**
 * @file mask.h
 * @brief Defines how a sculpt session interprets painted vertex weights.
 */

#ifndef TS_SCULPTER_SESSION_MASK_H
#define TS_SCULPTER_SESSION_MASK_H

namespace XOS::TS::Sculpter {

/**
 * @brief Versioned selection rule for every tool except mask painting itself.
 */
enum class MaskMode {
    /**
     * @brief Attenuate by one minus the painted weight.
     */
    PROTECT,
    /**
     * @brief Ignore the mask without clearing the painted values.
     */
    DISABLED,
    /**
     * @brief Affect only vertices with a positive weight.
     */
    INSIDE,
    /**
     * @brief Affect only vertices with zero weight.
     */
    OUTSIDE
};

}

#endif
