/**
 * @file halftone.h
 * @brief Vulkan fullscreen RGB halftone shader.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_HALFTONE_H
#define NXR_RENDER_ADAPTER_VULKAN_HALFTONE_H

namespace XOS::Nerion::Detail {

/**
 * @brief Screen rotated color plates using the Three.js r187 radius and blend model.
 * @see components/nerion-render/postprocess/pass/three-license.txt
 */
inline constexpr auto vulkanHalftone = R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D image;
#ifndef NXR_RENDER_HALFTONE_ATLAS
layout(set=0,binding=1) uniform sampler2D atlas;
#endif
layout(push_constant) uniform HalftoneControls {
    vec4 grid;
    vec4 plates;
    vec4 style;
    vec4 basisRG;
    vec4 basisBlue;
    vec4 originsRG;
    vec4 originBlue;
};
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;

// Keep source coverage while deriving mark size from straight color.
vec4 PrintSample(vec2 uv) {
    return texture(image, vec2(uv.x, 1.0 - uv.y));
}

float PrintHash(vec2 seed) {
    return fract(sin(dot(floor(seed), vec2(12.9898, 78.233))) * 43758.5453);
}

vec3 PrintTone(vec2 point, vec2 inverseExtent, float radius) {
    // Rotate a regular octagon with two trigonometric evaluations instead of sixteen.
    float angle = PrintHash(point) * 6.28318531;
    vec2 axis = vec2(cos(angle), sin(angle)) * (radius * 0.66);
    vec2 side = vec2(-axis.y, axis.x);
    vec2 firstDiagonal = (axis + side) * 0.70710678;
    vec2 secondDiagonal = (side - axis) * 0.70710678;
    vec4 sum = PrintSample(point * inverseExtent);
    sum += PrintSample((point + axis) * inverseExtent);
    sum += PrintSample((point + firstDiagonal) * inverseExtent);
    sum += PrintSample((point + side) * inverseExtent);
    sum += PrintSample((point + secondDiagonal) * inverseExtent);
    sum += PrintSample((point - axis) * inverseExtent);
    sum += PrintSample((point - firstDiagonal) * inverseExtent);
    sum += PrintSample((point - side) * inverseExtent);
    sum += PrintSample((point - secondDiagonal) * inverseExtent);
    return sum.a > 0.0 ? sum.rgb / sum.a : vec3(0.0);
}

float PrintExponent(int shape) {
    if (shape == 3) {
        return 1.5;
    }
    return shape == 4 || shape == 5 ? 1.4 : 1.125;
}

vec2 PrintGeometry(vec2 axes, float distanceToMark, float radius, int shape) {
    float sizeScale = radius;
    if (shape == 2) {
        // An ellipse weights the normal axis more than its perpendicular.
        distanceToMark = distanceToMark * 0.79289322 + abs(axes.x) * 0.41421356;
    } else if (shape == 3) {
        distanceToMark = abs(axes.x);
    } else if (shape == 4 || shape == 5) {
        // Project onto square axes directly. A diamond rotates the axes another 45 degrees.
        if (shape == 5) {
            axes = vec2(axes.x + axes.y, axes.y - axes.x) * 0.70710678;
        }
        if (distanceToMark > 0.0) {
            sizeScale *= 2.0 - max(abs(axes.x), abs(axes.y)) / distanceToMark;
        }
    }
    return vec2(distanceToMark, sizeScale);
}

vec3 PrintCoverage(vec3 tone, vec2 delta, vec2 normal, float radius, float feather, int shape) {
    vec2 axes = vec2(dot(delta, normal), dot(delta, vec2(-normal.y, normal.x)));
    vec2 geometry = PrintGeometry(axes, length(delta), radius, shape);
    vec3 markRadius = pow(abs(tone), vec3(PrintExponent(shape))) * geometry.y;
    return clamp((markRadius - geometry.x) / feather, vec3(0.0), vec3(1.0));
}

