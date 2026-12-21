/**
 * @file pbr-shading.h
 * @brief D3D12 PBR shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_PBR_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_PBR_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Sample native or packed material data with the source map's own wrap and filter state.
 * @details The material bindings supply texture operations and vector types.
 */
inline constexpr auto kD3D12MaterialDataSampling = R"hlsl(
#ifndef NXR_RENDER_DATA_I2
#define NXR_RENDER_DATA_I2(value) int2(value)
#endif
/**
 * @brief Resolve one integer texel coordinate inside a packed data map.
 * @param index Source texel coordinate on one axis.
 * @param extent Number of source texels on that axis.
 * @param wrapping Encoded sampler wrap mode.
 * @return Texel index valid for the source mip.
 */
int NxrDataWrap(int index, int extent, int wrapping) {
    if (wrapping != 1) {
        // Clamp and reflected coordinates have matching edge texels across the boundary.
        return clamp(index, 0, extent - 1);
    }
    int isolated = index - (index / extent) * extent;
    return isolated < 0 ? isolated + extent : isolated;
}

/**
 * @brief Fold one normalized coordinate into the authored texture domain.
 * @param uv Unwrapped normalized coordinate.
 * @param wrapping Encoded sampler wrap mode.
 * @return Coordinate after clamp, repeat or mirrored repeat.
 */
float NxrDataAxis(float uv, int wrapping) {
    if (wrapping == 1) {
        return uv - floor(uv);
    }
    if (wrapping == 2) {
        float halfPeriod = uv * 0.5;
        return 1.0 - abs(2.0 * (halfPeriod - floor(halfPeriod)) - 1.0);
    }
    return clamp(uv, 0.0, 1.0);
}

/**
 * @brief Decode one sRGB component before filtering packed texels.
 * @param x Encoded component in the unit interval.
 * @return Component in linear light.
 */
float NxrDataLinear(float x) {
    return x <= 0.04045 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4);
}

/**
 * @brief Address one map texel in the shared material atlas.
 * @param pixel Integer texel coordinate in the selected mip.
 * @param extent Width and height of the selected mip.
 * @param offset Linear atlas offset of that mip.
 * @param shift Log2 of the atlas row width.
 * @param flags Encoded wrap modes and sRGB flag.
 * @return Texel with RGB decoded to linear light when flagged.
 */
float4 NxrDataTexel(NXR_RENDER_DATA_PARAMETERS int2 pixel, int2 extent, int offset, int shift, int flags) {
    int x = NxrDataWrap(pixel.x, extent.x, flags & 3);
    int y = NxrDataWrap(pixel.y, extent.y, (flags >> 2) & 3);
    int index = offset + y * extent.x + x;
    float4 texel = NXR_RENDER_DATA_READ(int2(index & ((1 << shift) - 1), index >> shift));
    if ((flags & 256) != 0) {
        // Filter in linear space when the caller supplied an sRGB texture.
        texel.rgb = float3(NxrDataLinear(texel.r), NxrDataLinear(texel.g), NxrDataLinear(texel.b));
    }
    return texel;
}

/**
 * @brief Recreate the source sampler at one mip in the atlas.
 * @param uv Wrapped coordinates in the source map.
 * @param extent Base level dimensions in texels.
 * @param offset Base level offset in linear atlas texels.
 * @param shift Log2 of the atlas row width.
 * @param flags Encoded filtering, wrap and color-space settings.
 * @param mip Selected source mip index.
 * @param linearFilter Whether to interpolate between neighboring texels.
 * @return Filtered texel without sampling the surrounding atlas regions.
 */
