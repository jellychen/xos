/**
 * @file isolated-options.h
 * @brief Optional device settings. Defaults are sufficient for a native Metal host.
 */

#ifndef NXR_ISOLATED_OPTIONS_H
#define NXR_ISOLATED_OPTIONS_H

#include "adapter/backend/backend.h"
#include "adapter/backend/gles/gles-binding.h"
#include "host-graphics.h"

#include <cstddef>
#include <filesystem>

namespace XOS::Nerion {

/**
 * @brief Optional device settings. Defaults are sufficient for a native Metal host.
 */
struct IsolatedOptions {
    /**
     * @brief Device implementation to select.
     */
    Backend backend_{Backend::AUTOMATIC};

    /**
     * @brief Optional directory for matching ANGLE runtime libraries.
     */
    std::filesystem::path angle_library_directory_;

    /**
     * @brief Entry-point binding mode for the GLES backend.
     */
    GlesBinding gles_binding_{GlesBinding::AUTOMATIC};

    /**
     * @brief Start with a transparent clear color. Presentation requires an alpha-capable host
     * surface.
     */
    bool transparent_background_{};

    /**
     * @brief Enable asynchronous GPU frame durations on backends that expose timestamps.
     */
    bool enable_gpu_timing_{};

    /**
     * @brief Maximum number of compiled forward material variants cached per device.
     * @details A frame can use more variants while recording. The backend trims the cache after
     * recording or submitting the frame. Zero disables reuse across frames. In-flight commands
     * retain the pipelines they still need. D3D12 applies the same capacity independently to
     * its authored fullscreen program cache.
     */
    std::size_t forward_pipeline_cache_capacity_{128};

    /**
     * @brief Optional host-owned graphics stream for GPU texture rendering.
     */
    HostGraphics host_;

    /** Require this ANGLE platform. Automatic preserves the platform fallback order. */
    AngleBackend angle_backend_{AngleBackend::AUTOMATIC};
};

}  // namespace XOS::Nerion
#endif