vec3 PrintGrid(vec2 point, vec2 inverseExtent, vec4 grid, float angle, float scatter, int shape) {
    float radius = grid.z;
    float halfStep = radius * 0.5;
    vec2 normal = vec2(cos(angle), sin(angle));
    vec2 line = vec2(-normal.y, normal.x);
    float normalProjection = dot(point, normal);
    float lineProjection = dot(point, line);
    vec2 normalOffset = normal * normalProjection;
    float normalPhase = mod(length(normalOffset), radius);
    float linePhase = mod(length(point - normalOffset), radius);
    float normalSign = normalProjection < 0.0 ? 1.0 : -1.0;
    float lineSign = lineProjection < 0.0 ? 1.0 : -1.0;
    // Find the nearest corner and the three other corners of this oriented cell.
    float normalCorrection = (normalPhase < halfStep ? -normalPhase : radius - normalPhase) * normalSign;
    float lineCorrection = (linePhase < halfStep ? -linePhase : radius - linePhase) * lineSign;
    vec2 origin = point - normal * normalCorrection - line * lineCorrection;
    if (scatter != 0.0) {
        // Shift the cell as a whole, retaining the reference pattern near cell boundaries.
        float jitter = PrintHash(origin) * 6.28318531;
        origin += vec2(cos(jitter), sin(jitter)) * (scatter * halfStep * 0.5);
    }
    vec2 stepNormal = normal * (normalPhase < halfStep ? radius : -radius) * normalSign;
    vec2 stepLine = line * (linePhase < halfStep ? radius : -radius) * lineSign;
    vec3 coverage = vec3(0.0);
    for (int corner = 0; corner < 4; ++corner) {
        vec2 samplePoint = origin;
        if ((corner & 1) != 0) {
            samplePoint -= stepNormal;
        }
        if ((corner & 2) != 0) {
            samplePoint -= stepLine;
        }
        vec3 tone = PrintTone(samplePoint, inverseExtent, radius);
        coverage += PrintCoverage(tone, point - samplePoint, normal, radius, grid.w, shape);
    }
    return min(coverage, vec3(1.0));
}


// Each texel packs two unsigned 16-bit radii. Every component uses the full UNORM8 range.
vec4 PrintPack(vec2 value) {
    uvec2 bits = uvec2(round(clamp(value, vec2(0.0), vec2(2.0)) * 32767.5));
    return vec4(float(bits.x >> 8u), float(bits.x & 255u),
              float(bits.y >> 8u), float(bits.y & 255u)) / 255.0;
}

float PrintUnpack(vec2 pair) {
    uvec2 bytes = uvec2(pair * 255.0 + 0.5);
    return float((bytes.x << 8u) | bytes.y) / 32767.5;
}

vec2 PrintGridPoint(vec2 cell, vec2 basis, float pitch) {
    return (basis * cell.x + vec2(-basis.y, basis.x) * cell.y) * pitch;
}

vec4 PrintBuildAtlas(vec2 pixel, vec4 grid, vec4 plates, vec4 style,
                   vec4 basisRG, vec4 basisBlue, vec4 originsRG, vec4 originBlue) {
    vec2 cell = floor(pixel);
    vec2 inverseExtent = 1.0 / grid.xy;
    float exponent = PrintExponent(int(style.y));
    // Both planes share the same allocation. The right plane contains only blue.
    if (cell.x >= basisBlue.z) {
        cell.x -= basisBlue.z;
        vec2 point = PrintGridPoint(cell + originBlue.xy, basisBlue.xy, grid.z);
        float tone = PrintTone(point, inverseExtent, grid.z).b;
        return PrintPack(vec2(pow(abs(tone), exponent), 0.0));
    }
    vec2 point = PrintGridPoint(cell + originsRG.xy, basisRG.xy, grid.z);
    vec3 red = PrintTone(point, inverseExtent, grid.z);
    float green = red.g;
    if (plates.x != plates.y) {
        point = PrintGridPoint(cell + originsRG.zw, basisRG.zw, grid.z);
        green = PrintTone(point, inverseExtent, grid.z).g;
    }
    // For pitch >= 3, even the far elliptical corner reaches full coverage below a factor of 2.
    return PrintPack(pow(abs(vec2(red.r, green)), vec2(exponent)));
}

