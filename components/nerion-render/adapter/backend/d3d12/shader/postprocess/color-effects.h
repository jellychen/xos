/**
 * @file color-effects.h
 * @brief D3D12 image effects using the same controls and premultiplied color as Metal.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_COLOR_EFFECTS_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_COLOR_EFFECTS_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Sample frame or authored textures in the ordered fullscreen effect stack.
 */
inline constexpr char kColorEffectsShader[] = R"hlsl(
Texture2D overlayImage : register(t1);

/*
 * Effect coordinates are bottom-up, while D3D presents and stores attachments top-down.
 * Flip only at sampling sites so the control axes and signs match the Metal shaders.
 */
float4 SamplePrimary(float2 uv) {
    return image.SampleLevel(linearClamp,float2(uv.x,1.0-uv.y),0);
}

float4 SampleOverlay(float2 uv) {
    return overlayImage.SampleLevel(linearClamp,float2(uv.x,1.0-uv.y),0);
}

float3 NxrStraight(float4 color) {
    return color.a > 0.0 ? color.rgb / color.a : ((float3)(0.0));
}

float NxrColorLuma(float3 rgb) {
    return dot(rgb, float3(0.2126, 0.7152, 0.0722));
}

/*
 * GlitchPass and DigitalGlitch from Three.js r187 (MIT). See three-license.txt.
 */
float4 NxrGlitch(float2 uv, float3 shape, float4 random) {
    /*
     * Sample the displacement grid before either strip rewrites the coordinates.
     */
    float2 lookup = uv * random.y * random.y;
    float3 encoded = overlayImage.Sample(materialSampler, float2(lookup.x, 1.0 - lookup.y)).rgb;
    float displacement = dot(encoded, float3(65536.0, 256.0, 1.0)) * (255.0 / 16777216.0);
    float2 warped = uv;
    const float stripWidth = 0.05;
    if (uv.y < shape.y + stripWidth && uv.y > shape.y - stripWidth * random.y) {
        warped.y = random.z > 0.0 ? 1.0 - (uv.y + shape.z) : shape.z;
    }
    if (uv.x < shape.z + stripWidth && uv.x > shape.z - stripWidth * random.y) {
        warped.x = random.w > 0.0 ? shape.y : 1.0 - (uv.x + shape.y);
    }
    warped += displacement * random.zw * (random.y / 5.0);

    /*
     * Read three independently shifted channels in straight color before repremultiplying.
     */
    float2 offset = shape.x * float2(cos(random.x), sin(random.x));
    float4 center = SamplePrimary(warped);
    float3 color = float3(NxrStraight(SamplePrimary(warped + offset)).r,
        NxrStraight(center).g, NxrStraight(SamplePrimary(warped - offset)).b);

    /*
     * Seed snow from the unwarped bottom-up pixel so chromatic offsets affect only the source.
     */
    uint width, height;
    image.GetDimensions(width,height);
    const uint2 pixel = uint2(floor(uv * float2(width,height)));
    const float hash = NxrPostNoise(pixel,random.y);
    float snow = (200.0 * shape.x) * (0.2 * hash);
    float alpha = clamp(center.a + snow, 0.0, 1.0);
    return float4((color + snow) * alpha, alpha);
}

/*
 * Project the camera-space ray into the uploaded cube while preserving the loader's X convention.
 */
