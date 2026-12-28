/**
 * @file trace-scene-update.h
 * @brief Compare successive frame uploads independently of the traversal hierarchy.
 */

#ifndef NXR_RENDER_TRACER_TRACE_SCENE_UPDATE_H
#define NXR_RENDER_TRACER_TRACE_SCENE_UPDATE_H

#include "trace-storage-write.h"

#include <array>

namespace XOS::Nerion {
struct TraceOptions;

namespace Detail {
struct TraceDeviceScene;

/**
 * @brief Describe changes to a completed device job with identical world triangles.
 * @details Compare byte sequences, including bit-cast shader words. The cache holds its
 * exclusive lease until all uploads and subsequent dispatches finish. No device may
 * retain a borrowed range after returning from the update callback.
 */
struct TraceSceneUpdate {
    /**
     * @brief Old and new shading records, borrowed only during the idle device update.
     */
    const TraceDeviceScene& previous_;
    const TraceDeviceScene& scene_;

    /**
     * @brief Dispatch settings borrowed from the pending frame.
     */
    const TraceOptions& options_;

    /**
     * @brief Independent storage writes relative to the beginning of each binding.
     */
    TraceStorageWrite film_, view_, vertices_, faces_, materials_, lighting_, cdf_;

    /**
     * @brief Changes to immutable bindless image owners, illumination and sky.
     */
    bool images_{}, environment_{}, sky_{};

    /**
     * @brief Rebuild the packed shading buffer if section offsets or atlas records changed.
     */
    bool repack_{};

    /**
     * @brief Discover the exact portions that need uploading for an existing hierarchy.
     * @param previous Scene retained by the last completed submission.
     * @param next Scene being submitted.
     * @param options Resolution, path limits and random seed for the new frame.
     */
    TraceSceneUpdate(
        const TraceDeviceScene& previous,
        const TraceDeviceScene& next,
        const TraceOptions&     options) noexcept;

    /**
     * @brief Determine whether any bound data changed, excluding dispatch constants.
     * @return True for changed bytes, shape or texture identities.
     */
    [[nodiscard]] bool HasUploads() const noexcept;

    /**
     * @brief Translate changed binding ranges to absolute offsets in packed device storage.
     * @pre The layout is unchanged, with repack_ false.
     * @return Up to seven disjoint writes. Empty spans need no copy.
     * @throws std::length_error If the packed storage exceeds the addressable range.
     */
    [[nodiscard]] std::array<TraceStorageWrite, 7> PackedWrites() const;
};

}
}

#endif