#ifndef NXR_RENDER_HALFTONE_ATLAS
float PrintCachedCoverage(vec2 point, vec4 grid, vec2 basis, vec2 origin,
                          int channel, int blueOffset, int shape) {
    vec2 projected = vec2(dot(point, basis), dot(point, vec2(-basis.y, basis.x))) / grid.z;
    vec2 cell = floor(projected);
    ivec2 address = ivec2(cell - origin);
    if (channel == 2) {
        address.x += blueOffset;
    }
    vec2 local = (projected - cell) * grid.z;
    float coverage = 0.0;
    // Size came from the atlas, but the distance and antialias are evaluated per output pixel.
    for (int corner = 0; corner < 4; ++corner) {
        ivec2 offset = ivec2(corner & 1, corner >> 1);
        vec4 packedTone = texelFetch(atlas, address + offset, 0);
        float radiusScale = PrintUnpack(channel == 1 ? packedTone.ba : packedTone.rg);
        vec2 delta = local - vec2(offset) * grid.z;
        vec2 geometry = PrintGeometry(delta, length(delta), grid.z, shape);
        coverage += clamp((geometry.y * radiusScale - geometry.x) / grid.w, 0.0, 1.0);
    }
    return min(coverage, 1.0);
}
vec4 PrintHalftone(vec2 uv, vec4 grid, vec4 plates, vec4 style,
                   vec4 basisRG, vec4 basisBlue, vec4 originsRG, vec4 originBlue) {
    vec4 base = PrintSample(uv);
    if (base.a <= 0.0) {
        return base;
    }
    vec3 source = base.rgb / base.a;
    vec3 result = source;
    int operation = int(style.z);
    if (style.x != 0.0 || operation != 1) {
        vec2 inverseExtent = 1.0 / grid.xy;
        vec2 point = uv * grid.xy;
        int shape = int(style.y);
        vec3 marks;
        int blueOffset = int(basisBlue.z);
        if (blueOffset > 0) {
            float red = PrintCachedCoverage(point, grid, basisRG.xy, originsRG.xy, 0, blueOffset, shape);
            float green = PrintCachedCoverage(point, grid, basisRG.zw, originsRG.zw, 1, blueOffset, shape);
            float blue = PrintCachedCoverage(point, grid, basisBlue.xy, originBlue.xy, 2, blueOffset, shape);
            marks = vec3(red, green, blue);
        } else {
            vec3 red = PrintGrid(point, inverseExtent, grid, plates.x, plates.w, shape);
            // Aligned plates can share every source sample and coverage calculation.
            vec3 green = red;
            if (plates.x != plates.y) {
                green = PrintGrid(point, inverseExtent, grid, plates.y, plates.w, shape);
            }
            float blue = green.b;
            if (plates.x == plates.z) {
                blue = red.b;
            } else if (plates.y != plates.z) {
                blue = PrintGrid(point, inverseExtent, grid, plates.z, plates.w, shape).b;
            }
            marks = vec3(red.r, green.g, blue);
        }
        // Linear starts at source color. The other stock modes start at the halftone layer.
        if (operation == 2) {
            result = mix(marks, max(vec3(0.0), source * marks), style.x);
        } else if (operation == 3) {
            result = mix(marks, min(vec3(1.0), source + marks), style.x);
        } else if (operation == 4) {
            result = mix(marks, max(source, marks), style.x);
        } else if (operation == 5) {
            result = mix(marks, min(source, marks), style.x);
        } else {
            result = mix(source, marks, style.x);
        }
    }
    if (style.w != 0.0) {
        result = vec3((result.r + result.g + result.b) / 3.0);
    }
    // A filtered View retains its original coverage when composited above other layers.
    return vec4(result * base.a, base.a);
}

void main() {
    outputColor = PrintHalftone(vec2(texcoord.x, 1.0 - texcoord.y), grid, plates, style,
                                basisRG, basisBlue, originsRG, originBlue);
}
#else
void main() {
    outputColor = PrintBuildAtlas(gl_FragCoord.xy, grid, plates, style,
                                basisRG, basisBlue, originsRG, originBlue);
}
#endif
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
