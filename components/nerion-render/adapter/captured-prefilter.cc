/**
 * @file captured-prefilter.cc
 * @brief Configure the fullscreen programs that filter captured environments.
 */

#include "captured-prefilter.h"
#include "../scene/cube-layout.h"
#include "frame.h"
#include "../postprocess/fullscreen-shader.h"

#if defined(NXR_RENDER_HAS_METAL)
#include "backend/metal/capture-prefilter.h"
#endif
#if defined(NXR_RENDER_HAS_GLES)
#include "backend/gles/capture-prefilter.h"
#endif
#if defined(NXR_RENDER_HAS_VULKAN)
#include "backend/vulkan/capture-prefilter.h"
#endif
#if defined(NXR_RENDER_HAS_D3D12)
#include "backend/d3d12/capture-prefilter.h"
#endif

#include <algorithm>
#include <bit>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Number of radiance bands selected by the split-sum reflection shader.
 */
constexpr int filterLevels = 6;

/**
 * @brief Preserve sub-face highlights when interpolating the first roughness bands.
 */
constexpr int minimumFilterBase = 128;

/**
 * @brief Restrict source sizes to the useful range of the GPU integration.
 * @param capturedFace Interior width of one captured cube face.
 * @return Power-of-two source base between 16 and 256 pixels inclusive.
 */
int SourceBase(int capturedFace) noexcept {
    return int(std::bit_floor(static_cast<unsigned>(std::clamp(capturedFace, 16, 256))));
}

/**
 * @brief Reuse the specialized source pyramid or convolution program across updates.
 * @param convolution Whether to integrate roughness over the prepared source levels.
 * @return Shared programs compiled lazily by the active backend.
 */
const std::shared_ptr<const FullscreenShader>& FilterProgram(bool convolution) {
    const auto make = []([[maybe_unused]] bool filter) {
        ShaderSources sources;
#if defined(NXR_RENDER_HAS_METAL)
        sources.metal_ = MetalCapturePrefilter(filter);
#endif
#if defined(NXR_RENDER_HAS_GLES)
        sources.gles_ = GlesCapturePrefilter(filter);
#endif
#if defined(NXR_RENDER_HAS_VULKAN)
        sources.vulkan_ = VulkanCapturePrefilter(filter);
#endif
#if defined(NXR_RENDER_HAS_D3D12)
        sources.d3d12_ = D3D12CapturePrefilter(filter);
#endif
        return std::make_shared<const FullscreenShader>(std::move(sources));
    };
    static const auto pyramid = make(false);
    static const auto filter  = make(true);
    return convolution ? filter : pyramid;
}

}  // namespace

/**
 * @brief Compute the extent of the six-level runtime lighting atlas.
 * @param capturedFace Interior width of one captured cube face.
 * @return Extent of the linear environment atlas.
 */
PixelSize CapturedEnvironmentSize(int capturedFace) noexcept {
    return CompactCubeAtlasSize(
        std::max(minimumFilterBase, SourceBase(capturedFace)), filterLevels - 1, 8);
}

/**
 * @brief Reserve the source bands down to the rough integration level.
 * @param capturedFace Interior width of one captured cube face.
 * @return Extent of the linear source pyramid.
 */
PixelSize CapturedPyramidSize(int capturedFace) noexcept {
    const int base = SourceBase(capturedFace);
    return StackedCubeAtlasSize(base, std::countr_zero(static_cast<unsigned>(base)) - 3, 16);
}

/**
 * @brief Record the filter over a completed cube capture and write each mip band once.
 * @param frame Capture submission holding all attachment lifetimes.
 * @param source Target containing the raw six-face capture.
 * @param pyramid Reusable working target for the normalized source pyramid.
 * @param destination Staged environment image that the renderer will publish on success.
 * @param capturedFace Interior width of one captured cube face.
 */
void AppendCapturedPrefilter(
    Frame&   frame,
    unsigned source,
    unsigned pyramid,
    unsigned destination,
    int      capturedFace) {
    const int  base   = SourceBase(capturedFace);
    const int  last   = std::countr_zero(static_cast<unsigned>(base)) - 4;
    const auto append = [&](unsigned input, unsigned output, bool convolution) {
        auto       options    = std::make_shared<ShaderOptions>();
        const auto extent     = frame.targets_[output].size_;
        options->program_     = FilterProgram(convolution);
        options->uniforms_[0] = {
            float(extent.width_),
            float(extent.height_),
            float(convolution ? std::max(minimumFilterBase, base) : base),
            float(convolution ? filterLevels : last + 1)};
        options->uniforms_[1] = {float(base), float(last), float(capturedFace), 0};
        frame.passes_.emplace_back(ShaderPass{input, output, std::move(options)});
    };
    append(source, pyramid, false);
    append(pyramid, destination, true);
}

}  // namespace XOS::Nerion::Detail