float4 NxrDataLevel(NXR_RENDER_DATA_PARAMETERS float2 uv, int2 extent, int offset,
                    int shift, int flags, int mip, bool linearFilter) {
    // Each source owns a contiguous chain of successively smaller mips.
    for (int level = 0; level < mip; ++level) {
        offset += extent.x * extent.y;
        extent = max(extent / 2, NXR_RENDER_DATA_I2(1));
    }
    float2 pixel = uv * float2(extent);
    if (!linearFilter) {
        return NxrDataTexel(NXR_RENDER_DATA_ARGUMENTS int2(floor(pixel)), extent, offset, shift, flags);
    }
    pixel -= 0.5;
    int2 first = int2(floor(pixel));
    float2 weight = pixel - floor(pixel);
    float4 tl = NxrDataTexel(NXR_RENDER_DATA_ARGUMENTS first, extent, offset, shift, flags);
    float4 tr = NxrDataTexel(NXR_RENDER_DATA_ARGUMENTS first + int2(1, 0), extent, offset, shift, flags);
    float4 bl = NxrDataTexel(NXR_RENDER_DATA_ARGUMENTS first + int2(0, 1), extent, offset, shift, flags);
    float4 br = NxrDataTexel(NXR_RENDER_DATA_ARGUMENTS first + int2(1, 1), extent, offset, shift, flags);
    return mix(mix(tl, tr, weight.x), mix(bl, br, weight.x), weight.y);
}

/**
 * @brief Choose the native or packed material texture path.
 * @param uv Authored coordinates before wrapping.
 * @param region Packed map offset and dimensions.
 * @param shift Log2 of the atlas row width.
 * @param flags Authored source sampler flags.
 * @return Filtered RGBA value using the source map's filtering and wrapping.
 */
float4 NxrDataSample(NXR_RENDER_DATA_PARAMETERS float2 uv, float4 region, int shift, int flags) {
    if (shift == 0) {
#if defined(NXR_RENDER_DATA_LOD) || defined(NXR_RENDER_DATA_DIRECT_SAMPLE)
        return NXR_RENDER_DATA_NATIVE(uv);
#else
        if (((flags >> 6) & 3) == 0) {
            return NXR_RENDER_DATA_NATIVE(uv);
        }
#endif
    }
    int2 extent = int2(region.zw);
    int offset = int(region.x) + (int(region.y) << shift);
    int mipMode = (flags >> 6) & 3;
    bool magLinear = (flags & 16) != 0;
    bool minLinear = (flags & 32) != 0;
    float lod = 0.0;
    if (mipMode != 0 || magLinear != minLinear) {
        // Apply the source extent before measuring the footprint, independent of atlas size.
#ifdef NXR_RENDER_DATA_LOD
        lod = NXR_RENDER_DATA_LOD(uv, extent);
#else
        float2 x = NXR_RENDER_DX(uv) * float2(extent);
        float2 y = NXR_RENDER_DY(uv) * float2(extent);
        float xx = dot(x, x);
        float yy = dot(y, y);
        float xy = dot(x, y);
        float difference = xx - yy;
        // The major axis of the projected pixel footprint selects the coarser level.
        float major = 0.5 * (xx + yy + sqrt(difference * difference + 4.0 * xy * xy));
        lod = 0.5 * log2(max(major, 1e-20));
#endif
    }
#if !defined(NXR_RENDER_DATA_LOD) && !defined(NXR_RENDER_DATA_DIRECT_SAMPLE)
    // On devices without LOD queries, use the same footprint for separate and combined mip chains.
    if (shift == 0) {
        return NXR_RENDER_DATA_NATIVE_LOD(uv, lod);
    }
#endif
    uv = float2(NxrDataAxis(uv.x, flags & 3), NxrDataAxis(uv.y, (flags >> 2) & 3));
    bool linearFilter = lod <= 0.0 ? magLinear : minLinear;
    if (mipMode == 0 || lod <= 0.0) {
        return NxrDataLevel(NXR_RENDER_DATA_ARGUMENTS uv, extent, offset, shift, flags, 0, linearFilter);
    }
    float last = floor(log2(float(max(extent.x, extent.y))));
    lod = min(lod, last);
    if (mipMode == 1) {
        return NxrDataLevel(NXR_RENDER_DATA_ARGUMENTS uv, extent, offset, shift, flags, int(floor(lod + 0.5)), linearFilter);
    }
    int mip = int(lod);
    float4 lower = NxrDataLevel(NXR_RENDER_DATA_ARGUMENTS uv, extent, offset, shift, flags, mip, linearFilter);
    if (lod == float(mip)) {
        return lower;
    }
    float4 upper = NxrDataLevel(NXR_RENDER_DATA_ARGUMENTS uv, extent, offset, shift, flags, mip + 1, linearFilter);
    return mix(lower, upper, lod - float(mip));
}
)hlsl";

/**
 * @brief Evaluate Fresnel, rough diffuse, thin film, sheen and GGX terms.
 * @details Append after the geometry helpers. The backend supplies the vector
 * spellings and samples any map inputs before evaluating these functions.
 */
