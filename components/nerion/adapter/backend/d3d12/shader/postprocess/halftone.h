/**
 * @file halftone.h
 * @brief Native D3D12 halftone screen and reusable plate atlas.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_HALFTONE_H
#define NXR_ADAPTER_D3D12_SHADER_HALFTONE_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Evaluate the Metal plate geometry with the frame planner's packed controls.
 * @see postprocess/pass/three-license.txt
 */
inline constexpr char kHalftoneShader[] = R"hlsl(
cbuffer HalftoneParameters : register(b1) {
    float4 printParams[7];
};

Texture2D<float4> printAtlas : register(t1);

/*
 * Keep source coverage while deriving mark size from straight color.
 */
float4 PrintSample(float2 uv) {
    return image.SampleLevel(linearClamp,float2(uv.x,1.0-uv.y),0);
}

float PrintHash(float2 seed) {
    /*
     * Derive the sample rotation and cell scatter from the same integer cell
     * on both native backends. Snap near integer boundaries before hashing:
     * a tiny rounding error in a rotated basis must not select a second seed.
     */
    const int2 cell = int2(floor(seed + 0.000125));
    return NxrPostNoise(asuint(cell), 0.0);
}

float3 PrintTone(float2 samplePosition, float2 inverseExtent, float radius) {
    /*
     * Rotate a regular octagon with two trigonometric evaluations instead of sixteen.
     */
    float angle = PrintHash(samplePosition) * 6.28318531;
    float2 axis = float2(cos(angle), sin(angle)) * (radius * 0.66);
    float2 side = float2(-axis.y, axis.x);
    float2 firstDiagonal = (axis + side) * 0.70710678;
    float2 secondDiagonal = (side - axis) * 0.70710678;
    float4 sum = PrintSample(samplePosition * inverseExtent);
    sum += PrintSample((samplePosition + axis) * inverseExtent);
    sum += PrintSample((samplePosition + firstDiagonal) * inverseExtent);
    sum += PrintSample((samplePosition + side) * inverseExtent);
    sum += PrintSample((samplePosition + secondDiagonal) * inverseExtent);
    sum += PrintSample((samplePosition - axis) * inverseExtent);
    sum += PrintSample((samplePosition - firstDiagonal) * inverseExtent);
    sum += PrintSample((samplePosition - side) * inverseExtent);
    sum += PrintSample((samplePosition - secondDiagonal) * inverseExtent);
    return sum.a > 0.0 ? sum.rgb / sum.a : ((float3)0.0);
}

float PrintExponent(int shape) {
    if (shape == 3) {
        return 1.5;
    }
    return shape == 4 || shape == 5 ? 1.4 : 1.125;
}

float2 PrintGeometry(float2 axes, float distanceToMark, float radius, int shape) {
    float sizeScale = radius;
    if (shape == 2) {
        /*
         * An ellipse weights the normal axis more than its perpendicular.
         */
        distanceToMark = distanceToMark * 0.79289322 + abs(axes.x) * 0.41421356;
    } else if (shape == 3) {
        distanceToMark = abs(axes.x);
    } else if (shape == 4 || shape == 5) {
        /*
         * Project onto square axes directly. A diamond rotates the axes another 45 degrees.
         */
        if (shape == 5) {
            axes = float2(axes.x + axes.y, axes.y - axes.x) * 0.70710678;
        }
        if (distanceToMark > 0.0) {
            sizeScale *= 2.0 - max(abs(axes.x), abs(axes.y)) / distanceToMark;
        }
    }
    return float2(distanceToMark, sizeScale);
}

float3 PrintCoverage(float3 tone, float2 delta, float2 normal, float radius, float feather, int shape) {
    float2 axes = float2(dot(delta, normal), dot(delta, float2(-normal.y, normal.x)));
    float2 geometry = PrintGeometry(axes, length(delta), radius, shape);
    float3 markRadius = pow(abs(tone), ((float3)PrintExponent(shape))) * geometry.y;
    return clamp((markRadius - geometry.x) / feather, ((float3)0.0), ((float3)1.0));
}

