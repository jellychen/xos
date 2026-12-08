/**
 * @file captured-prefilter.cc
 * @brief Configure the portable fullscreen programs that filter captured environments.
 */

#include "captured-prefilter.h"
#include "../../adapter/backend/gles/shader/capture-prefilter.h"
#include "../../adapter/backend/metal/shader/capture-prefilter.h"
#include "../../adapter/backend/vulkan/shader/capture-prefilter-spirv.h"
#include "../../adapter/capture-prefilter-kernel.h"
#include "../../adapter/frame.h"
#include "../../postprocess/fullscreen-shader.h"

#include <algorithm>
#include <bit>
#include <iterator>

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
 * @brief Determine the packed extent for vertically stacked padded cube bands.
 * @param base Size of the largest face.
 * @param levels Number of levels to include.
 * @param minimum Smallest face sampled by the filter or the runtime lighting shader.
 * @return Atlas width and height in pixels.
 */
PixelSize AtlasExtent(int base, int levels, int minimum) noexcept {
    int height = 0;
    for (int level = 0; level < levels; ++level) {
        height += 2 * (std::max(minimum, base >> level) + 2);
    }
    return {3 * (base + 2), height};
}

/**
 * @brief Reuse the specialized source pyramid or convolution program across updates.
 * @param convolution Whether to integrate roughness over the prepared source levels.
 * @return Shared programs compiled lazily by the active backend.
 */
const std::shared_ptr<const FullscreenShader>& FilterProgram(bool convolution) {
    const auto make = [](const char* specialization, auto& spirv) {
        return std::make_shared<const FullscreenShader>(ShaderSources{
            .gles_   = std::string(capturePrefilterGlslPrelude).append(specialization)
                         .append(capturePrefilterKernel).append(capturePrefilterGlslMain),
            .metal_  = std::string(capturePrefilterMetalPrelude).append(specialization)
                         .append(capturePrefilterKernel).append(capturePrefilterMetalMain),
            .vulkan_ = {std::begin(spirv), std::end(spirv)}
        });
    };
    static const auto pyramid = make("#define NXR_FILTER_ENVIRONMENT 0\n", capturePyramidSpirv);
    static const auto filter  = make("#define NXR_FILTER_ENVIRONMENT 1\n", capturePrefilterSpirv);
    return convolution ? filter : pyramid;
}

}  // namespace

/**
 * @brief Compute the extent of the six-level runtime lighting atlas.
 * @param capturedFace Interior width of one captured cube face.
 * @return Extent of the linear environment atlas.
 */
PixelSize CapturedEnvironmentSize(int capturedFace) noexcept {
    return AtlasExtent(std::max(minimumFilterBase, SourceBase(capturedFace)), filterLevels, 8);
}

/**
 * @brief Reserve the source bands down to the rough integration level.
 * @param capturedFace Interior width of one captured cube face.
 * @return Extent of the linear source pyramid.
 */
PixelSize CapturedPyramidSize(int capturedFace) noexcept {
    const int base = SourceBase(capturedFace);
    return AtlasExtent(base, std::countr_zero(static_cast<unsigned>(base)) - 3, 16);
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
    Frame& frame, unsigned source, unsigned pyramid, unsigned destination, int capturedFace) {
    const int base = SourceBase(capturedFace);
    const int last = std::countr_zero(static_cast<unsigned>(base)) - 4;
    const auto append = [&](unsigned input, unsigned output, bool convolution) {
        auto       options  = std::make_shared<ShaderOptions>();
        const auto extent   = frame.targets_[output].size_;
        options->program_   = FilterProgram(convolution);
        options->uniforms_[0] = {float(extent.width_), float(extent.height_),
                                 float(convolution ? std::max(minimumFilterBase, base) : base),
                                 float(convolution ? filterLevels : last + 1)};
        options->uniforms_[1] = {float(base), float(last), float(capturedFace), 0};
        frame.passes_.emplace_back(ShaderPass{input, output, std::move(options)});
    };
    append(source, pyramid, false);
    append(pyramid, destination, true);
}

}  // namespace XOS::Nerion::Detail