inline constexpr auto kD3D12PbrShadingFunctions = R"hlsl(
#ifndef NXR_RENDER_PBR_F3
#define NXR_RENDER_PBR_F3(value) float3(value)
#endif
/**
 * @brief Fit the directional albedo of the Fujii Oren-Nayar single-scattering term.
 * @param cosine Cosine of the incident or outgoing angle to the normal.
 * @param roughness Diffuse lobe roughness.
 * @param normalization Material's rough-diffuse normalization factor.
 * @return Fraction of energy reflected into the hemisphere.
 */
float NxrRoughDiffuseAlbedo(float cosine, float roughness, float normalization) {
    float m = 1.0 - cosine;
    float polynomial = m * (0.0571085289 + m * (0.491881867 + m * (-0.332181442 + m * 0.0714429953)));
    return normalization * (1.0 + roughness * polynomial);
}

/**
 * @brief Approximate angular Fresnel reflectance for all color channels.
 * @param f0 Reflectance at normal incidence.
 * @param f90 Reflectance at grazing incidence.
 * @param cosine Cosine of the angle to the reflecting interface.
 * @return Angular reflectance in linear RGB.
 */
float3 NxrSchlick(float3 f0, float f90, float cosine) {
    // Exponential approximation used by the reference realtime material model.
    float grazing = exp2((-5.55473 * cosine - 6.98316) * cosine);
    return mix(f0, NXR_RENDER_PBR_F3(f90), grazing);
}

/**
 * @brief Evaluate the Fourier-domain sensor response of the Belcour/Barla model.
 * @param pathNm Optical path difference in nanometers.
 * @param phaseShift Wavelength-dependent phase shift.
 * @return Interference response in linear Rec. 709.
 */
float3 NxrFilmSensitivity(float pathNm, float3 phaseShift) {
    float phase = pathNm * 6.28318530718e-9;
    float phaseSq = phase * phase;
    float3 variance = float3(4.3278e9, 9.3046e9, 6.6121e9);
    float3 xyz = float3(5.4856e-13, 4.4201e-13, 5.2481e-13) *
                 sqrt(6.28318530718 * variance) *
                 exp(-phaseSq * variance) *
                 cos(phase * float3(1.6810e6, 1.7953e6, 2.2084e6) + phaseShift);
    xyz.x += (9.7470e-14 * sqrt(6.28318530718 * 4.5282e9)) *
             exp(-4.5282e9 * phaseSq) * cos(2.2399e6 * phase + phaseShift.x);
    xyz *= 1.0 / 1.0685e-7;
    // Convert CIE XYZ to the renderer's linear Rec. 709 working space.
    return float3(dot(xyz, float3(3.2404542, -1.5371385, -0.4985314)),
                  dot(xyz, float3(-0.9692660, 1.8760108, 0.0415560)),
                  dot(xyz, float3(0.0556434, -0.2040259, 1.0572252)));
}

/**
 * @brief Evaluate a dielectric film over a reflective substrate.
 * @param eta Film index of refraction.
 * @param cosine Cosine of the incident angle to the film normal.
 * @param thickness Film thickness in nanometers.
 * @param substrateF0 Substrate reflectance at normal incidence.
 * @return Thin-film Fresnel reflectance in linear RGB.
 */
