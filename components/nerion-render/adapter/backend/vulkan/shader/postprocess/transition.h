/**
 * @file transition.h
 * @brief Vulkan fullscreen crossfade and red-channel wipe.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_TRANSITION_SHADER_H
#define NXR_RENDER_ADAPTER_VULKAN_TRANSITION_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate the Three.js r187 transition weights in top-down image coordinates.
 */
inline constexpr auto vulkanTransition = R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D fromImage;
layout(set=0,binding=1) uniform sampler2D toImage;
layout(set=0,binding=2) uniform sampler2D maskImage;
layout(push_constant) uniform TransitionControls { vec4 controls; };
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;

void main() {
    if (controls.w != 0.0) {
        ivec2 pixel = ivec2(gl_FragCoord.xy);
        bool covered = texelFetch(maskImage, pixel, 0).a > 0.0;
        if (controls.w > 1.0) {
            bool oldBit = (texelFetch(fromImage, pixel, 0).a > 0.0) != (controls.x > 0.0);
            outputColor = vec4((covered ? controls.w == 2.0 : oldBit) ? 1.0 : 0.0);
            return;
        }
        outputColor = covered == (controls.w > 0.0) ? texelFetch(toImage, pixel, 0)
                                                    : texelFetch(fromImage, pixel, 0);
        return;
    }
    float amount = controls.x;
    if (controls.z > 0.0) {
        float red = texture(maskImage, texcoord).r;
        float width = controls.y;
        float cutoff = (1.0 - amount) * (1.0 + 2.0 * width) - width;
        amount = width > 0.0 ? clamp((red - cutoff) / width, 0.0, 1.0) : step(cutoff, red);
    }
    outputColor = mix(texture(fromImage, texcoord), texture(toImage, texcoord), amount);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
