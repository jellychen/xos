/**
 * @file texture-gallery.h
 * @brief Export a ten-material sphere gallery for independent Blender comparisons.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_TEXTURE_GALLERY_H
#define NXR_BENCHMARK_NERION_RENDER_TEXTURE_GALLERY_H

#include "../../components/nerion-render/adapter/backend/backend.h"
#include "../../components/nerion-render/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Render the same textured spheres and retain their source graphs for Blender.
 * @param directory Destination for scene.json, scene.bin and the native linear RGBA image.
 * @param backend Required raster device, automatic for path tracing or Dawn.
 * @param trace Requested integrator device for a path capture.
 * @param dawn Use native WebGPU instead of the platform raster device.
 * @param angle Optional directory of the GLES implementation.
 * @param samples Paths per pixel for the reference and native path renders, ignored for raster.
 * @param roughness Drive the diffuse width with a channel from each panel's own texture graph.
 * @throws std::exception On invalid input, device failure, incomplete output or failed export.
 */
void WriteTextureGallery(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    unsigned                     samples   = 12,
    bool                         roughness = false);

}

#endif