float3 NxrThinFilm(float eta, float cosine, float thickness, float3 substrateF0) {
    // Snell's law determines both the phase distance and the second interface's Fresnel angle.
    eta = mix(1.0, eta, smoothstep(0.0, 0.03, thickness));
    float filmCosine = sqrt(max(0.0, 1.0 - (1.0 - cosine * cosine) / (eta * eta)));
    float filmRatio = (eta - 1.0) / (eta + 1.0);
    float surfaceR = NxrSchlick(NXR_RENDER_PBR_F3(filmRatio * filmRatio), 1.0, cosine).x;
    float3 amplitude = sqrt(clamp(substrateF0, NXR_RENDER_PBR_F3(0.0), NXR_RENDER_PBR_F3(0.9999)));
    float3 substrateEta = (1.0 + amplitude) / (1.0 - amplitude);
    float3 ratio = (substrateEta - eta) / (substrateEta + eta);
    float3 substrateR = NxrSchlick(ratio * ratio, 1.0, filmCosine);
    float pathNm = 2.0 * eta * thickness * filmCosine;
    // Each transition from lower to higher index reverses the reflected phase.
    float3 phase = 3.14159265359 * (1.0 + (1.0 - step(NXR_RENDER_PBR_F3(eta), substrateEta)));
    float transmitted = 1.0 - surfaceR;
    float3 cycle = clamp(surfaceR * substrateR, NXR_RENDER_PBR_F3(0.00001), NXR_RENDER_PBR_F3(0.9999));
    float3 root = sqrt(cycle);
    float3 dc = transmitted * transmitted * substrateR / (1.0 - cycle);
    float3 bounce = dc - transmitted;
    float3 harmonics = root * NxrFilmSensitivity(pathNm, phase) +
                       cycle * NxrFilmSensitivity(2.0 * pathNm, 2.0 * phase);
    return max(NXR_RENDER_PBR_F3(0.0), surfaceR + dc + 2.0 * bounce * harmonics);
}

/**
 * @brief Infer normal-incidence reflectance for the preintegrated GGX lookup.
 * @param fresnel Film reflectance at the viewing angle.
 * @param nv Cosine of the angle between the normal and view.
 * @return Effective normal-incidence reflectance.
 */
float3 NxrFilmF0(float3 fresnel, float nv) {
    // Invert Schlick at the view angle to reuse the preintegrated isotropic GGX response.
    float grazing = 1.0 - nv;
    float squared = grazing * grazing;
    float fc = min(squared * squared * grazing, 0.9999);
    return (fresnel - fc) / (1.0 - fc);
}

/**
 * @brief Restore film energy lost to multiple microfacet scattering.
 * @param f0 Normal-incidence film reflectance.
 * @param singleScatter Single-scattered reflectance from the integrated lobe.
 * @param ess Fraction of energy in the single-scattering lobe.
 * @return Additional reflected energy in linear RGB.
 */
float3 NxrFilmMultiScatter(float3 f0, float3 singleScatter, float ess) {
    float3 meanFresnel = f0 + (1.0 - f0) / 21.0;
    return (1.0 - ess) * singleScatter * meanFresnel /
           max(1.0 - (1.0 - ess) * meanFresnel, NXR_RENDER_PBR_F3(1e-6));
}

/**
 * @brief Read the strongest color channel for scalar attenuation.
 * @param color Linear RGB value.
 * @return Largest component of the input.
 */
float NxrMaxComponent(float3 color) {
    return max(color.r, max(color.g, color.b));
}

/**
 * @brief Evaluate Charlie's fiber distribution with the Neubelt masking term.
 * @param inverseAlpha Reciprocal of the sheen distribution's roughness parameter.
 * @param nl Cosine between the surface normal and light.
 * @param nv Cosine between the surface normal and view.
 * @param nh Cosine between the surface normal and half vector.
 * @return Direct sheen lobe weight.
 */
float NxrSheenBrdf(float inverseAlpha, float nl, float nv, float nh) {
    float sineSquared = max(1.0 - nh * nh, 0.0078125);
    float distribution = 0.5 * nxrInvPi * (2.0 + inverseAlpha) *
                         pow(sineSquared, 0.5 * inverseAlpha);
    float visibility = 0.25 / max(nl + nv - nl * nv, 0.25);
    return distribution * visibility;
}

/**
 * @brief Fit a curve for the hemisphere integral of the Charlie lobe.
 * @param roughness Authored sheen roughness.
 * @return Slope and offset used by the exponential albedo fit.
 */
float2 NxrSheenAlbedoCurve(float roughness) {
    // Fit the hemisphere integral of the Charlie lobe so the base layer loses the
    // energy reflected by the fibers. The coefficients are shared by all lights.
    float squared = roughness * roughness;
    float inverse = 1.0 / (roughness + 0.1);
    return float2(-1.9362 + 1.0678 * roughness + 0.4573 * squared - 0.8469 * inverse,
                  -0.6014 + 0.5538 * roughness - 0.4670 * squared - 0.1255 * inverse);
}

/**
 * @brief Evaluate the sheen energy that attenuates the underlying material.
 * @param curve Slope and offset of the integrated albedo fit.
 * @param cosine Cosine of the incident or outgoing angle to the normal.
 * @return Integrated sheen reflectance bounded by unity.
 */
