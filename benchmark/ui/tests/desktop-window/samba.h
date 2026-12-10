/**
 * @file samba.h
 * @brief Exercises the self-owned window with the Three.js Michelle skeletal animation.
 */

#ifndef XOS_BENCHMARK_UI_DESKTOP_WINDOW_SAMBA_H
#define XOS_BENCHMARK_UI_DESKTOP_WINDOW_SAMBA_H

#include "../../../../components/nerion/platform/shell/window-options.h"

#include <filesystem>

/**
 * @brief Play SambaDance on two successive native windows with fresh renderer resources.
 * @param options Backend and native provider under test.
 * @param model Michelle.glb containing the named clip.
 * @param captures Optional directory for exporting retained poses after timed presentation.
 * @param stills Present only the reference poses and hold each for window-system capture.
 */
void VerifySambaWindow(
    const XOS::Nerion::DesktopWindowOptions& options,
    const std::filesystem::path&             model,
    const std::filesystem::path&             captures,
    bool                                     stills);

#endif
