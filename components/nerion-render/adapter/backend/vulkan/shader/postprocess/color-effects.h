/**
 * @file color-effects.h
 * @brief Vulkan color effects and separable Bloom over premultiplied attachments.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_COLOR_EFFECTS_H
#define NXR_RENDER_ADAPTER_VULKAN_COLOR_EFFECTS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Fragment program for ordered color passes and Bloom, with native image bindings.
 */
inline constexpr auto vulkanColorEffects = R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D image;
layout(set=0,binding=1) uniform sampler2D overlayImage;
layout(push_constant) uniform ColorEffects { vec4 imageInfo; vec4 controls; };
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;

// Vulkan attachments are top-down. Evaluate the pass in logical bottom-up coordinates.
vec4 SampleEffectImage(sampler2D source, vec2 uv) {
    return texture(source, vec2(uv.x, 1.0 - uv.y));
}

vec3 NxrStraight(vec4 color) {
    return color.a > 0.0 ? color.rgb / color.a : vec3(0.0);
}

float NxrColorLuma(vec3 rgb) {
    return dot(rgb, vec3(0.2126, 0.7152, 0.0722));
}

float SmaaDelta(vec4 first, vec4 second) {
    vec4 difference = abs(first - second);
    // Include coverage so black geometry on a transparent View still contributes an edge.
    return max(max(difference.r, difference.g), max(difference.b, difference.a));
}

vec4 SmaaEdges(vec2 uv, vec2 pixelStep, vec4 base) {
    vec2 x = vec2(pixelStep.x, 0.0);
    vec2 y = vec2(0.0, pixelStep.y);
    vec2 first = vec2(SmaaDelta(base, SampleEffectImage(image, uv - x)),
                       SmaaDelta(base, SampleEffectImage(image, uv + y)));
    vec2 edges = step(vec2(0.1), first);
    if (edges.x + edges.y == 0.0) {
        return vec4(0.0);
    }
    // Suppress weak local transitions next to a stronger silhouette.
    float contrast = max(first.x, first.y);
    contrast = max(contrast, SmaaDelta(base, SampleEffectImage(image, uv + x)));
    contrast = max(contrast, SmaaDelta(base, SampleEffectImage(image, uv - y)));
    contrast = max(contrast, SmaaDelta(base, SampleEffectImage(image, uv - 2.0 * x)));
    contrast = max(contrast, SmaaDelta(base, SampleEffectImage(image, uv + 2.0 * y)));
    return vec4(edges * step(vec2(contrast * 0.5), first), 0.0, 0.0);
}

vec4 SmaaBlend(vec2 uv, vec2 pixelStep, vec4 base) {
    vec4 areas = SampleEffectImage(overlayImage, uv);
    float below = SampleEffectImage(overlayImage, uv - vec2(0.0, pixelStep.y)).g;
    float right = SampleEffectImage(overlayImage, uv + vec2(pixelStep.x, 0.0)).a;
    if (areas.r + areas.b + below + right < 1e-5) {
        return base;
    }
    float x = right > areas.b ? right : -areas.b;
    float y = below > areas.r ? -below : areas.r;
    // A tie follows the vertical edge, as in the reference neighborhood resolve.
    vec2 direction = abs(x) > abs(y) ? vec2(sign(x), 0.0) : vec2(0.0, sign(y));
    vec4 neighbor = SampleEffectImage(image, uv + direction * pixelStep);
    float weight = max(abs(x), abs(y));
    float coverage = mix(base.a, neighbor.a, weight);
    // The reference mixes power-law RGB. Reapply coverage around that transform so a
    // transparent View can retain properly premultiplied silhouette colors.
    vec3 a = pow(max(base.rgb / max(base.a, 1e-8), vec3(0.0)), vec3(2.2)) * base.a;
    vec3 b = pow(max(neighbor.rgb / max(neighbor.a, 1e-8), vec3(0.0)), vec3(2.2)) * neighbor.a;
    vec3 mixed = mix(a, b, weight) / max(coverage, 1e-8);
    return vec4(pow(max(mixed, vec3(0.0)), vec3(1.0 / 2.2)) * coverage, coverage);
}

