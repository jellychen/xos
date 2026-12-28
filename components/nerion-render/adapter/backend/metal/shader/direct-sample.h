/**
 * @file direct-sample.h
 * @brief Screen-space selection of independent scattering responses on Metal.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_DIRECT_SAMPLE_H
#define NXR_RENDER_ADAPTER_METAL_DIRECT_SAMPLE_H

namespace XOS::Nerion::Detail {

/**
 * @brief Keep the selected chromaticity and uncolored direct lighting until the last branch.
 */
inline constexpr auto kMetalDirectSample = R"msl(
/*
 * Convert raster coordinates to bottom-up film space. A single Principled
 * leaf and its equivalent layered graph must use the same first sample.
 */
float NxrFilmRank(texture2d<float> lookup, float2 position, float inverseHalfHeight) {
    uint2 pixel = uint2(position);
    uint height = uint(round(2.0f / inverseHalfHeight));
    uint2 tile = uint2(pixel.x, height - 1u - pixel.y) & 63u;
    return fract(lookup.read(tile).a + 1.0f / 3.0f);
}

struct NxrDirectSample {
    float3 chroma;
    float3 incident;
    float mass;
    float random;
    bool refractive;
};

/*
 * Remap the unused interval after each candidate. All bins start with the
 * same rank but each subsequent choice only consumes its own remainder.
 */
void NxrConsider(thread NxrDirectSample& bin, float3 color, float3 incident, float weight, bool refractive = false) {
    float mean = dot(abs(color), float3(1.0f / 3.0f));
    float energy = mean * weight;
    if (energy < 1e-5f) return;
    bin.mass += energy;
    float chance = energy / bin.mass;
    if (bin.random < chance) {
        bin.refractive = refractive;
        bin.chroma = color / mean;
        bin.incident = incident;
        bin.random /= chance;
    } else {
        bin.random = (bin.random - chance) / (1.0f - chance);
    }
    bin.random = min(bin.random, 0.99999994f);
}

float3 NxrFinishSample(NxrDirectSample bin) {
    return bin.mass > 0.0f ? NxrResolveDirect(bin.mass * bin.chroma, bin.incident, bin.refractive) : float3(0.0f);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
