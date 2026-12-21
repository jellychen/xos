/**
 * @file ambient-occlusion.h
 * @brief Adapt shared contact obscurance and unlit guide outputs to GLSL ES.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_AMBIENT_OCCLUSION_SHADER_H
#define NXR_RENDER_ADAPTER_GLES_AMBIENT_OCCLUSION_SHADER_H

#include "ambient-occlusion-kernel.h"
#include "horizon-occlusion-shading.h"
#include "screen-response-kernel.h"

#include <string>
#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Compile the requested AO stage with a top-left logical origin on GLES.
 * @param stage Preprocessor definition selecting the gather, filter or resolve.
 * @return A complete GLSL ES fragment shader.
 */
[[nodiscard]] inline std::string GlesAmbientSource(std::string_view stage) {
    constexpr auto inputs = R"glsl(
precision highp float;
precision highp int;
uniform highp sampler2D obscuranceImage;
uniform highp sampler2D depthImage;
uniform highp sampler2D normalImage;
uniform highp usampler2D responseImage;
uniform mat4 clipToWorld;
uniform vec4 trace;
uniform vec4 resolve;
layout(location=0) out vec4 outputColor;

vec4 AoRead(highp sampler2D image, ivec2 pixel) {
    int lastRow = textureSize(image, 0).y - 1;
    return texelFetch(image, ivec2(pixel.x, lastRow - pixel.y), 0);
}

uvec4 AoReadResponse(ivec2 pixel) {
    int row = textureSize(responseImage, 0).y - 1 - pixel.y;
    return texelFetch(responseImage, ivec2(pixel.x, row), 0);
}

ivec2 AoOutputPixel(ivec2 extent) {
    return ivec2(int(gl_FragCoord.x), extent.y - 1 - int(gl_FragCoord.y));
}
)glsl";
    auto           source =
        std::string{"#version 300 es\n"}.append(stage).append(inputs).append(kGlesScreenResponse);
    if (stage.find("NXR_RENDER_AO_RESOLVE") == std::string_view::npos) {
        source.append(kGlesHorizonOcclusionInputs).append(kGlesHorizonOcclusionShading);
    }
    if (stage.find("NXR_RENDER_AO_FILTER") != std::string_view::npos) {
        source.append(kGlesHorizonOcclusionFilter);
    }
    return source.append(kGlesAmbientOcclusion);
}

/**
 * @brief Preserve an unlit shader's coverage while writing empty ambient guides.
 * @param fragment Existing GLES fragment shader with an explicit color result at location zero.
 * @return Source for the same draw in an opaque AO pass.
 */
[[nodiscard]] inline std::string GlesUnlitGuides(std::string fragment) {
    constexpr std::string_view entry = "void main()";
    fragment.replace(fragment.find(entry), entry.size(), "void DrawUnlit()");
    return fragment.append(R"glsl(
layout(location=1) out vec4 guideNormal;
layout(location=2) out uvec4 guideResponse;
void main() {
    DrawUnlit();
    guideNormal = vec4(0.0);
    guideResponse = uvec4(0u);
}
)glsl");
}

}  // namespace XOS::Nerion::Detail
#endif