float NxrSheenAlbedo(float2 curve, float cosine) {
    return min(exp(dot(curve, float2(cosine, 1.0))), 1.0);
}

/**
 * @brief Evaluate the isotropic GGX distribution and masking.
 * @param roughness Perceptual microfacet roughness.
 * @param nl Cosine between the surface normal and light.
 * @param nv Cosine between the surface normal and view.
 * @param nh Cosine between the surface normal and half vector.
 * @return Gross specular weight before Fresnel.
 */
float NxrGGX(float roughness, float nl, float nv, float nh) {
    // Correlated Smith visibility, multiplied by the isotropic GGX distribution.
    float alpha2 = roughness * roughness * roughness * roughness;
    float gv = nl * sqrt(alpha2 + (1.0 - alpha2) * nv * nv);
    float gl = nv * sqrt(alpha2 + (1.0 - alpha2) * nl * nl);
    float denominator = 1.0 + (alpha2 - 1.0) * nh * nh;
    return (nxrInvPi * alpha2) / (2.0 * max(gv + gl, 1e-6) * denominator * denominator);
}

/**
 * @brief Evaluate directional Smith masking and anisotropic GGX.
 * @param alpha Distribution roughness along the two tangent axes.
 * @param view Tangent-plane components of the view vector.
 * @param light Tangent-plane components of the light vector.
 * @param halfway Tangent-plane components of the half vector.
 * @param nl Cosine between the surface normal and light.
 * @param nv Cosine between the surface normal and view.
 * @param nh Cosine between the surface normal and half vector.
 * @return Anisotropic specular weight before Fresnel.
 */
float NxrAnisotropicGGX(float2 alpha, float2 view, float2 light, float2 halfway,
                        float nl, float nv, float nh) {
    float visibility = nl * length(float3(alpha * view, nv)) +
                       nv * length(float3(alpha * light, nl));
    float area = alpha.x * alpha.y;
    float3 projected = float3(alpha.yx * halfway, area * nh);
    float weight = area / max(dot(projected, projected), 1e-20);
    return (0.5 * nxrInvPi) * area * weight * weight / max(visibility, 1e-6);
}

)hlsl";

/**
 * @brief Evaluate reflected energy from the backend's filtered DFG coefficients.
 */
inline constexpr auto kD3D12PbrEnvironmentAlbedo = R"hlsl(
/**
 * @brief Filter an authored GGX lobe over the current pixel.
 * @param value Texture-modulated perceptual roughness.
 * @param footprint Largest normal change across the pixel.
 * @param highQuality Use slope-space filtering for the high-quality preset.
 * @return Filtered perceptual roughness in the supported range.
 */
float NxrFilteredRoughness(float value, float footprint, bool highQuality) {
    float authored = max(value, 0.045);
    if (!highQuality) {
        return min(authored + footprint, 1.0);
    }

    /*
     * A unit-width box filter has variance 1/12. Add the pixel footprint
     * to the squared GGX slope width before converting back to roughness.
     */
    float slope = authored * authored;
    return sqrt(sqrt(min(1.0, slope * slope + footprint * footprint / 12.0)));
}

/**
 * @brief Combine single and multiple scattering for environment lighting.
 * @param f0 Reflectance at normal incidence.
 * @param f90 Reflectance at grazing incidence.
 * @param dfg Prefiltered Fresnel coefficients sampled by the backend.
 * @param ess Fraction of energy in the single-scattering lobe.
 * @return Reflected energy used to attenuate the diffuse layer.
 */
float3 NxrAlbedo(float3 f0, float f90, float2 dfg, float ess) {
    /*
     * Evaluate each interface independently. The grazing factor affects
     * the split-sum term while the hemispherical Fresnel average approaches
     * unit reflectance at grazing incidence, as in the thin film integral.
     */
    float3 singleScatter = f0 * dfg.x + f90 * dfg.y;
    /*
     * The standard PSO omits the thin-film shader block. Keep its
     * environment integral self-contained for all vertex and pixel variants.
     */
    float3 average = f0 + (1.0 - f0) / 21.0;
    float3 residual = (1.0 - ess) * average;
    return singleScatter + singleScatter * residual / max(1.0 - residual, 1e-6);
}

)hlsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_PBR_SHADING_H
