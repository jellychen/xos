/**
 * @file transition.h
 * @brief Metal fullscreen crossfade and red-channel wipe.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_TRANSITION_SHADER_H
#define NXR_RENDER_ADAPTER_METAL_TRANSITION_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate the Three.js r187 transition weights in Metal's top-down image coordinates.
 */
inline constexpr auto metalTransition = R"msl(
fragment float4 TransitionFragment(Varying input [[stage_in]],
    texture2d<float> fromImage [[texture(0)]], texture2d<float> toImage [[texture(1)]],
    texture2d<float> maskImage [[texture(2)]], sampler maskSampler [[sampler(0)]],
    constant float4& controls [[buffer(0)]]) {
    if (controls.w != 0.0) {
        uint2 pixel = uint2(input.position.xy);
        bool covered = maskImage.read(pixel).a > 0.0;
        if (controls.w > 1.0) {
            bool oldBit = (fromImage.read(pixel).a > 0.0) != (controls.x > 0.0);
            return float4((covered ? controls.w == 2.0 : oldBit) ? 1.0 : 0.0);
        }
        return covered == (controls.w > 0.0) ? toImage.read(pixel) : fromImage.read(pixel);
    }
    constexpr sampler layerSampler(address::clamp_to_edge, filter::linear);
    float amount = controls.x;
    if (controls.z > 0.0) {
        float red = maskImage.sample(maskSampler, input.uv).r;
        float width = controls.y;
        float cutoff = (1.0 - amount) * (1.0 + 2.0 * width) - width;
        amount = width > 0.0 ? clamp((red - cutoff) / width, 0.0, 1.0) : step(cutoff, red);
    }
    return mix(fromImage.sample(layerSampler, input.uv),
               toImage.sample(layerSampler, input.uv), amount);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
