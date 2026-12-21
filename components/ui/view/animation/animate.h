/**
 * @file animate.h
 * @brief Exposes typed component animation with a unified playback handle.
 */

#ifndef NXR_UI_VIEW_ANIMATION_ANIMATE_H
#define NXR_UI_VIEW_ANIMATION_ANIMATE_H

#include "animation-handle.h"
#include "animation-options.h"
#include "animation-values.h"
#include "stagger.h"

#include <span>

namespace XOS::UI {

/**
 * @brief Animate the supplied base properties together.
 * @param target Shared-owned element whose properties will change, used on the UI thread.
 * @param values Property endpoints and optional percentage keyframes.
 * @param options Timing and playback options for the whole group.
 * @param complete Optional callback invoked after the group reaches its terminal values.
 * @return Playback handle, or an empty handle for invalid input or an unowned element.
 * @details Starting a managed animation with overlapping properties retires the older group.
 *          An immediate one-shot forward spring with an implicit starting transform carries
 *          velocity from a running direct forward transform tween still controlling the base pose.
 */
[[nodiscard]] AnimationHandle Animate(
    Element&                      target,
    const AnimationValues&        values,
    const AnimationOptions&       options  = {},
    std::function<void(Element&)> complete = {});

/**
 * @brief Animate multiple components as a group on the same native frame clock.
 * @param clock Shared-owned ancestor of all targets, used on the UI thread.
 * @param targets Borrowed ordered target list. Each component must have shared ownership.
 * @param values Endpoints and optional keyframes, with current values resolved per target.
 * @param options Per-target finite timing. Autoplay controls the whole group.
 * @param stagger Offset between target start times, with zero starting them together.
 * @param complete Optional callback invoked with the clock owner when the group ends.
 * @return Group playback handle, or an empty handle when the targets or timing are invalid.
 */
[[nodiscard]] AnimationHandle Animate(
    Element&                      clock,
    std::span<Element* const>     targets,
    const AnimationValues&        values,
    const AnimationOptions&       options  = {},
    Stagger                       stagger  = {},
    std::function<void(Element&)> complete = {});

}

#endif