float4 NxrCubeLayer(float2 uv, float3 frustum, float4 rotation) {
    float3 ray = float3((uv * 2.0 - 1.0) * frustum.yz, -1.0);
    float3 twist = 2.0 * cross(rotation.xyz, ray);
    float3 direction = ray + rotation.w * twist + cross(rotation.xyz, twist);
    direction.x = -direction.x;
    float3 axis = abs(direction);
    float2 faceUv;
    int face;
    if (axis.x >= max(axis.y, axis.z)) {
        face = direction.x >= 0.0 ? 0 : 1;
        faceUv = float2(face == 0 ? -direction.z : direction.z, -direction.y) / axis.x;
    } else if (axis.y >= axis.z) {
        face = direction.y >= 0.0 ? 2 : 3;
        faceUv = float2(direction.x, face == 2 ? direction.z : -direction.z) / axis.y;
    } else {
        face = direction.z >= 0.0 ? 4 : 5;
        faceUv = float2(face == 4 ? direction.x : -direction.x, -direction.y) / axis.z;
    }
    /*
     * The one-texel gutters carry the neighboring samples needed for seamless linear filtering.
     */
    uint width, height;
    overlayImage.GetDimensions(width,height);
    float2 extent = float2(width,height);
    float stride = extent.x / 3.0;
    float2 tile = float2(face % 3, face / 3) * stride;
    float2 atlasUv = (tile + 1.0 + (faceUv * 0.5 + 0.5) * (stride - 2.0)) / extent;
    float4 color = overlayImage.Sample(materialSampler, atlasUv);
    color.a *= frustum.x;
    color.rgb *= color.a;
    return color;
}