// GlitchPass and DigitalGlitch from Three.js r187 (MIT). See three-license.txt.
vec4 NxrGlitch(vec2 uv, vec3 shape, vec4 random) {
    // Sample the displacement grid before either strip rewrites the coordinates.
    vec2 lookup = uv * random.y * random.y;
    vec3 encoded = SampleEffectImage(overlayImage, lookup).rgb;
    float displacement = dot(encoded, vec3(65536.0, 256.0, 1.0)) * (255.0 / 16777216.0);
    vec2 warped = uv;
    const float stripWidth = 0.05;
    if (uv.y < shape.y + stripWidth && uv.y > shape.y - stripWidth * random.y) {
        warped.y = random.z > 0.0 ? 1.0 - (uv.y + shape.z) : shape.z;
    }
    if (uv.x < shape.z + stripWidth && uv.x > shape.z - stripWidth * random.y) {
        warped.x = random.w > 0.0 ? shape.y : 1.0 - (uv.x + shape.y);
    }
    warped += displacement * random.zw * (random.y / 5.0);

    // Read three independently shifted channels in straight color before repremultiplying.
    vec2 offset = shape.x * vec2(cos(random.x), sin(random.x));
    vec4 center = SampleEffectImage(image, warped);
    vec3 color = vec3(NxrStraight(SampleEffectImage(image, warped + offset)).r,
        NxrStraight(center).g, NxrStraight(SampleEffectImage(image, warped - offset)).b);

    // The reference hashes the unwarped pixel center using logical bottom-up coordinates.
    vec2 cells = 2.0 * floor(uv * vec2(textureSize(image, 0))) + 1.0;
    vec2 noisePosition = vec2(cells.x * random.y, cells.y * random.y * 50.0);
    float hash = fract(sin(dot(noisePosition, vec2(12.9898, 78.233))) * 43758.5453);
    float snow = (200.0 * shape.x) * (0.2 * hash);
    float alpha = clamp(center.a + snow, 0.0, 1.0);
    return vec4((color + snow) * alpha, alpha);
}

// Project the camera-space ray into the uploaded cube while preserving the loader's X convention.
vec4 NxrCubeLayer(vec2 uv, vec3 frustum, vec4 rotation) {
    vec3 ray = vec3((uv * 2.0 - 1.0) * frustum.yz, -1.0);
    vec3 twist = 2.0 * cross(rotation.xyz, ray);
    vec3 direction = ray + rotation.w * twist + cross(rotation.xyz, twist);
    direction.x = -direction.x;
    vec3 axis = abs(direction);
    vec2 faceUv;
    int face;
    if (axis.x >= max(axis.y, axis.z)) {
        face = direction.x >= 0.0 ? 0 : 1;
        faceUv = vec2(face == 0 ? -direction.z : direction.z, -direction.y) / axis.x;
    } else if (axis.y >= axis.z) {
        face = direction.y >= 0.0 ? 2 : 3;
        faceUv = vec2(direction.x, face == 2 ? direction.z : -direction.z) / axis.y;
    } else {
        face = direction.z >= 0.0 ? 4 : 5;
        faceUv = vec2(face == 4 ? direction.x : -direction.x, -direction.y) / axis.z;
    }
    // The one-texel gutters carry the neighboring samples needed for seamless linear filtering.
    vec2 extent = vec2(textureSize(overlayImage, 0));
    float stride = extent.x / 3.0;
    vec2 tile = vec2(face % 3, face / 3) * stride;
    vec2 atlasUv = (tile + 1.0 + (faceUv * 0.5 + 0.5) * (stride - 2.0)) / extent;
    vec4 color = texture(overlayImage, atlasUv);
    color.a *= frustum.x;
    color.rgb *= color.a;
    return color;
}

