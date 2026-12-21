/**
 * @file animation-tracks.h
 * @brief Holds the optional track registry for an animated element.
 */

#ifndef NXR_UI_VIEW_ANIMATION_TRACKS_H
#define NXR_UI_VIEW_ANIMATION_TRACKS_H

#include "animation-track.h"

#include <memory>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Keeps track IDs stable across removal and tracks dormant or paused work.
 */
struct AnimationTracks {
    /**
     * @brief Owned tracks in increasing ID order.
     */
    std::vector<std::shared_ptr<AnimationTrack>> entries_;

    /**
     * @brief Most recent ID, retained when every track has finished.
     */
    std::uint64_t next_id_ = 0;

    /**
     * @brief Non-paused tracks, including ones waiting for their configured start.
     */
    std::size_t active_ = 0;
};

}

#endif