float3 PrintGrid(float2 samplePosition, float2 inverseExtent, float4 grid, float angle, float scatter, int shape) {
    float radius = grid.z;
    float halfStep = radius * 0.5;
    float2 normal = float2(cos(angle), sin(angle));
    float2 tangent = float2(-normal.y, normal.x);
    float normalProjection = dot(samplePosition, normal);
    float lineProjection = dot(samplePosition, tangent);
    float2 normalOffset = normal * normalProjection;
    float normalPhase = fmod(length(normalOffset), radius);
    float linePhase = fmod(length(samplePosition - normalOffset), radius);
    float normalSign = normalProjection < 0.0 ? 1.0 : -1.0;
    float lineSign = lineProjection < 0.0 ? 1.0 : -1.0;
    /*
     * Find the nearest corner and the three other corners of this oriented cell.
     */
    float normalCorrection = (normalPhase < halfStep ? -normalPhase : radius - normalPhase) * normalSign;
    float lineCorrection = (linePhase < halfStep ? -linePhase : radius - linePhase) * lineSign;
    float2 origin = samplePosition - normal * normalCorrection - tangent * lineCorrection;
    if (scatter != 0.0) {
        /*
         * Shift the cell as a whole, retaining the reference pattern near cell boundaries.
         */
        float jitter = PrintHash(origin) * 6.28318531;
        origin += float2(cos(jitter), sin(jitter)) * (scatter * halfStep * 0.5);
    }
    float2 stepNormal = normal * (normalPhase < halfStep ? radius : -radius) * normalSign;
    float2 stepLine = tangent * (linePhase < halfStep ? radius : -radius) * lineSign;
    float3 coverage = ((float3)0.0);
    for (int corner = 0; corner < 4; ++corner) {
        float2 samplePoint = origin;
        if ((corner & 1) != 0) {
            samplePoint -= stepNormal;
        }
        if ((corner & 2) != 0) {
            samplePoint -= stepLine;
        }
        float3 tone = PrintTone(samplePoint, inverseExtent, radius);
        coverage += PrintCoverage(tone, samplePosition - samplePoint, normal, radius, grid.w, shape);
    }
    return min(coverage, ((float3)1.0));
}


/*
 * Each texel packs two unsigned 16-bit radii. Every component uses the full UNORM8 range.
 */
float4 PrintPack(float2 value) {
    uint2 bits = uint2(round(clamp(value, ((float2)0.0), ((float2)2.0)) * 32767.5));
    return float4(float(bits.x >> 8u), float(bits.x & 255u),
              float(bits.y >> 8u), float(bits.y & 255u)) / 255.0;
}

float PrintUnpack(float2 pair) {
    uint2 bytes = uint2(pair * 255.0 + 0.5);
    return float((bytes.x << 8u) | bytes.y) / 32767.5;
}

float2 PrintGridPoint(float2 cell, float2 basis, float pitch) {
    return (basis * cell.x + float2(-basis.y, basis.x) * cell.y) * pitch;
}

float4 PrintBuildAtlas(float2 pixel, float4 grid, float4 plates, float4 style,
                   float4 basisRG, float4 basisBlue, float4 originsRG, float4 originBlue) {
    float2 cell = floor(pixel);
    float2 inverseExtent = 1.0 / grid.xy;
    float exponent = PrintExponent(int(style.y));
    /*
     * Both planes share the same allocation. The right plane contains only blue.
     */
    if (cell.x >= basisBlue.z) {
        cell.x -= basisBlue.z;
        float2 samplePosition = PrintGridPoint(cell + originBlue.xy, basisBlue.xy, grid.z);
        float tone = PrintTone(samplePosition, inverseExtent, grid.z).b;
        return PrintPack(float2(pow(abs(tone), exponent), 0.0));
    }
    float2 samplePosition = PrintGridPoint(cell + originsRG.xy, basisRG.xy, grid.z);
    float3 red = PrintTone(samplePosition, inverseExtent, grid.z);
    float green = red.g;
    if (plates.x != plates.y) {
        samplePosition = PrintGridPoint(cell + originsRG.zw, basisRG.zw, grid.z);
        green = PrintTone(samplePosition, inverseExtent, grid.z).g;
    }
    /*
     * For pitch >= 3, even the far elliptical corner reaches full coverage below a factor of 2.
     */
    return PrintPack(pow(abs(float2(red.r, green)), ((float2)exponent)));
}