vec4 NxrColorEffect(vec2 uv, vec4 imageInfo, vec4 controls) {
    int mode = int(imageInfo.x);
    if (mode == 27) {
        vec4 layer = NxrCubeLayer(uv, imageInfo.yzw, controls);
        return imageInfo.y == 1.0 ? layer : layer + SampleEffectImage(image, uv) * (1.0 - layer.a);
    }
    if (mode == 26) {
        return NxrGlitch(uv, imageInfo.yzw, controls);
    }
    vec2 extent = imageInfo.yz;
    vec2 texel = 1.0 / extent;
    if (mode == 8) {
        vec2 cell = floor(uv * extent / controls.x);
        return SampleEffectImage(image, (cell + 0.5) * controls.x * texel);
    }
    if (mode == 38) {
        // Average the five opacity-weighted taps and store the filtered layer in straight alpha.
        vec2 x = vec2(texel.x, 0.0);
        vec2 y = vec2(0.0, texel.y);
        vec4 center = SampleEffectImage(image, uv);
        vec4 left = SampleEffectImage(image, uv - x);
        vec4 right = SampleEffectImage(image, uv + x);
        vec4 bottom = SampleEffectImage(image, uv - y);
        vec4 top = SampleEffectImage(image, uv + y);
        float alpha = (center.a + left.a + right.a + bottom.a + top.a) * 0.2;
        vec3 color = (center.rgb * center.a + left.rgb * left.a + right.rgb * right.a +
            bottom.rgb * bottom.a + top.rgb * top.a) * 0.2;
        return alpha > 0.0 ? vec4(color / alpha, alpha) : vec4(0.0);
    }
    if (mode == 39) {
        // Nearest sampling keeps the low-resolution reflection's edge coverage at resolve.
        ivec2 overlayExtent = textureSize(overlayImage, 0);
        ivec2 pixel = clamp(ivec2(uv * vec2(overlayExtent)), ivec2(0), overlayExtent - 1);
        vec4 layer = texelFetch(overlayImage, ivec2(pixel.x, overlayExtent.y - 1 - pixel.y), 0);
        layer.rgb *= layer.a;
        return controls.x > 0.0 ? layer : layer + SampleEffectImage(image, uv) * (1.0 - layer.a);
    }
    if (mode == 36) {
        vec4 color = SampleEffectImage(image, uv);
        color.rgb *= mix(1.0, SampleEffectImage(overlayImage, uv).r, controls.x);
        return color;
    }
    if (mode == 34) {
        float mask = SampleEffectImage(overlayImage, uv).r;
        if (controls.y != 1.0) {
            // Merge adjacent taps in the reference five-by-five box with bilinear reads.
            mask = 0.0;
            for (int y = -1; y <= 1; ++y) {
                for (int x = -1; x <= 1; ++x) {
                    float weight = (x == 0 ? 1.0 : 2.0) * (y == 0 ? 1.0 : 2.0);
                    vec2 offset = vec2(x, y) * (1.5 * texel);
                    mask += weight * SampleEffectImage(overlayImage, uv + offset).r;
                }
            }
            mask *= 1.0 / 25.0;
        }
        float visibility = clamp(1.0 - mask * controls.x, 0.0, 1.0);
        vec4 original = SampleEffectImage(image, uv);
        return controls.y == 0.0 ? vec4(original.rgb * visibility, original.a)
                                 : vec4(visibility, visibility, visibility, 1.0);
    }
    if (mode == 25 || mode == 32) {
        // The imported image and the attachment both store rows in top-down order.
        vec4 layer = SampleEffectImage(overlayImage, uv);
        layer.rgb *= controls.y == 0.0 ? layer.a : 1.0;
        layer *= controls.x;
        return controls.x == 1.0 ? layer : layer + SampleEffectImage(image, uv) * (1.0 - layer.a);
    }
    vec4 base = SampleEffectImage(image, uv);
    if (mode == 21) {
        return SmaaBlend(uv, texel, base);
    }
    if (mode == 22) {
        return SmaaEdges(uv, texel, base);
    }
    if (mode == 18) {
        vec4 halo = SampleEffectImage(overlayImage, uv);
        // Preserve coverage when the additive reference is used on a transparent View.
        return vec4(base.rgb + halo.rgb, min(1.0, base.a + halo.a));
    }
    if (mode == 19) {
        // Extract high radiance after the initial half-resolution bilinear lookup.
        return base * smoothstep(0.0, 0.01, NxrColorLuma(base.rgb) - controls.x);
    }
    if (mode == 20) {
        int taps = int(abs(controls.x));
        vec2 step = controls.x > 0.0 ? vec2(controls.y, 0.0) : vec2(0.0, controls.y);
        float weight = controls.z * controls.w;
        float growth = controls.w * controls.w;
        float ratio = controls.w * growth;
        vec3 sum = base.rgb * controls.z;
        // Match the reference's unnormalized Gaussian and merge adjacent weighted samples.
        for (int i = 1; i < taps; i += 2) {
            float next = i + 1 < taps ? weight * ratio : 0.0;
            float pairWeight = weight + next;
            vec2 offset = step * (float(i) + next / pairWeight);
            sum += (SampleEffectImage(image, uv + offset).rgb +
                    SampleEffectImage(image, uv - offset).rgb) * pairWeight;
            ratio *= growth;
            weight = next * ratio;
            ratio *= growth;
        }
        return vec4(sum, 1.0);
    }
    if (mode == 16) {
        if (controls.x == 0.0) {
            return base;
        }
        // Threshold and damp each channel, including the retained premultiplied coverage.
        vec4 history = SampleEffectImage(overlayImage, uv);
        vec4 keep = max(sign(history - 0.1), 0.0);
        return max(base, history * (controls.x * keep));
    }
    if (mode == 12) {
        if (controls.x == 0.0) {
            return base;
        }
        vec4 glow = SampleEffectImage(overlayImage, uv) * controls.x;
        // The reference combine pass uses source-alpha additive RGB blending.
        return vec4(base.rgb + glow.rgb * glow.a, min(1.0, base.a + glow.a));
    }
    if (mode == 13) {
        // Multiply successive Gaussian weights rather than evaluating exp for each tap.
        int radius = int(min(12.0, ceil(3.0 * controls.z)));
        float decay = exp(-0.5 / max(1e-8, controls.z * controls.z));
        float factor = decay * decay;
        float weight = decay;
        float ratio = decay * factor;
        float total = 1.0;
        vec4 sum = base;
        for (int i = 1; i <= radius; ++i) {
            vec2 offset = controls.xy * float(i);
            sum += weight * (SampleEffectImage(image, uv - offset) + SampleEffectImage(image, uv + offset));
            total += 2.0 * weight;
            weight *= ratio;
            ratio *= factor;
        }
        return sum / total;
    }
    if (mode == 11) {
        vec2 step = controls.xy * texel;
        return base * 0.1633
            + (SampleEffectImage(image, uv + step) + SampleEffectImage(image, uv - step)) * 0.1531
            + (SampleEffectImage(image, uv + step * 2.0) + SampleEffectImage(image, uv - step * 2.0)) * 0.12245
            + (SampleEffectImage(image, uv + step * 3.0) + SampleEffectImage(image, uv - step * 3.0)) * 0.0918
            + (SampleEffectImage(image, uv + step * 4.0) + SampleEffectImage(image, uv - step * 4.0)) * 0.051;
    }
    vec3 color = NxrStraight(base);
    if (mode == 1) {
        vec2 d = (uv - 0.5) * controls.x;
        color = mix(color, vec3(1.0 - controls.y), dot(d, d));
    } else if (mode == 2) {
        float amount = controls.x;
        vec3 tint = vec3(
            dot(color, vec3(0.393, 0.769, 0.189)),
            dot(color, vec3(0.349, 0.686, 0.168)),
            dot(color, vec3(0.272, 0.534, 0.131)));
        color = min(vec3(1.0), mix(color, tint, amount));
    } else if (mode == 3) {
        vec2 delta = controls.x * vec2(cos(controls.y), sin(controls.y));
        color.r = NxrStraight(SampleEffectImage(image, uv + delta)).r;
        color.b = NxrStraight(SampleEffectImage(image, uv - delta)).b;
    } else if (mode == 4) {
        color = vec3(NxrColorLuma(color));
    } else if (mode == 5) {
        float scale = controls.y > 0.0
            ? 1.0 / max(1e-5, 1.0 - controls.y) : 1.0 + controls.y;
        color = (color + controls.x - 0.5) * scale + 0.5;
    } else if (mode == 6) {
        float angle = controls.x * 3.14159265;
        float s = sin(angle) * 1.7320508, c = cos(angle);
        vec3 w = (vec3(2.0 * c, -s - c, s - c) + 1.0) / 3.0;
        color = vec3(dot(color, w.xyz), dot(color, w.zxy), dot(color, w.yzx));
        float mean = (color.r + color.g + color.b) / 3.0;
        float strength = controls.y > 0.0
            ? 1.0 / max(0.001, 1.001 - controls.y) : 1.0 + controls.y;
        color = mix(vec3(mean), color, strength);
    } else if (mode == 7) {
        float s = sin(controls.y), c = cos(controls.y);
        vec2 p = uv * extent - 0.5;
        vec2 grid = vec2(c * p.x - s * p.y, s * p.x + c * p.y) * controls.x;
        float mean = (color.r + color.g + color.b) / 3.0;
        color = vec3(10.0 * mean - 5.0 + 4.0 * sin(grid.x) * sin(grid.y));
    } else if (mode == 9) {
        vec2 dx = vec2(texel.x, 0.0), dy = vec2(0.0, texel.y);
        float nw = NxrColorLuma(SampleEffectImage(image, uv - dx + dy).rgb);
        float n  = NxrColorLuma(SampleEffectImage(image, uv + dy).rgb);
        float ne = NxrColorLuma(SampleEffectImage(image, uv + dx + dy).rgb);
        float w  = NxrColorLuma(SampleEffectImage(image, uv - dx).rgb);
        float e  = NxrColorLuma(SampleEffectImage(image, uv + dx).rgb);
        float sw = NxrColorLuma(SampleEffectImage(image, uv - dx - dy).rgb);
        float s  = NxrColorLuma(SampleEffectImage(image, uv - dy).rgb);
        float se = NxrColorLuma(SampleEffectImage(image, uv + dx - dy).rgb);
        vec2 gradient = vec2(ne + se - nw - sw + 2.0 * (e - w),
                                       nw + ne - sw - se + 2.0 * (n - s));
        color = vec3(length(gradient) * controls.x);
    } else if (mode == 10) {
        color = controls.rgb * NxrColorLuma(color);
    } else if (mode == 14) {
        // The reference grain brightens the existing signal, so black and coverage stay intact.
        const float pi = 3.14159265;
        float seed = dot(fract(uv + controls.z), vec2(12.9898, 78.233));
        float noise = fract(sin(seed - floor(seed / pi) * pi) * 43758.5453);
        color *= 1.0 + controls.x * clamp(0.1 + noise, 0.0, 1.0);
        if (controls.y != 0.0) {
            color = vec3(NxrColorLuma(color));
        }
    }
    return vec4(color * base.a, base.a);
}

void main() {
    outputColor = NxrColorEffect(vec2(texcoord.x, 1.0 - texcoord.y), imageInfo, controls);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
