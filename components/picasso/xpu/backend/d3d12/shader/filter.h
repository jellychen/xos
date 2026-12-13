/**
 * @file filter.h
 * @brief Shader Model 5 separable convolution over disjoint GPU buffer ranges.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_D3D12_SHADER_FILTER_H
#define XOS_PICASSO_XPU_BACKEND_D3D12_SHADER_FILTER_H

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Read one complete input window and write one quantized output word.
 */
inline constexpr char kD3D12Filter[] = R"hlsl(
/**
 * @brief Source, destination and direct Gaussian coefficients in one private allocation.
 */
RWByteAddressBuffer storage : register(u0);

/**
 * @brief Layout of the active FilterPass.
 */
cbuffer DispatchInfo : register(b0) {
    /**
     * @brief Input offset, row pitch and logical dimensions.
     */
    uint4 source;
    /**
     * @brief Output offset, row pitch and logical dimensions.
     */
    uint4 target;
    /**
     * @brief Axis selector, radius, displacement and replication flag.
     */
    int4 window;
    /**
     * @brief First table word, zero for a box window.
     */
    uint tableOffset;
};

/**
 * @brief Load native channels with the requested edge rule.
 * @param location Logical coordinate before extension.
 * @return Four BGRA bytes widened to unsigned integers.
 */
uint4 LoadPixel(int2 location) {
    if (window.w != 0) {
        location = clamp(location, int2(0, 0), int2(source.zw) - 1);
    } else if (any(uint2(location) >= source.zw)) {
        return uint4(0, 0, 0, 0);
    }
    uint index = source.x + uint(location.y) * source.y + uint(location.x);
    uint packed = storage.Load(index * 4u);
    return (packed.xxxx >> uint4(0, 8, 16, 24)) & 255u;
}

/**
 * @brief Apply a symmetric direct convolution using three fractional limbs.
 * @param center Signed window center.
 * @param stepAxis Horizontal or vertical unit step.
 * @return Rounded byte channels.
 */
uint4 Convolve(int2 center, int2 stepAxis) {
    uint4 pixel = LoadPixel(center);
    uint3 taps = storage.Load3(tableOffset * 4u);
    uint4 low = pixel * taps.x;
    uint4 middle = pixel * taps.y;
    uint4 high = pixel * taps.z;
    [loop] for (int i = 1; i <= window.y; ++i) {
        int2 delta = stepAxis * i;
        uint4 pair = LoadPixel(center + delta) + LoadPixel(center - delta);
        taps = storage.Load3(tableOffset * 4u + uint(i) * 16u);
        low += pair * taps.x;
        middle += pair * taps.y;
        high += pair * taps.z;
    }
    middle += low >> 16;
    high += middle >> 16;
    return (high + 32768u) >> 16;
}

/**
 * @brief Evaluate a single horizontal or vertical pass.
 * @param id Output coordinate including any dispatch padding.
 */
[numthreads(8, 8, 1)]
void Filter(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= target.zw)) return;
    int2 axis = window.x == 0 ? int2(1, 0) : int2(0, 1);
    int2 center = int2(id.xy) - axis * window.z;
    uint4 color;
    if (tableOffset != 0u) {
        color = Convolve(center, axis);
    } else {
        uint4 sum = LoadPixel(center);
        [loop] for (int n = 1; n <= window.y; ++n) {
            sum += LoadPixel(center - n * axis) + LoadPixel(center + n * axis);
        }
        color = (sum + uint(window.y)) / uint(2 * window.y + 1);
    }
    uint result = color.x | (color.y << 8) | (color.z << 16) | (color.w << 24);
    storage.Store(4u * (target.x + id.y * target.y + id.x), result);
}
)hlsl";

}

#endif