float4 NxrColorEffect(float2 uv, float4 imageInfo, float4 controls) {
    int mode = int(imageInfo.x);
    if (mode == 27) {
        float4 layer = NxrCubeLayer(uv, imageInfo.yzw, controls);
        return imageInfo.y == 1.0 ? layer : layer + SamplePrimary(uv) * (1.0 - layer.a);
    }
    if (mode == 26) {
        return NxrGlitch(uv, imageInfo.yzw, controls);
    }
    float2 extent = imageInfo.yz;
    float2 texel = 1.0 / extent;
    if (mode == 8) {
        float2 cell = floor(uv * extent / controls.x);
        return SamplePrimary((cell + 0.5) * controls.x * texel);
    }
    if (mode == 38) {
        /*
         * SSR blur stores straight radiance. Weight each tap by hit coverage while
         * filtering so unoccupied pixels do not darken the reflection.
         */
        const float2 x = float2(texel.x, 0.0);
        const float2 y = float2(0.0, texel.y);
        const float4 center = SamplePrimary(uv);
        const float4 left = SamplePrimary(uv - x);
        const float4 right = SamplePrimary(uv + x);
        const float4 bottom = SamplePrimary(uv - y);
        const float4 top = SamplePrimary(uv + y);
        const float alpha = (center.a + left.a + right.a + bottom.a + top.a) * 0.2;
        const float3 color = (center.rgb * center.a + left.rgb * left.a + right.rgb * right.a +
            bottom.rgb * bottom.a + top.rgb * top.a) * 0.2;
        return alpha > 0.0 ? float4(color / alpha, alpha) : 0.0;
    }
    if (mode == 39) {
        /*
         * Nearest lookup preserves hit coverage when the trace ran at reduced resolution.
         * Convert to premultiplied color once, just before View composition.
         */
        uint width, height;
        overlayImage.GetDimensions(width, height);
        const int2 size = int2(width, height);
        const int2 pixel = clamp(int2(uv * float2(size)), 0, size - 1);
        float4 layer = overlayImage.Load(int3(pixel.x, size.y - 1 - pixel.y, 0));
        layer.rgb *= layer.a;
        return controls.x > 0.0 ? layer : layer + SamplePrimary(uv) * (1.0 - layer.a);
    }
    if (mode == 36) {
        /* SAO and GTAO modulate radiance only. Preserve the original View coverage. */
        float4 color = SamplePrimary(uv);
        color.rgb *= lerp(1.0, SampleOverlay(uv).r, controls.x);
        return color;
    }
    if (mode == 34) {
        float mask = SampleOverlay(uv).r;
        if (controls.y != 1.0) {
            /*
             * Three bilinear taps per axis reproduce the five-texel average. The middle
             * tap has one contributor and each outer tap has two.
             */
            mask = 0.0;
            [unroll]
            for (int y = -1; y <= 1; ++y) {
                [unroll]
                for (int x = -1; x <= 1; ++x) {
                    const float weight = (x == 0 ? 1.0 : 2.0) * (y == 0 ? 1.0 : 2.0);
                    mask += weight * SampleOverlay(uv + float2(x, y) * (1.5 * texel)).r;
                }
            }
            mask *= 1.0 / 25.0;
        }
        const float visibility = saturate(1.0 - mask * controls.x);
        const float4 original = SamplePrimary(uv);
        return controls.y == 0.0 ? float4(original.rgb * visibility, original.a)
                                 : float4(visibility, visibility, visibility, 1.0);
    }
    if (mode == 25 || mode == 32) {
        /*
         * Saved targets use the same linear sampler as other native attachments.
         */
        float4 layer = mode == 32 ? SampleOverlay(uv)
            : overlayImage.Sample(materialSampler, float2(uv.x, 1.0 - uv.y));
        layer.rgb *= controls.y == 0.0 ? layer.a : 1.0;
        layer *= controls.x;
        return controls.x == 1.0 ? layer : layer + SamplePrimary(uv) * (1.0 - layer.a);
    }
    float4 base = SamplePrimary(uv);
    if (mode == 18) {
        float4 halo = SampleOverlay(uv);
        /*
         * Preserve coverage when the additive reference is used on a transparent View.
         */
        return float4(base.rgb + halo.rgb, min(1.0, base.a + halo.a));
    }
    if (mode == 19) {
        /*
         * Extract high radiance after the initial half-resolution bilinear lookup.
         */
        return base * smoothstep(0.0, 0.01, NxrColorLuma(base.rgb) - controls.x);
    }
    if (mode == 20) {
        int taps = int(abs(controls.x));
        float2 sampleStep = controls.x > 0.0 ? float2(controls.y, 0.0) : float2(0.0, controls.y);
        float weight = controls.z * controls.w;
        float growth = controls.w * controls.w;
        float ratio = controls.w * growth;
        float3 sum = base.rgb * controls.z;
        /*
         * Match the reference's unnormalized Gaussian and merge adjacent weighted samples.
         */
        for (int i = 1; i < taps; i += 2) {
            float next = i + 1 < taps ? weight * ratio : 0.0;
            float pairWeight = weight + next;
            float2 offset = sampleStep * (float(i) + next / pairWeight);
            sum += (SamplePrimary(uv + offset).rgb +
                    SamplePrimary(uv - offset).rgb) * pairWeight;
            ratio *= growth;
            weight = next * ratio;
            ratio *= growth;
        }
        return float4(sum, 1.0);
    }
    if (mode == 16) {
        if (controls.x == 0.0) {
            return base;
        }
        /*
         * Threshold and damp each channel, including the retained premultiplied coverage.
         */
        float4 history = SampleOverlay(uv);
        float4 keep = max(sign(history - 0.1), ((float4)(0.0)));
        return max(base, history * (controls.x * keep));
    }
    if (mode == 12) {
        if (controls.x == 0.0) {
            return base;
        }
        float4 glow = SampleOverlay(uv) * controls.x;
        /*
         * The reference combine pass uses source-alpha additive RGB blending.
         */
        return float4(base.rgb + glow.rgb * glow.a, min(1.0, base.a + glow.a));
    }
    if (mode == 13) {
        /*
         * Multiply successive Gaussian weights rather than evaluating exp for each tap.
         */
        int radius = int(min(12.0, ceil(3.0 * controls.z)));
        float decay = exp(-0.5 / max(1e-8, controls.z * controls.z));
        float factor = decay * decay;
        float weight = decay;
        float ratio = decay * factor;
        float total = 1.0;
        float4 sum = base;
        for (int i = 1; i <= radius; ++i) {
            float2 offset = controls.xy * float(i);
            sum += weight * (SamplePrimary(uv - offset) + SamplePrimary(uv + offset));
            total += 2.0 * weight;
            weight *= ratio;
            ratio *= factor;
        }
        return sum / total;
    }
    if (mode == 11) {
        float2 sampleStep = controls.xy * texel;
        return base * 0.1633
            + (SamplePrimary(uv + sampleStep) + SamplePrimary(uv - sampleStep)) * 0.1531
            + (SamplePrimary(uv + sampleStep * 2.0) + SamplePrimary(uv - sampleStep * 2.0)) * 0.12245
            + (SamplePrimary(uv + sampleStep * 3.0) + SamplePrimary(uv - sampleStep * 3.0)) * 0.0918
            + (SamplePrimary(uv + sampleStep * 4.0) + SamplePrimary(uv - sampleStep * 4.0)) * 0.051;
    }
    float3 color = NxrStraight(base);
    if (mode == 1) {
        float2 d = (uv - 0.5) * controls.x;
        color = lerp(color, ((float3)(1.0 - controls.y)), dot(d, d));
    } else if (mode == 2) {
        float amount = controls.x;
        float3 tint = float3(
            dot(color, float3(0.393, 0.769, 0.189)),
            dot(color, float3(0.349, 0.686, 0.168)),
            dot(color, float3(0.272, 0.534, 0.131)));
        color = min(((float3)(1.0)), lerp(color, tint, amount));
    } else if (mode == 3) {
        float2 delta = controls.x * float2(cos(controls.y), sin(controls.y));
        color.r = NxrStraight(SamplePrimary(uv + delta)).r;
        color.b = NxrStraight(SamplePrimary(uv - delta)).b;
    } else if (mode == 4) {
        color = ((float3)(NxrColorLuma(color)));
    } else if (mode == 5) {
        float scale = controls.y > 0.0
            ? 1.0 / max(1e-5, 1.0 - controls.y) : 1.0 + controls.y;
        color = (color + controls.x - 0.5) * scale + 0.5;
    } else if (mode == 6) {
        float angle = controls.x * 3.14159265;
        float s = sin(angle) * 1.7320508, c = cos(angle);
        float3 w = (float3(2.0 * c, -s - c, s - c) + 1.0) / 3.0;
        color = float3(dot(color, w.xyz), dot(color, w.zxy), dot(color, w.yzx));
        float mean = (color.r + color.g + color.b) / 3.0;
        float strength = controls.y > 0.0
            ? 1.0 / max(0.001, 1.001 - controls.y) : 1.0 + controls.y;
        color = lerp(((float3)(mean)), color, strength);
    } else if (mode == 7) {
        float s = sin(controls.y), c = cos(controls.y);
        float2 p = uv * extent - 0.5;
        float2 grid = float2(c * p.x - s * p.y, s * p.x + c * p.y) * controls.x;
        float mean = (color.r + color.g + color.b) / 3.0;
        color = ((float3)(10.0 * mean - 5.0 + 4.0 * sin(grid.x) * sin(grid.y)));
    } else if (mode == 9) {
        float2 dx = float2(texel.x, 0.0), dy = float2(0.0, texel.y);
        float nw = NxrColorLuma(SamplePrimary(uv - dx + dy).rgb);
        float n  = NxrColorLuma(SamplePrimary(uv + dy).rgb);
        float ne = NxrColorLuma(SamplePrimary(uv + dx + dy).rgb);
        float w  = NxrColorLuma(SamplePrimary(uv - dx).rgb);
        float e  = NxrColorLuma(SamplePrimary(uv + dx).rgb);
        float sw = NxrColorLuma(SamplePrimary(uv - dx - dy).rgb);
        float s  = NxrColorLuma(SamplePrimary(uv - dy).rgb);
        float se = NxrColorLuma(SamplePrimary(uv + dx - dy).rgb);
        float2 gradient = float2(ne + se - nw - sw + 2.0 * (e - w),
                                       nw + ne - sw - se + 2.0 * (n - s));
        color = ((float3)(length(gradient) * controls.x));
    } else if (mode == 10) {
        color = controls.rgb * NxrColorLuma(color);
    } else if (mode == 14) {
        /*
         * The reference grain brightens the existing signal, so black and coverage stay intact.
         */
        const uint2 pixel = uint2(floor(uv * extent));
        const float noise = NxrPostNoise(pixel,controls.z);
        color *= 1.0 + controls.x * clamp(0.1 + noise, 0.0, 1.0);
        if (controls.y != 0.0) {
            color = ((float3)(NxrColorLuma(color)));
        }
    }
    return float4(color * base.a, base.a);
}

float4 ColorEffectsFragment(Varying input) : SV_Target {
    return NxrColorEffect(float2(input.uv.x,1.0-input.uv.y),tint,coverage);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
