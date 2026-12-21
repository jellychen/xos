/**
 * @file stagger.h
 * @brief Describes evenly spaced start times across a group of components.
 */

#ifndef NXR_UI_VIEW_ANIMATION_STAGGER_H
#define NXR_UI_VIEW_ANIMATION_STAGGER_H

#include <chrono>

namespace XOS::UI {

/**
 * @brief Starts a batch of animations outward from a chosen position in target order.
 */
struct Stagger {
    /**
     * @brief Position that starts at the batch's initial time.
     */
    enum class Origin {
        /**
         * @brief Start at the first target and advance toward the last.
         */
        FIRST,

        /**
         * @brief Start at the middle target or pair, then advance toward both ends.
         */
        CENTER,

        /**
         * @brief Start at the last target and advance toward the first.
         */
        LAST,
    };

    /**
     * @brief Nonnegative interval between adjacent groups of start times, in milliseconds.
     */
    std::chrono::milliseconds interval_{};

    /**
     * @brief Initial position in the supplied target order.
     */
    Origin origin_ = Origin::FIRST;
};

}

#endif