float PrintCachedCoverage(float2 samplePosition, float4 grid, float2 basis, float2 origin,
                          int channel, int blueOffset, int shape) {
    float2 projected = float2(dot(samplePosition, basis), dot(samplePosition, float2(-basis.y, basis.x))) / grid.z;
    float2 cell = floor(projected);
    int2 address = int2(cell - origin);
    if (channel == 2) {
        address.x += blueOffset;
    }
    float2 local = (projected - cell) * grid.z;
    float coverage = 0.0;
    /*
     * Size came from the atlas, but the distance and antialias are evaluated per output pixel.
     */
    for (int corner = 0; corner < 4; ++corner) {
        int2 offset = int2(corner & 1, corner >> 1);
        float4 packedTone = printAtlas.Load(int3(address + offset,0));
        float radiusScale = PrintUnpack(channel == 1 ? packedTone.ba : packedTone.rg);
        float2 delta = local - float2(offset) * grid.z;
        float2 geometry = PrintGeometry(delta, length(delta), grid.z, shape);
        coverage += clamp((geometry.y * radiusScale - geometry.x) / grid.w, 0.0, 1.0);
    }
    return min(coverage, 1.0);
}
float4 PrintHalftone(float2 uv, float2 samplePosition, float4 grid, float4 plates, float4 style,
                   float4 basisRG, float4 basisBlue, float4 originsRG, float4 originBlue) {
    float4 base = PrintSample(uv);
    if (base.a <= 0.0) {
        return base;
    }
    float3 source = base.rgb / base.a;
    float3 result = source;
    int operation = int(style.z);
    if (style.x != 0.0 || operation != 1) {
        float2 inverseExtent = 1.0 / grid.xy;
        int shape = int(style.y);
        float3 marks;
        int blueOffset = int(basisBlue.z);
        if (blueOffset > 0) {
            float red = PrintCachedCoverage(samplePosition, grid, basisRG.xy, originsRG.xy, 0, blueOffset, shape);
            float green = PrintCachedCoverage(samplePosition, grid, basisRG.zw, originsRG.zw, 1, blueOffset, shape);
            float blue = PrintCachedCoverage(samplePosition, grid, basisBlue.xy, originBlue.xy, 2, blueOffset, shape);
            marks = float3(red, green, blue);
        } else {
            float3 red = PrintGrid(samplePosition, inverseExtent, grid, plates.x, plates.w, shape);
            /*
             * Aligned plates can share every source sample and coverage calculation.
             */
            float3 green = red;
            if (plates.x != plates.y) {
                green = PrintGrid(samplePosition, inverseExtent, grid, plates.y, plates.w, shape);
            }
            float blue = green.b;
            if (plates.x == plates.z) {
                blue = red.b;
            } else if (plates.y != plates.z) {
                blue = PrintGrid(samplePosition, inverseExtent, grid, plates.z, plates.w, shape).b;
            }
            marks = float3(red.r, green.g, blue);
        }
        /*
         * Linear starts at source color. The other stock modes start at the halftone layer.
         */
        if (operation == 2) {
            result = lerp(marks, max(((float3)0.0), source * marks), style.x);
        } else if (operation == 3) {
            result = lerp(marks, min(((float3)1.0), source + marks), style.x);
        } else if (operation == 4) {
            result = lerp(marks, max(source, marks), style.x);
        } else if (operation == 5) {
            result = lerp(marks, min(source, marks), style.x);
        } else {
            result = lerp(source, marks, style.x);
        }
    }
    if (style.w != 0.0) {
        result = ((float3)((result.r + result.g + result.b) / 3.0));
    }
    /*
     * A filtered View retains its original coverage when composited above other layers.
     */
    return float4(result * base.a, base.a);
}

float4 HalftoneAtlasFragment(Varying input) : SV_Target {
    return PrintBuildAtlas(input.position.xy, printParams[0], printParams[1], printParams[2],
                           printParams[3], printParams[4], printParams[5], printParams[6]);
}

float4 HalftoneFragment(Varying input) : SV_Target {
    const float2 uv = float2(input.uv.x, 1.0 - input.uv.y);
    const float2 pixel = float2(input.position.x, printParams[0].y - input.position.y);
    return PrintHalftone(uv, pixel, printParams[0], printParams[1], printParams[2], printParams[3],
                         printParams[4], printParams[5], printParams[6]);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
