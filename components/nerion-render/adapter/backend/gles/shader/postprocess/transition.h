/**
 * @file transition.h
 * @brief GLES fullscreen crossfade and red-channel wipe.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_TRANSITION_SHADER_H
#define NXR_RENDER_ADAPTER_GLES_TRANSITION_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate the Three.js r187 transition curve over two premultiplied View images.
 */
inline constexpr auto glesTransition = R"glsl(#version 300 es
precision highp float;
uniform highp sampler2D fromImage;
uniform highp sampler2D toImage;
uniform highp sampler2D maskImage;
uniform vec4 controls;
in vec2 texcoord;
out vec4 outputColor;

void main() {
    if (controls.w != 0.0) {
        // Native coverage and both colors share the framebuffer's pixel origin.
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
        // Imported mask rows are top-down, while GLES framebuffer UVs are bottom-up.
        float red = texture(maskImage, vec2(texcoord.x, 1.0 - texcoord.y)).r;
        float width = controls.y;
        float cutoff = (1.0 - amount) * (1.0 + 2.0 * width) - width;
        amount = width > 0.0 ? clamp((red - cutoff) / width, 0.0, 1.0) : step(cutoff, red);
    }
    outputColor = mix(texture(fromImage, texcoord), texture(toImage, texcoord), amount);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
