/**
 * @file trace-guides.h
 * @brief First-hit auxiliary images for Open Image Denoise.
 */

#ifndef NXR_RENDER_TRACER_TRACE_GUIDES_H
#define NXR_RENDER_TRACER_TRACE_GUIDES_H

#include "../core/color.h"

#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Sample-aligned guidance used by an optional final denoising pass.
 */
struct TraceGuides {
    /**
     * @brief Top-down first-hit albedo and world normals. The alpha lane is padding.
     */
    std::vector<Color> albedo_, normal_;
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_GUIDES_H
