/**
 * @file fiber-gallery.h
 * @brief Export a velvet or groomed strand study for a paired Cycles render.
 */

#ifndef NXR_RENDER_BENCHMARK_FIBER_GALLERY_H
#define NXR_RENDER_BENCHMARK_FIBER_GALLERY_H

#include "../../components/nerion-render/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Capture the original shader graph, geometry and untonemapped path samples.
 * @param directory Destination for the reference packet and floating-point image.
 * @param device Required path backend, with no CPU fallback.
 * @param hair Select tapered mesh strands instead of the folded velvet study.
 * @param samples Paths per pixel in both renderers.
 * @throws std::exception On invalid samples, unavailable devices or incomplete files.
 */
void WriteFiberGallery(
    const std::filesystem::path& directory,
    TraceBackend                 device,
    bool                         hair,
    unsigned                     samples);

}

#endif
