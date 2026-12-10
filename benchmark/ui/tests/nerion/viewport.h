/**
 * @file viewport.h
 * @brief Shared UI and pixel assertions for each real GPU submission stream.
 */

#ifndef XOS_UI_TEST_NERION_VIEWPORT_H
#define XOS_UI_TEST_NERION_VIEWPORT_H

#include <filesystem>

class SkSurface;

/**
 * @brief Exercise retained rendering, sibling blending, resize and delayed picture playback.
 */
void VerifyViewport(SkSurface& surface);

/**
 * @brief Verify sampled motion and repeatability after host GPU composition.
 * @param surface Native UI surface on the test device.
 * @param model Optional Michelle GLB path.
 */
void VerifySambaViewport(SkSurface& surface, const std::filesystem::path& model);

#endif
