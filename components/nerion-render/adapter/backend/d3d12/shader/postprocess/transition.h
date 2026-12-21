/**
 * @file transition.h
 * @brief D3D12 fullscreen crossfade, texture wipe and exact geometry coverage.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_TRANSITION_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_TRANSITION_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Match the native Metal transition using the same premultiplied inputs and controls.
 */
inline constexpr char kTransitionShader[] = R"hlsl(
Texture2D destinationImage : register(t1);
Texture2D maskImage : register(t10);

float4 TransitionFragment(Varying input) : SV_Target {
    if (tint.w != 0.0) {
        /*
         * Geometry masks are discrete raster coverage. Load stored texels so an
         * adjacent opaque pixel cannot bleed across a boundary through filtering.
         */
        const int3 pixel = int3(int2(input.position.xy),0);
        const bool covered = maskImage.Load(pixel).a > 0.0;
        if (tint.w > 1.0) {
            const bool oldBit = (image.Load(pixel).a > 0.0) != (tint.x > 0.0);
            const bool newBit = covered ? tint.w == 2.0 : oldBit;
            return (float4)(newBit ? 1.0 : 0.0);
        }
        return covered == (tint.w > 0.0) ? destinationImage.Load(pixel) : image.Load(pixel);
    }

    /*
     * The optional wipe is authored as a red-channel texture. It may use a
     * sampler unlike the clamp-linear reads of the two premultiplied layers.
     */
    float amount = tint.x;
    if (tint.z > 0.0) {
        const float red = maskImage.Sample(materialSampler,input.uv).r;
        const float width = tint.y;
        const float cutoff = (1.0-amount)*(1.0+2.0*width)-width;
        amount = width > 0.0 ? saturate((red-cutoff)/width) : step(cutoff,red);
    }
    return lerp(image.SampleLevel(linearClamp,input.uv,0),
                destinationImage.SampleLevel(linearClamp,input.uv,0),amount);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
