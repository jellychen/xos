/**
 * @file lighting.h
 * @brief Native punctual, diffuse and GGX forward lighting for the D3D12 raster pipeline.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_LIGHTING_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_LIGHTING_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief HLSL surface bindings, deformed vertex entry point and shared normal projection.
 */
inline constexpr char kLitSurfaceShader[] = R"hlsl(
#ifndef NXR_RENDER_SUBSTRATE
static const float nxrInvPi = 0.3183098861837907;
#endif

cbuffer SurfaceMaterial : register(b1) {
    column_major float4x4 model;
    column_major float4x4 worldNormal;
    float4 emission;
    float4 surface;
    float4 specular;
    float4 materialRaster;
    float4 mapParameters;
    uint4 mapActive;
    uint4 opticalMapActive;
    float4 angleRows[12];
#if defined(NXR_RENDER_TRANSMISSION) || defined(NXR_RENDER_CLEARCOAT) || defined(NXR_RENDER_SUBSTRATE)
    float4 mapRows[16];
    float4 volumeParameters;
    float4 absorption;
    float4 modelScale;
#else
    float4 mapRows[12];
#endif
#ifdef NXR_RENDER_LIT_CUBE
    MaterialCubeRows classicCube;
#endif
#ifdef NXR_RENDER_MESH_DISPLACEMENT
#ifdef NXR_RENDER_LIT_HEIGHT_PADDING
    float4 unusedFragmentRows[NXR_RENDER_LIT_HEIGHT_PADDING];
#endif
    float4 normalHeight;
    float4 normalHeightUvX;
    float4 normalHeightUvY;
#endif
#if defined(NXR_RENDER_CLEARCOAT) || defined(NXR_RENDER_SUBSTRATE)
    float4 coatParameters;
    uint4 coatMaps;
    float4 coatRows[6];
#endif
#ifdef NXR_RENDER_SUBSTRATE
    float4 filmParameters;
    float4 sheenParameters;
    float4 scattering;
    float4 substrateRows[9];
    float4 substrateUvs[14];
#endif
};

Texture2D dfgMap : register(t1);
Texture2D normalMap : register(t12);
Texture2D propertyMap : register(t13);
Texture2D occlusionMap : register(t14);
Texture2D emissiveMap : register(t15);
Texture2D specularIntensityMap : register(t16);
Texture2D specularColorMap : register(t17);
SamplerState normalSampler : register(s8);
SamplerState propertySampler : register(s9);
SamplerState occlusionSampler : register(s10);
SamplerState emissiveSampler : register(s11);
SamplerState specularIntensitySampler : register(s12);
SamplerState specularColorSampler : register(s13);
#ifdef NXR_RENDER_TRANSMISSION
Texture2D transmissionMap : register(t18);
Texture2D thicknessMap : register(t19);
SamplerState transmissionSampler : register(s14);
SamplerState thicknessSampler : register(s15);
#endif
#ifdef NXR_RENDER_CLEARCOAT
Texture2D clearcoatMap : register(t21);
Texture2D clearcoatRoughnessMap : register(t22);
Texture2D clearcoatNormalMap : register(t23);
SamplerState clearcoatSampler : register(s3);
SamplerState clearcoatRoughnessSampler : register(s4);
SamplerState clearcoatNormalSampler : register(s5);
#endif

struct LitVarying {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float3 world : TEXCOORD1;
    float3 normal : TEXCOORD2;
    float4 uv01 : TEXCOORD3;
    float4 uv23 : TEXCOORD4;
    float4 tangent : TEXCOORD5;
    float3 bitangent : TEXCOORD6;
    float eyeDepth : TEXCOORD7;
    float3 generator : TEXCOORD10;
    float2 weights : TEXCOORD11;
    float4 layerColor : TEXCOORD12;
    float3 graphTangent : TEXCOORD13;
    float3 hashPosition : TEXCOORD8;
#ifdef NXR_RENDER_INSTANCED
    nointerpolation float3 instanceTint : TEXCOORD9;
#endif
    float4 color : COLOR;
};

float3 Unit(float3 value) {
    return value * rsqrt(max(dot(value,value),1e-20));
}

LitVarying LitVertex(float3 position : POSITION, float4 color : COLOR, float2 uv : TEXCOORD,
                     float2 uv1 : TEXCOORD1, float2 uv2 : TEXCOORD2, float2 uv3 : TEXCOORD3,
                     float3 normal : NORMAL, float4 tangent : TANGENT, uint index : SV_VertexID
#ifdef NXR_RENDER_INSTANCED
                     , uint instance : SV_InstanceID
#endif
                     ) {
    LitVarying result;
    float2 rest = position.xy - float2(worldNormal[3][0],worldNormal[3][1]);
    float2 radial = rest * float2(worldNormal[3][2],worldNormal[2][3]);
    uint corner = index % 3u;
    result.weights = float2(corner == 0u,corner == 1u);
    result.color = coverage.y > 0.0 ? color : 1.0;
    result.hashPosition = position;
#ifdef NXR_RENDER_INSTANCED
    const bool compact = coverage.z != 0.0;
    const uint offset = InstanceOffset(instance, compact);
#ifdef NXR_RENDER_DEFORM
    const uint2 morph = InstanceMorph(offset, compact);
    MorphVertex(index, morph.x, morph.y, position, normal, tangent.xyz, result.color);
#endif
#elif defined(NXR_RENDER_DEFORM)
    Deform(index,coverage.zw,position,normal,tangent.xyz,result.color);
#endif
    result.layerColor = result.color;
    if (worldNormal[1][3] != 0) result.color = 1.0;
#ifdef NXR_RENDER_MESH_DISPLACEMENT
    const float2 heightUv = TextureUv(float4(uv, uv1), float4(uv2, uv3),
                                      normalHeightUvX, normalHeightUvY);
    position = DisplaceVertex(position, normal, heightUv, normalHeight.xy);
#endif
    const float4 local = float4(position, 1);
#ifdef NXR_RENDER_INSTANCED
    const float4x4 vertexModel = InstanceModel(offset, compact);
    const float4x4 vertexNormal = InstanceNormal(offset, compact);
    result.position = InstanceClip(offset, compact, local,
                                   float3(transform[0][0], transform[1][0], transform[2][0]));
    result.instanceTint = InstanceTint(offset, compact);
#else
    const float4x4 vertexModel = model;
    const float4x4 vertexNormal = worldNormal;
    result.position = mul(transform,local);
#endif
    result.eyeDepth = result.position.w;
    result.world = mul(vertexModel,local).xyz;
    result.normal = Unit(mul(vertexNormal,float4(normal,0)).xyz);
    result.uv01 = float4(uv,uv1);
    result.uv23 = float4(uv2,uv3);
    result.uv = TextureUv(result.uv01,result.uv23,baseUvX,baseUvY);
    result.generator = mul(vertexModel,float4(-radial.y,radial.x,0,0)).xyz;
    result.graphTangent = Unit(mul(vertexNormal,float4(tangent.xyz,0)).xyz);
    result.tangent = float4(Unit(mul(vertexModel,float4(tangent.xyz,0)).xyz),
                             tangent.w * (materialRaster.z != 0 ? -1 : 1));
    result.bitangent = Unit(cross(result.normal,result.tangent.xyz))*result.tangent.w;
    return result;
}

float MaxChannel(float3 value) {
    return max(value.r,max(value.g,value.b));
}

float3 Schlick(float3 f0, float f90, float cosine) {
    float grazing = exp2((-5.55473*cosine - 6.98316)*cosine);
    return lerp(f0,f90.xxx,grazing);
}

float Ggx(float roughness, float nl, float nv, float nh) {
    float a2 = roughness*roughness*roughness*roughness;
    float gv = nl*sqrt(a2+(1-a2)*nv*nv);
    float gl = nv*sqrt(a2+(1-a2)*nl*nl);
    float d = 1+(a2-1)*nh*nh;
    return 0.3183098861837907*a2/(2*max(gv+gl,1e-6)*d*d);
}

float3 Irradiance(float3 normal) {
    float3 result = ambient.rgb;
    if (ambient.w > 0.0) {
        result += gradient[0].rgb*normal.x + gradient[1].rgb*normal.y + gradient[2].rgb*normal.z;
        if (ambient.w > 1.0) {
            result += curvature[0].rgb*(normal.x*normal.y) +
                      curvature[1].rgb*(normal.y*normal.z) +
                      curvature[2].rgb*(normal.z*normal.z) +
                      curvature[3].rgb*(normal.x*normal.z) +
                      curvature[4].rgb*(normal.x*normal.x-normal.y*normal.y);
        }
    }
    return result;
}

float2 MaterialUv(LitVarying input, uint slot) {
    return TextureUv(input.uv01,input.uv23,mapRows[2*slot],mapRows[2*slot+1]);
}

/*
 * Recover the cotangent axes and their common scale from the active UV chart.
 * The input raster Y increases downward while tangent-space Y increases upward.
 */
float DeriveTangentFrame(LitVarying input, float3 n, float2 uv,
                         out float3 tangent, out float3 bitangent) {
    const float3 x = cross(-RasterYSign()*ddy(input.world),n);
    const float3 y = cross(n,ddx(input.world));
    const float2 du = ddx(uv), dv = RasterYSign()*ddy(uv);
    tangent = x*du.x-y*dv.x;
    bitangent = x*du.y-y*dv.y;
    return rsqrt(max(max(dot(tangent,tangent),dot(bitangent,bitangent)),1e-20));
}

float3 MapTangentNormal(LitVarying input, float3 n, float face, float2 uv, float3 mapped,
                        bool coating) {
    if (abs(input.tangent.w) > 0.5) {
        return Unit((Unit(input.tangent.xyz)*mapped.x + Unit(input.bitangent)*mapped.y)*face +
                    n*mapped.z);
    }

    float3 t, b;
    const float scale = DeriveTangentFrame(input,n,uv,t,b);
    /*
     * glTF coating normals use an upward tangent-space Y. The loader already adjusts
     * the base normal-map scale for derivative frames, so only the coating reverses it here.
     */
    if (coating) mapped.y = -mapped.y;
    return Unit((t*mapped.x+b*mapped.y)*(scale*face)+n*mapped.z);
}

float3 ApplyNormalMap(LitVarying input, float3 n, float face, float2 uv, float3 mapped, float4 settings) {
    if (settings.w == 1) return Unit(mul(worldNormal,float4(mapped,0)).xyz)*face;
    if (settings.w == 3) mapped.z = lerp(1.0, mapped.z, saturate(settings.x));
    mapped.xy *= settings.xy;
    if (settings.w == 3 && abs(input.tangent.w) <= 0.5) {
        float2 du = ddx_fine(uv), dv = ddy_fine(uv);
        float3 dx = ddx_fine(input.world), dy = ddy_fine(input.world);
        float orientation = sign(du.x * dv.y - du.y * dv.x);
        float3 axis = (dx * dv.y - dy * du.y) * orientation;
        axis -= n * dot(n, axis);
        if (dot(axis, axis) <= 1e-20) return n;
        float3 t = Unit(axis);
        float3 b = cross(n * face, t);
        b *= sign(dot(b, (dy * du.x - dx * dv.x) * orientation));
        return Unit(n * mapped.z + (t * mapped.x + b * mapped.y) * face);
    }
    return MapTangentNormal(input,n,face,uv,mapped,false);
}

/*
 * Project the height differences onto the local surface. Explicit gradients
 * keep all three height taps on the same mip level and only change the
 * fragment normal, leaving the depth and geometry intact.
 */
float3 BumpMappedNormal(LitVarying input, float3 normal, float face, float2 uv,
                        Texture2D heightMap, SamplerState heightSampler) {
    if (mapParameters.x == 0.0) {
        return normal;
    }
    const float2 du = ddx_fine(uv), dv = RasterYSign()*ddy_fine(uv);
    const float height = heightMap.SampleGrad(heightSampler, uv, du, dv).r;
    const float2 gradient = float2(heightMap.SampleGrad(heightSampler, uv + du, du, dv).r,
                                   heightMap.SampleGrad(heightSampler, uv - dv, du, dv).r) - height;
    const float3 dx = Unit(ddx_fine(input.world));
    const float3 dy = Unit(-RasterYSign()*ddy_fine(input.world));
    const float3 x = cross(dy, normal);
    const float3 y = cross(normal, dx);
    const float determinant = dot(dx, x) * face;
    const float3 perturbation = gradient.x * x + gradient.y * y;
    return abs(determinant) > 1e-7
        ? Unit(abs(determinant) * normal - sign(determinant) * mapParameters.x * perturbation)
        : normal;
}

float3 ApplyNormalMap(LitVarying input, float3 n, float face, float2 uv, float3 mapped) {
    return ApplyNormalMap(input,n,face,uv,mapped,mapParameters);
}

float3 ResolveNormalTexel(LitVarying input, float3 n, float face, float2 uv,
                          float4 encoded, float4 settings) {
    if (settings.w == 4) {
        // The packed height partials are per unit UV, independent of the viewport.
        const float2 slopes = (encoded.rg * 65280 + encoded.ba * 255 - 32768) * settings.y;
        const float3 dx = ddx_fine(input.world);
        const float3 rx = cross(ddy_fine(input.world), n);
        const float3 ry = cross(n, dx);
        const float3 offset = rx * dot(slopes, ddx_fine(uv)) + ry * dot(slopes, ddy_fine(uv));
        const float area = dot(dx, rx);
        if (abs(area) <= 1e-20) return n;
        return Unit(lerp(n, Unit(n - offset * (face / area)), settings.x));
    }
    const float3 mapped = encoded.xyz*2-1;
    return ApplyNormalMap(input,n,face,uv,mapped,settings);
}

float3 SurfaceNormal(LitVarying input, float3 n, float face) {
    if (mapActive.x == 0) return n;
    const float2 uv = MaterialUv(input,0);
    if (mapParameters.w == 2.0) {
        return BumpMappedNormal(input, n, face, uv, normalMap, normalSampler);
    }
    const float4 encoded = normalMap.Sample(normalSampler, uv);
    return ResolveNormalTexel(input,n,face,uv,encoded,mapParameters);
}

/*
 * Instanced draws receive RGB from the placement record and retain the material's
 * original alpha. Other draws use the full authored tint.
 */
float4 LitBaseColor(LitVarying input, float4 texel) {
#ifdef NXR_RENDER_INSTANCED
    return float4(input.instanceTint, tint.a) * input.color * texel;
#else
    return tint * input.color * texel;
#endif
}

/*
 * Preserve front and back face orientation when a filled model reverses winding.
 * A mirrored wireframe keeps the line's front face and only flips its tangent basis.
 * Flat and missing normals use the screen-oriented geometric derivative.
 */
float LitFaceSign(bool front) {
    /*
     * Reflecting the viewport inverts triangle winding. A line has no winding,
     * so its interpolated normals keep their original orientation.
     */
    if (materialRaster.y < 0.0) return 1.0;
    /*
     * PipelineKey folds winding into the cull side. SV_IsFrontFace still
     * reports physical raster orientation after the bottom-up projection.
     */
    return (front == (materialRaster.z <= 0.0) ? 1.0 : -1.0) * RasterYSign();
}

bool LitFlatNormal(LitVarying input) {
    return materialRaster.y > 0.0 || dot(input.normal, input.normal) <= 1e-20;
}

float3 LitGeometricNormal(LitVarying input, float face, bool flat) {
    return flat ? Unit(cross(ddx(input.world), -RasterYSign()*ddy(input.world))) : Unit(input.normal) * face;
}

#ifdef NXR_RENDER_CLEARCOAT
float2 CoatUv(LitVarying input, uint slot) {
    return TextureUv(input.uv01,input.uv23,coatRows[2*slot],coatRows[2*slot+1]);
}
#endif

#ifdef NXR_RENDER_SUBSTRATE
/*
 * Read the authored channel and transform of one optional substrate map. Regions
 * with zero extent have no map and return neutral color for the material factor.
 */
float4 SubstrateSample(LitVarying input, uint slot) {
    const float4 region = substrateRows[slot];
    if (region.z <= 0) return 1;
    const float2 uv = TextureUv(input.uv01,input.uv23,
                               substrateUvs[2*slot],substrateUvs[2*slot+1]);
    /*
     * A native pair retains both source mip chains and independent UVs.
     * The offset is uniform across the draw, preserving implicit derivatives.
     */
    if (region.x < 0) {
        return pairedSubstrateMap.Sample(substrateSampler, uv);
    }
    return NxrDataSample(uv,region,int(substrateRows[7].x),
                         int(substrateRows[7+(slot+1)/4][(slot+1)%4]));
}

/*
 * Preserve the authored brush frame even when the surface normal is perturbed.
 * A degenerate chart has no reliable direction and keeps isotropic reflection.
 */
float AnisotropyFrame(LitVarying input, float3 geometricNormal, float face,
                      out float3 tangent, out float3 bitangent) {
    tangent = 0;
    bitangent = 0;
    float strength = scattering.z;
    if (strength <= 0.0) {
        return 0.0;
    }

    float2 brush = scattering.xy / strength;
    if (substrateRows[0].z > 0.0) {
        /*
         * RG encodes direction and B scales strength. Opposite directions can
         * cancel inside a bilinear sample, so retain the uniform angle there.
         */
        const float3 sampleValue = SubstrateSample(input, 0).rgb;
        const float2 rg = sampleValue.rg * 2.0 - 1.0;
        const float lengthSquared = dot(rg, rg);
        const float2 direction = lengthSquared > 1e-20 ? rg * rsqrt(lengthSquared) : float2(1, 0);
        brush = brush.x * direction + brush.y * float2(-direction.y, direction.x);
        strength *= sampleValue.b;
    }
    float3 t, b;
    if (abs(input.tangent.w) > 0.5) {
        t = Unit(input.tangent.xyz) * face;
        b = Unit(input.bitangent) * face;
    } else {
        /*
         * For models without tangents, prefer the tangent-space base normal map's
         * chart, then the coat normal chart, then the primary mesh coordinates.
         */
        float2 uv = input.uv01.xy;
        if (mapActive.x > 0 && (mapParameters.w == 0 || mapParameters.w == 3)) {
            uv = MaterialUv(input, 0);
        }
#ifdef NXR_RENDER_CLEARCOAT
        else if (coatMaps.z != 0) {
            uv = CoatUv(input, 2);
        }
#endif
        const float scale = DeriveTangentFrame(input, geometricNormal, uv, t, b);
        t *= scale * face;
        b *= scale * face;
    }
    tangent = t * brush.x + b * brush.y;
    bitangent = b * brush.x - t * brush.y;
    return max(dot(t, t), dot(b, b)) >= 1e-12 ? strength : 0.0;
}
#endif

float2 Dfg(float roughness, float nv) {
    const float4 digits = dfgMap.SampleLevel(linearClamp,float2(roughness,nv),0);
    return digits.rb+digits.ga/255.0;
}
)hlsl";

/**
 * @brief Native forward lighting, material coverage and HDR output.
 */
inline constexpr char kLitShader[] = R"hlsl(
/**
 * @brief Calculate a channel gain from a front or back dielectric interface.
 * @param row Row of the channel's normal and curve code.
 * @param normal Oriented world normal.
 * @param view Direction to the eye.
 * @param face Winding sign after the mesh transform.
 * @return Interpolated linear signal, or a unit gain for absent channels.
 */
float3 LitViewResponse(uint row, float3 normal, float3 view, float face) {
    const float4 curve = angleRows[row];
    if (curve.w == 0) {
        return 1.0;
    }
    const float4 lo = angleRows[row + 1];
    const float3 hi = angleRows[row + 2].rgb;
    const float c = abs(dot(lo.w > 0 ? Unit(curve.xyz) : normal, view));
    if (curve.w < 0) {
        const float exponent = -1 - curve.w;
        return exponent > 0 ? lerp(hi, lo.rgb, pow(c, exponent)) : lo.rgb;
    }
    const float ior = face < 0 ? rcp(curve.w) : curve.w;
    const float projection = ior * ior - 1 + c * c;
    if (projection <= 0) {
        return hi;
    }
    const float2 cosines = float2(c, c * ior * ior);
    const float t = sqrt(projection);
    const float2 amplitudes = (cosines - t) / (cosines + t);
    return lerp(lo.rgb, hi, 0.5 * dot(amplitudes, amplitudes));
}

float4 ShadeLit(LitVarying input, float4 texel, bool front, float clipCoverage,
                float mappedCoverage NXR_RENDER_GUIDE_PARAMETERS) {
    float4 base = LitBaseColor(input, texel);
    const float3 authored = input.normal;
    const bool flat = LitFlatNormal(input);
    const float face = LitFaceSign(front);
    const float3 geometricNormal = LitGeometricNormal(input, face, flat);
#if defined(NXR_RENDER_AO_GUIDE) || defined(NXR_RENDER_GI_GUIDE) || defined(NXR_RENDER_SSR_GUIDE)
    ambient = 0.0;
    diffuseGuide = 0.0;
    specularGuide = 0.0;
#endif
#ifdef NXR_RENDER_SHADOW_RECEIVER
#if defined(NXR_RENDER_AO_GUIDE) || defined(NXR_RENDER_GI_GUIDE) || defined(NXR_RENDER_SSR_GUIDE)
    guide = float4(0.0, 0.0, 0.0, 1.0);
#endif
    /*
     * Retain the receiver's depth policy even outside a shadow. The complement of
     * combined light visibility controls opacity independently of light color and energy.
     */
#ifdef NXR_RENDER_USE_SHADOWS
    const float2 pixel = float2(input.position.x,shadowData.raster.x-ViewPosition(input.position).y);
    float visibility = 1.0;
    [loop]
    for (int i = 0; i < min(int(camera.w),NXR_RENDER_MAX_LIGHTS); ++i) {
        visibility *= NxrShadowVisibility(i,input.world,geometricNormal,lights[i].xyz,pixel);
    }
#ifdef NXR_RENDER_RECT_AREA
    /*
     * Rectangle slots grow backwards. Shadow-only receivers use the same
     * finite-light and environment filters as the forward material.
     */
    float areaCount = environment.w;
    int rectangles = int(areaCount < 0.0 ? -areaCount - 1.0 : areaCount);
    int keys = int(gradient[1].w);
    for (int offset = 0; offset < rectangles + keys; ++offset) {
        int slot = offset < rectangles ? NXR_RENDER_MAX_LIGHTS - 1 - offset :
            int(camera.w) + offset - rectangles;
        if (shadowData.lights[slot].x > 0.0) {
            visibility *= NxrAreaVisibility(NXR_RENDER_SHADOW_ARGUMENTS slot, input.world, geometricNormal);
        }
    }
#endif
    /*
     * The projected clip planes supply fractional coverage at an MSAA edge. Apply it
     * to both the premultiplied tint and the alpha consumed by the sample mask.
     */
    const float alpha = materialRaster.x * (1.0 - visibility) * clipCoverage;
    const float4 color = SceneOutput(float4(tint.rgb*alpha,alpha));
    return ApplySceneFog(color,input.position,input.eyeDepth,baseUvY.w > 0.0);
#else
    return 0;
#endif
#else
    /*
     * Use the same coverage before lighting and in the final sample output.
     * Hashed surfaces reject a fragment before evaluating extra lobes and lights.
     */
    const bool toCoverage = kAlphaToCoverage;
    float coveredAlpha = 1.0;
    const float authoredAlpha = base.a * materialRaster.x * clipCoverage;
#ifdef NXR_RENDER_ALPHA_HASH
    coveredAlpha = mappedCoverage >= 0.0 ? mappedCoverage
        : toCoverage ? AlphaCoverage(authoredAlpha, emission.w) : authoredAlpha;
    if (!toCoverage) {
        clip(coveredAlpha - emission.w);
    }
    clip(coveredAlpha - AlphaHashThreshold(input.hashPosition));
#else
    if (toCoverage) {
        coveredAlpha = mappedCoverage >= 0.0 ? mappedCoverage : AlphaCoverage(authoredAlpha, emission.w);
    }
#endif
    float3 view = eyeDirection.w > 0 ? eyeDirection.xyz : Unit(camera.xyz - input.world);
    const bool noFog = baseUvY.w > 0.0;
#ifdef NXR_RENDER_CLOSURE_PROGRAM
    const bool layered = angleRows[0].w == -0.75;
    const bool singleProgram = angleRows[0].w == -0.875;
    const uint count = layered ? uint(angleRows[0].x) : 1u;
    const float3 rootTint = base.rgb;
    float3 accumulated = 0;
    float3 glowSum = 0;
    float xi = 0;
    if (layered) {
        // Mirrored captures reverse raster Y. Keep the tile fixed to the logical view.
        uint2 pixel = uint2(ViewPosition(input.position).xy);
        uint bottom = uint(round(2.0 / abs(clipViewport.y))) - 1u - pixel.y;
        float rank = specularColorMap.Load(int3(pixel.x & 63u, bottom & 63u, 0)).a;
        xi = frac(rank + 1.0/3.0);
    }
    float4 baseLobe = 0, specLobe = 0, coatLobe = 0;
    bool refractedBase = false;
    float4 baseIncoming = float4(0,0,0,xi);
    float4 specIncoming = baseIncoming, coatIncoming = baseIncoming;
    float4 sphereLobe = 0, sphereIncoming = baseIncoming;
    bool nextCoat = false;
    float coverageLoss = 0;
    float portalPass = 0;
    float holdout = 0;
    float3 totalAmbient = 0, totalDiffuse = 0, totalSpecular = 0;
    float4 primaryGuide = float4(geometricNormal,1);
    float dominant = -1;
    const float travel = length(camera.xyz - input.world);
    ClosureCoordinates fields;
    fields.cameraPosition = mul(worldToView, float4(input.world, 1)).xyz * float3(1, 1, -1);
    fields.worldPosition = input.world;
    fields.smoothNormal = geometricNormal;
    float3 planeAxis = Unit(cross(ddx(input.world), ddy(input.world)));
    fields.primitiveNormal = dot(planeAxis, view) < 0 ? -planeAxis : planeAxis;
    fields.incoming = view;
    fields.radial = input.generator;
    fields.parametric = float3(input.weights, 1 - input.weights.x - input.weights.y);
    fields.wireDx = ddx(fields.parametric);
    fields.wireDy = ddy(fields.parametric);
    fields.surfaceDx = ddx(input.world);
    fields.surfaceDy = ddy(input.world);
    fields.layerColor = input.layerColor;
    fields.layer = worldNormal[1][3];
    fields.uvTangent = float4(input.graphTangent,input.tangent.w);
    fields.restPosition = input.hashPosition;
    fields.uv01 = input.uv01;
    fields.uv23 = input.uv23;
    fields.dx01 = ddx_fine(input.uv01);
    fields.dy01 = ddy_fine(input.uv01);
    fields.dx23 = ddx_fine(input.uv23);
    fields.dy23 = ddy_fine(input.uv23);

    /*
     * The shared graph uses the unperturbed frame once per fragment. Single
     * programs start at their own channel headers and have no layer table.
     */
    float closureLanes[16] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0
    };
    if (layered) {
        const float4 header = ClosureRow(0u);
        if (header.z > 0.0) {
            ClosureSignal(uint(header.y), uint(header.z), abs(dot(geometricNormal, view)),
                          face, travel, fields, closureLanes);
        }
    }
    [loop]
    for (uint branchIndex = 0; branchIndex < count; ++branchIndex) {
        float branchWeight = 1.0;
        uint gainOffset = 0u;
#endif
    float4 lobe = surface;
    float4 lobeSpecular = specular;
    float3 lobeEmission = emission.rgb;
    float3 normal = SurfaceNormal(input,geometricNormal,face);
    float4 branchProperties = 1;
#ifdef NXR_RENDER_TRANSMISSION
    float4 lobeVolume = volumeParameters;
#endif
#ifdef NXR_RENDER_CLOSURE_PROGRAM
    if (layered) {
        const float4 link = ClosureRow(1u + branchIndex);
        branchWeight = link.x;
        if (link.z == -1.0) {
            branchWeight = closureLanes[uint(link.y)];
        } else if (link.z > 0) {
            branchWeight = ClosureSignal(uint(link.y), uint(link.z), abs(dot(geometricNormal, view)),
                                         face, travel, fields, closureLanes).r;
        }
        const uint record = uint(link.w);
        const float4 color = ClosureRow(record);
        const float4 light = ClosureRow(record + 1);
        const float4 settings = ClosureRow(record + 2);
        const uint4 maps = uint4(ClosureRow(record + 3));
        float2 uv;
        base.rgb = rootTint * color.rgb * ClosureMap(maps.x,fields,uv).rgb;
        lobeEmission = light.rgb * ClosureMap(maps.y,fields,uv).rgb;
        branchProperties = ClosureMap(maps.w,fields,uv);
        if (maps.z) {
            const float4 sampleValue = ClosureMap(maps.z,fields,uv);
            const float space = settings.z < 2 ? settings.z : settings.z + 1;
            normal = ResolveNormalTexel(input, geometricNormal, face, uv, sampleValue,
                                        float4(settings.xy,0,space));
        }
        lobe = float4(color.w,light.w,ClosureRow(record + 4).x,-1);
        if (settings.w < 0) {
            const uint start = uint(-settings.w) - 1u;
            const float4 spec = ClosureRow(start);
            const float4 controls = ClosureRow(start+1u);
            float amplitude = 1 - 2 / (1 + controls.x);
            lobe.zw = float2(amplitude*amplitude,-1-spec.w);
            lobeSpecular = float4(spec.xyz,controls.z);
            /*
             * Bit zero enables response rows. Bit one inserts the volume
             * tint between the optical controls and that response.
             */
            const uint responseFlags = uint(controls.w);
            if (responseFlags & 1u) gainOffset = start + 2u + (responseFlags >> 1u);
#ifdef NXR_RENDER_TRANSMISSION
            lobeVolume = float4(controls.y,0,controls.x,0);
#endif
        } else {
            lobeSpecular = 1;
            if (settings.w > 0) gainOffset = uint(settings.w)-1u;
        }
    }
#endif
#ifdef NXR_RENDER_TOON
    const bool standard = false;
    const bool phong = false;
#elif defined(NXR_RENDER_LIT_CUBE)
    const bool standard = false;
    const bool phong = lobe.w == 2;
#else
    const bool standard = lobe.w < 0;
    const bool phong = lobe.w == 2;
#endif
    float variance = 0;
    if (standard) {
        /*
         * Use the current pixel's horizontal and vertical pairs. Comparing already
         * oriented normals lets a coarse MSAA helper lane flip the sign and produces
         * excessive roughness. Normalize both raw normals on each axis before the
         * view-space difference, matching the per-primitive estimate in Metal.
         */
        const float3 normalDx = ddx_fine(authored);
        const float3 normalDy = ddy_fine(authored);
        if (!flat) {
            const float2 lane = 1-2*float2(uint2(input.position.xy)&1);
            const float3 center = geometricNormal*face;
            const float3 differenceX = Unit(authored+lane.x*normalDx)-center;
            const float3 differenceY = Unit(authored+lane.y*normalDy)-center;
            variance = MaxChannel(max(abs(mul(worldToView,float4(differenceX,0)).xyz),
                                      abs(mul(worldToView,float4(differenceY,0)).xyz)));
        }
    }
#ifdef NXR_RENDER_TOON
    const float4 properties = 1.0;
#else
    const float4 properties = mapActive.y > 0 ? propertyMap.Sample(propertySampler,MaterialUv(input,1)) : branchProperties;
#endif
    /*
     * Decode the complete negative tag before evaluating the optional
     * lobes. Both a single material and a layered record carry this tag.
     */
    const int model = standard ? int(-lobe.w) - 1 : 0;
    float3 viewEmission = 1.0;
    float2 viewProperties = 1.0;
#ifdef NXR_RENDER_CLOSURE_PROGRAM
    if (layered || singleProgram) {
        if (gainOffset || singleProgram) {
            base.rgb *= ClosureGain(gainOffset, normal, view, face, travel, fields, closureLanes);
            if (model != 17) {
                viewEmission = ClosureGain(gainOffset + 3u, normal, view, face, travel,
                                           fields, closureLanes);
                viewProperties.x = ClosureGain(gainOffset + 6u, normal, view, face, travel,
                                               fields, closureLanes).x;
                viewProperties.y = ClosureGain(gainOffset + 9u, normal, view, face, travel,
                                               fields, closureLanes).x;
                /*
                 * Leave incidence and source geometry unchanged for all
                 * gains. Only a texture-backed response has storage for
                 * the signed world normal after the fixed channel rows.
                 */
                const uint normalRows = uint(ClosureRow(gainOffset + 2u).w);
                if (normalRows) {
                    const float3 linked = ClosureSignal(gainOffset + 12u, normalRows,
                        abs(dot(fields.smoothNormal, view)), face, travel, fields, closureLanes);
                    const float squared = dot(linked, linked);
                    if (squared > 0 && isfinite(squared) && dot(linked, fields.primitiveNormal) > 0 &&
                        dot(linked, view) > 0) {
                        normal = linked * rsqrt(squared);
                    }
                }
            }
        }
    } else
#endif
    if (standard) {
        base.rgb *= LitViewResponse(0, normal, view, face);
        if (model != 17) {
            viewEmission = LitViewResponse(3, normal, view, face);
            viewProperties.x = LitViewResponse(6, normal, view, face).r;
            viewProperties.y = LitViewResponse(9, normal, view, face).r;
        }
    }
#ifdef NXR_RENDER_CLOSURE_PROGRAM
    if (model == 17) {
        /*
         * Portals pass a scalar fraction of the destination pixel. The
         * remaining branches alone contribute to lighting and glow.
         */
        const float3 portalColor = max(base.rgb, 0.0);
        portalPass += branchWeight * ((portalColor.r + portalColor.g + portalColor.b) / 3.0);
        continue;
    }
#endif
    float nv = saturate(dot(normal,view));
    float metal = saturate(lobe.y * properties.b * viewProperties.y);
    const bool highQuality = gradient[0].w > 0;
    float roughness = NxrFilteredRoughness(lobe.x * properties.g * viewProperties.x, variance, highQuality);
    float occlusion = mapActive.z > 0
        ? lerp(1,occlusionMap.Sample(occlusionSampler,MaterialUv(input,2)).r,mapParameters.z)
        : 1;
    const float4 envRotation = float4(environment.yz, captureLow.w, captureHigh.w);
#ifdef NXR_RENDER_CLEARCOAT
    /*
     * The air-to-coating interface has a fixed dielectric F0 of 0.04. Derive the layer
     * independently of the substrate so a normal map on one surface cannot affect both.
     */
    float coatWeight = coatParameters.x;
    if (coatMaps.x != 0) {
        coatWeight *= clearcoatMap.Sample(clearcoatSampler,CoatUv(input,0)).r;
    }
    coatWeight = saturate(coatWeight);
    float coatRoughness = coatParameters.y;
    if (coatMaps.y != 0) {
        coatRoughness *= clearcoatRoughnessMap.Sample(clearcoatRoughnessSampler,CoatUv(input,1)).g;
    }
    coatRoughness = NxrFilteredRoughness(coatRoughness, variance, highQuality);
    float3 coatNormal = geometricNormal;
    if (coatMaps.z != 0) {
        const float2 uv = CoatUv(input,2);
        float3 mapped = clearcoatNormalMap.Sample(clearcoatNormalSampler,uv).xyz*2-1;
        mapped.xy *= coatParameters.zw;
        coatNormal = MapTangentNormal(input,geometricNormal,face,uv,mapped,true);
    }
    const float coatNv = saturate(dot(coatNormal,view));
    const float coatTransmittance = 1-coatWeight*Schlick((float3)0.04,1,coatNv).x;
    float3 coatRadiance = 0;
    if (environment.x > 0 && coatWeight > 0) {
        const float alpha = coatRoughness*coatRoughness;
        const float3 ray = Unit(lerp(reflect(-view,coatNormal),coatNormal,alpha*alpha));
        const float3 projected = BoxProjected(ray,input.world,captureOrigin,captureLow.xyz,captureHigh.xyz);
        const float2 coatDfg = Dfg(coatRoughness,coatNv);
        const EnvLayout atlas = AtlasLayout(imageExtents.xy,environment.w < 0);
        coatRadiance = environment.x*(0.04*coatDfg.x+coatDfg.y)*occlusion*
            EnvironmentRadiance(projected,coatRoughness,envRotation,atlas);
    }
#endif
    float3 diffuse = base.rgb * (1-metal) * nxrInvPi;
    float dielectricF90 = lobeSpecular.a;
    float3 specularTint = lobeSpecular.rgb;
    if (standard) {
        if (opticalMapActive.x != 0) {
            dielectricF90 *= specularIntensityMap.Sample(specularIntensitySampler,MaterialUv(input,4)).a;
        }
        if (opticalMapActive.y != 0) {
            specularTint *= specularColorMap.Sample(specularColorSampler,MaterialUv(input,5)).rgb;
        }
    }
    float3 dielectric = saturate(lobe.z*specularTint)*dielectricF90;
    float3 f0 = standard ? lerp(dielectric,base.rgb,metal) : lobeSpecular.rgb;
    float f90 = standard ? lerp(dielectricF90,1,metal) : 1;
    float transmission = 0;
    float opticalAlpha = 1;
#ifdef NXR_RENDER_TRANSMISSION
    transmission = lobeVolume.x;
    if (opticalMapActive.z != 0) {
        transmission *= transmissionMap.Sample(transmissionSampler,MaterialUv(input,6)).r;
    }
    transmission = saturate(transmission);
    float thickness = lobeVolume.y;
    if (opticalMapActive.w != 0) {
        thickness *= thicknessMap.Sample(thicknessSampler,MaterialUv(input,7)).g;
    }
#endif
    const bool spherical = model == 8;
#ifdef NXR_RENDER_CLOSURE_PROGRAM
    if (model == 13) holdout += branchWeight;
#else
    const float holdout = model == 13 ? 1.0 : 0.0;
#endif
    const int code = spherical || model == 13 ? 4 : model;
    const bool graph = code > 0;
    const bool graphTransmission = graph && transmission > 0;
    const bool glass = code == 3 || code == 7;
    const bool optical = glass || code == 9;
#ifdef NXR_RENDER_TRANSMISSION
    /*
     * The blue gain remains metallic on Principled. The graph table uses
     * spherical thickness for transmission, while a single surface may
     * explicitly disable thickness at a mapped texel.
     */
    bool hasThickness = thickness > 0;
#ifdef NXR_RENDER_CLOSURE_PROGRAM
    hasThickness = hasThickness || layered;
#endif
    const bool boundary = optical || (graphTransmission && (code == 2 || code == 6) && hasThickness);
    const float surfaceIor = optical ? max(1e-5, lobeVolume.z * properties.b * viewProperties.y) : lobeVolume.z;
    if (glass) {
        roughness = saturate(lobe.x * properties.g * viewProperties.x);
    }
#else
    const bool boundary = optical;
#endif
#ifdef NXR_RENDER_RECT_AREA
    float3 tableValue = -1;
#ifdef NXR_RENDER_TRANSMISSION
    if (glass) tableValue.xy = NxrGlassIntegral(surfaceIor, nv, roughness, code == 3);
#endif
    bool useGrid = (code == 2 || code == 6) && opticalMapActive.y == 0;
#ifdef NXR_RENDER_CLOSURE_PROGRAM
    useGrid = useGrid || (layered && graph && !glass && code != 4 && code != 9);
#endif
    if (useGrid) {
        const float2 uvLut = (float2(roughness, sqrt(saturate(1 - nv))) * 63 + 0.5) / float2(64, 1088);
        tableValue = specularColorMap.SampleLevel(specularColorSampler, uvLut, 0).rgb;
    }
    NxrGraphLight weights = NxrGraphWeights(code, base.rgb, metal, roughness, nv,
        lobe.z, dielectricF90, specularTint, transmission, tableValue);
    const float3 reflectedWeight = weights.reflection;
    /*
     * Use the root volume for all transmitting leaves, including sky reads.
     */
    float3 transmittedWeight = weights.transmission;
#ifdef NXR_RENDER_TRANSMISSION
    if (graphTransmission && volumeParameters.w < 0) {
        transmittedWeight *= boundary ? sqrt(absorption.rgb) : absorption.rgb;
    }
#endif
    const float diffuseWeight = weights.diffuse;
#else
    const float3 reflectedWeight = 0;
    const float3 transmittedWeight = 0;
    const float diffuseWeight = 1;
#endif
#ifdef NXR_RENDER_TRANSMISSION
    float opticalIndex = max(1e-5, surfaceIor);
    if (boundary) {
        const float packedIndex = round(1023 * (opticalIndex > 1 ?
            1 - 0.5 / opticalIndex : 0.5 * opticalIndex)) / 1023;
        opticalIndex = packedIndex > 0.5 ? 0.5 / max(1 - packedIndex, 1e-6) : 2 * packedIndex;
        if (optical) {
            roughness = round(saturate(lobe.x * properties.g * viewProperties.x) * 1023) / 1023;
        }
    }
    const float eta = rcp(max(1e-5, opticalIndex));
    const float spread2 = eta <= 1 ? 1-eta : saturate(1-opticalIndex)*0.64;
    const float transmissionWidth = boundary ?
        asfloat(0x1fbd1df5u + (asuint(spread2) >> 1)) : sqrt(spread2);
    const float limit = refractionMax[1].w;
    const bool throughSky = graphTransmission && limit >= 0 &&
        -mul(worldToView, float4(input.world, 1)).z >= limit;
#endif
    const float3 ambientLight = Irradiance(spherical ? float3(0,0,0) : normal);
    float3 response = diffuse * ambientLight * (occlusion*(1-transmission));
#ifdef NXR_RENDER_AO_GUIDE
    float3 ambientDiffuse;
#endif
    float3 compensation = 1;
    float3 broadReflection = 0;
#ifdef NXR_RENDER_SUBSTRATE
    /*
     * Retain these values across the ambient and punctual stages. The compiler strips
     * the entire optional path from materials that have neither of these layers.
     */
    float filmCoverage = 0;
    float3 filmFresnel = 0;
    float3 sheenColor = 0;
    float2 sheenCurve = 0;
    float sheenViewAlbedo = 0;
    float sheenInverseAlpha = 0;
    float sheenStrength = 0;
    float3 brushTangent, brushBitangent;
    const float anisotropy = AnisotropyFrame(input, geometricNormal, face, brushTangent, brushBitangent);
    const float2 brushView = float2(dot(brushTangent, view), dot(brushBitangent, view));
    const float alphaB = roughness * roughness;
    const float2 brushAlpha = float2(lerp(alphaB, 1.0, anisotropy * anisotropy), alphaB);
    float roughDiffuse = 0;
    float diffuseNorm = 1;
    float3 diffuseSingle = 0;
    float3 diffuseMultiple = 0;
    float3 indirectDiffuse = spherical ? base.rgb * diffuse : diffuse;
    if (!graph && scattering.w > 0.0) {
        roughDiffuse = saturate(scattering.w * SubstrateSample(input, 5).r);
        if (roughDiffuse > 1e-7) {
            /*
             * Integrate the directional Oren-Nayar lobe once for the view.
             * The trapped term returns energy lost between diffuse interactions.
             */
            const float3 rho = saturate(base.rgb);
            diffuseNorm = 1.0 / (1.0 + (0.5 - 2.0 * nxrInvPi / 3.0) * roughDiffuse);
            const float average = diffuseNorm *
                (1.0 + (2.0 / 3.0 - 28.0 * nxrInvPi / 15.0) * roughDiffuse);
            const float viewAlbedo = NxrRoughDiffuseAlbedo(nv, roughDiffuse, diffuseNorm);
            const float3 trapped = rho * rho * average / max(1e-7, 1.0 - rho * (1.0 - average));
            const float weight = (1.0 - metal) * nxrInvPi;
            diffuseSingle = rho * (diffuseNorm * weight);
            diffuseMultiple = trapped *
                (max(1e-7, 1.0 - viewAlbedo) / max(1e-7, 1.0 - average) * weight);
            indirectDiffuse = (rho * viewAlbedo + trapped * (1.0 - viewAlbedo)) * weight;
        }
    }
#endif
    if (standard) {
        const float2 dfg = Dfg(roughness,nv);
        float ess = clamp(dfg.x+dfg.y,0.001,1);
        const float3 albedo = NxrAlbedo(dielectric, f90, dfg, ess);
        float3 diffuseEnergy = graph ? (float3)diffuseWeight : 1.0 - albedo;
#ifdef NXR_RENDER_SUBSTRATE
        float3 filmSingle = 0;
        float3 filmMultiple = 0;
        if (filmParameters.x > 0) {
            filmCoverage = filmParameters.x*SubstrateSample(input,1).r;
            float thickness = lerp(filmParameters.z,filmParameters.w,SubstrateSample(input,2).g);

            /*
             * A film of zero thickness contributes no interference. Use per-channel
             * reflected energy for both metal and dielectric substrate responses.
             */
            if (filmCoverage > 0 && thickness > 0) {
                const float3 dieFilm = NxrThinFilm(filmParameters.y,nv,thickness,dielectric);
                const float3 metalFilm = NxrThinFilm(filmParameters.y,nv,thickness,base.rgb);
                filmFresnel = lerp(dieFilm,metalFilm,metal);
                const float3 dieF0 = lerp(dielectric,NxrFilmF0(dieFilm,nv),filmCoverage);
                const float3 metalF0 = lerp(base.rgb,NxrFilmF0(metalFilm,nv),filmCoverage);
                const float3 dieSingle = dieF0*dfg.x+f90*dfg.y;
                const float3 metalSingle = metalF0*dfg.x+f90*dfg.y;
                const float3 dieMultiple = NxrFilmMultiScatter(dieF0,dieSingle,ess);
                const float3 metalMultiple = NxrFilmMultiScatter(metalF0,metalSingle,ess);
                filmSingle = lerp(dieSingle,metalSingle,metal);
                filmMultiple = lerp(dieMultiple,metalMultiple,metal);
                diffuseEnergy = 1-dieSingle-dieMultiple;
            } else {
                filmCoverage = 0;
            }
        }
        if (MaxChannel(sheenParameters.rgb) > 0) {
            /*
             * Sample under a draw-uniform condition so the neighboring UVs are available
             * to the texture footprint calculation, including for dark fiber texels.
             */
            sheenColor = sheenParameters.rgb*SubstrateSample(input,3).rgb;
            const float roughness = max(max(sheenParameters.w,0.0001)*SubstrateSample(input,4).a,0.0001);
            sheenInverseAlpha = 1/(roughness*roughness);
            sheenCurve = NxrSheenAlbedoCurve(roughness);
            sheenViewAlbedo = NxrSheenAlbedo(sheenCurve,nv);
            sheenStrength = MaxChannel(sheenColor);
        }
        const float sheenEnergy = 1-sheenStrength*sheenViewAlbedo;
        response = indirectDiffuse * ambientLight * (occlusion * (1-transmission)) *
            diffuseEnergy * sheenEnergy;
        if (sheenStrength > 0) {
            response += ambientLight*(nxrInvPi*sheenViewAlbedo*occlusion)*sheenColor;
        }
#else
        response *= diffuseEnergy;
#endif
#ifdef NXR_RENDER_AO_GUIDE
        /*
         * Only diffuse irradiance and the broad sheen lobe respond to contact
         * occlusion. Snapshot them before adding punctual, area or glossy light.
         */
        ambientDiffuse = response;
#endif
#ifdef NXR_RENDER_GI_GUIDE
        /*
         * Incoming diffuse irradiance uses the same albedo and layer energy as
         * the ambient lobe, without multiplying by the current View's light.
         */
#ifdef NXR_RENDER_SUBSTRATE
        diffuseGuide = indirectDiffuse * sheenEnergy;
#else
        diffuseGuide = diffuse;
#endif
        diffuseGuide *= diffuseEnergy * (occlusion * (1 - transmission) / nxrInvPi);
#endif
        const float specularOcclusion = occlusion < 1
            ? saturate(pow(max(nv+occlusion,0),exp2(-16*roughness-1))-1+occlusion) : 1;

        /*
         * Integrate the same multiple-scattering residual for environment
         * irradiance, rectangular lights and the diffuse gather. The narrow
         * single-scattering term remains the only reflection replaced by SSR.
         */
        float3 single = graph ? reflectedWeight : f0 * dfg.x + f90 * dfg.y;
        /*
         * A partial metal mask mixes areas. Integrating the average F0
         * loses energy on rough surfaces because scattering is nonlinear.
         */
        float3 multiple = graph ? (float3)0 : lerp(albedo, NxrAlbedo(base.rgb, f90, dfg, ess), metal) - single;
#ifdef NXR_RENDER_SUBSTRATE
        if (filmCoverage > 0) {
            single = filmSingle;
            multiple = filmMultiple;
        }
        broadReflection = multiple * (gradient[0].w * sheenEnergy);
#else
        broadReflection = multiple * gradient[0].w;
#endif
#ifdef NXR_RENDER_GI_GUIDE
        diffuseGuide += broadReflection * specularOcclusion;
#endif
#ifdef NXR_RENDER_SSR_GUIDE
        specularGuide = single * specularOcclusion;
#ifdef NXR_RENDER_SUBSTRATE
        specularGuide *= sheenEnergy;
#endif
#endif
        if (environment.x > 0) {
            /*
             * The widest band already contains the cosine integral divided by pi.
             * Single scattering follows the reflected ray; multi-scattering uses irradiance.
             */
            EnvLayout atlas = AtlasLayout(imageExtents.xy,environment.w < 0);
            float4 address = atlas.base < 0 ? 0 : EnvironmentAddress(normal,envRotation);
            float3 irradiance = EnvironmentSample(address,atlas.lastBand,
                                                  atlas.base*exp2(-atlas.lastBand),atlas);
            float3 radiance = irradiance;
            float3 skyRay = normal;
            if (atlas.base >= 0 && (roughness < 1 || captureOrigin.w > 0)) {
                float3 reflectionNormal = normal;
#ifdef NXR_RENDER_SUBSTRATE
                if (anisotropy > 0.0) {
                    /*
                     * Bend the reflection along the narrow axis with the same
                     * texture and mip level used for isotropic environment lighting.
                     */
                    const float3 bent = Unit(cross(cross(brushBitangent, view), brushBitangent));
                    float blend = 1.0 - anisotropy * (1.0 - roughness);
                    blend *= blend;
                    reflectionNormal = Unit(lerp(bent, normal, blend * blend));
                }
#endif
                skyRay = Unit(lerp(reflect(-view,reflectionNormal),reflectionNormal,pow(roughness,4)));
                skyRay = BoxProjected(skyRay,input.world,captureOrigin,captureLow.xyz,captureHigh.xyz);
                radiance = EnvironmentRadiance(skyRay,roughness,envRotation,atlas);
            }
#if defined(NXR_RENDER_USE_SHADOWS) && defined(NXR_RENDER_RECT_AREA)
            if (gradient[1].w > 0.0) {
                NxrEnvironmentVisibility(geometricNormal, int(gradient[1].w), input.world,
                    normal, skyRay, roughness, irradiance, radiance);
            }
#endif
#ifdef NXR_RENDER_SUBSTRATE
            const float3 environmentDiffuse = indirectDiffuse;
#else
            const float3 environmentDiffuse = diffuse;
#endif
            float3 skyDiffuse =
                irradiance*(environmentDiffuse/nxrInvPi*diffuseEnergy*occlusion*(1-transmission));
            float3 skyResponse = skyDiffuse + (radiance*single+irradiance*multiple)*specularOcclusion;
#ifdef NXR_RENDER_SUBSTRATE
            /*
             * The last radiance band already includes the cosine integral. Accumulate
             * the broad fiber reflection and reserve its energy from the base layer.
             */
            if (sheenStrength > 0) {
                const float3 sheenSky = irradiance*sheenColor*(sheenViewAlbedo*occlusion);
                skyResponse = skyResponse*sheenEnergy + sheenSky;
#ifdef NXR_RENDER_AO_GUIDE
                skyDiffuse = skyDiffuse*sheenEnergy + sheenSky;
#endif
            }
#endif
#ifdef NXR_RENDER_TRANSMISSION
            if (throughSky) {
                float3 behind = atlas.base < 0 ? irradiance : EnvironmentRadiance(
                    refract(-view, normal, eta), roughness * transmissionWidth, envRotation, atlas);
                float3 filterColor = transmittedWeight;
                if (boundary) filterColor *= transmittedWeight;
                skyResponse += filterColor * transmission * behind;
            }
#endif
            response += environment.x*skyResponse;
#ifdef NXR_RENDER_AO_GUIDE
            ambientDiffuse += environment.x*skyDiffuse;
#endif
        }
#ifdef NXR_RENDER_TRANSMISSION
        if (!throughSky && transmission > 0 && materialRaster.x > 0 && (materialRaster.w == 0 || base.a > 0)) {
            /*
             * The DFG lookup reserves the reflected energy at the interface. Apply the
             * corresponding transmitted fraction and keep the source's coverage separately.
             */
            NxrTransmittedLight incident = NxrTransmitBackdrop(input.world,view,normal,
                worldToClip,backdrop,modelScale.xyz,thickness,surfaceIor,roughness,
                absorption.w,max(0.0, lobeVolume.w),absorption.xyz,graph ? (float3)1 : base.rgb*(1-metal));
            const float3 reflection = f0*dfg.x+f90*dfg.y;
            float3 throughput = graph ? transmittedWeight : 1-reflection;
            if (boundary) throughput *= transmittedWeight;
            response += throughput * incident.attenuation * incident.incident.rgb * transmission;
            opticalAlpha -= (1-incident.incident.a)*dot(incident.attenuation,(float3)(1.0/3.0))*transmission;
        }
#endif
        compensation += f0*(1/ess-1);
    } else {
        /*
         * AO attenuates every indirect term. Phong's glossy highlights and the
         * direct diffuse lobes are evaluated below without baked occlusion.
         */
        if (opticalMapActive.x != 0) {
            const float3 baked = specularIntensityMap.Sample(
                specularIntensitySampler, MaterialUv(input, 4)).rgb;
            response += diffuse * baked * (lobe.x * occlusion);
        }
#if !defined(NXR_RENDER_TOON) && !defined(NXR_RENDER_LIT_CUBE)
        if (environment.x > 0) {
            EnvLayout atlas = AtlasLayout(imageExtents.xy,environment.w < 0);
            float4 address = atlas.base < 0 ? 0 : EnvironmentAddress(normal,envRotation);
            float3 irradiance = EnvironmentSample(
                address,atlas.lastBand,atlas.base*exp2(-atlas.lastBand),atlas);
            float3 radiance = irradiance;
#if defined(NXR_RENDER_USE_SHADOWS) && defined(NXR_RENDER_RECT_AREA)
            if (gradient[1].w > 0.0) {
                NxrEnvironmentVisibility(geometricNormal, int(gradient[1].w), input.world,
                    normal, normal, 1.0, irradiance, radiance);
            }
#endif
            response += base.rgb * (environment.x * occlusion) * irradiance;
        }
#endif
#ifdef NXR_RENDER_AO_GUIDE
        ambientDiffuse = response;
#endif
#ifdef NXR_RENDER_GI_GUIDE
        diffuseGuide = diffuse * (occlusion / nxrInvPi);
#endif
    }

    float3 matteLight = 0;
#ifdef NXR_RENDER_RECT_AREA
    if (standard) {
        /*
         * The rectangular integral already includes cosine and the Lambert normalization.
         */
        float3 areaBroad = NxrAddAreaLights(
            NXR_RENDER_AREA_SHADOW_ARGUMENTS input.world, normal, view, roughness, f0, f90,
            diffuse * (diffuseWeight * (1.0 - transmission) / nxrInvPi) + broadReflection,
            graph, reflectedWeight, spherical, matteLight,
#ifdef NXR_RENDER_CLEARCOAT
            coatWeight > 0.0, coatNormal, coatRoughness, coatRadiance,
#endif
            response);
#ifdef NXR_RENDER_AO_GUIDE
        ambientDiffuse += areaBroad * gradient[0].w;
#endif
    }
#endif

    /*
     * Lights are packed on the CPU into the shared punctual-light representation.
     * Use its directional, point and spot attenuation for every supported lobe.
     */
    float3 glossyLight = 0;
    float3 throughLight = 0;
#if defined(NXR_RENDER_RECT_AREA) && defined(NXR_RENDER_TRANSMISSION)
    float3 exitNormal = -normal;
    float3 exitAxis = 0;
    float4 exitFit = 0;
    if (graphTransmission && boundary && camera.w > 0) {
        const float exitWidth = round(roughness * 1023) / 1023;
        exitFit = TransmissionMatrix(normal, view, opticalIndex,
            exitWidth * transmissionWidth, exitNormal, exitAxis);
    }
#endif
    [loop]
    for (int i = 0; i < int(camera.w); ++i) {
        NxrPunctualSample incoming = NxrEvaluatePunctualLight(
            input.world,lights[i],cones[i],energy[i].w,decay[i/4][i%4]);
        const float alignment = dot(normal, incoming.direction);
#ifdef NXR_RENDER_TOON
        /*
         * Evaluate ramp derivatives before rejecting a fragment so a neighboring lane
         * on another side of the band still contributes its footprint.
         */
        const float nl = NxrToonIrradiance(alignment, mapActive.y != 0);
#else
        const float nl = saturate(alignment);
#endif
#ifdef NXR_RENDER_CLEARCOAT
        const float coatNl = coatWeight > 0 ? saturate(dot(coatNormal,incoming.direction)) : 0;
        if ((!spherical && !graphTransmission && max(nl,coatNl) <= 0) || incoming.attenuation <= 0) continue;
#else
        if ((!spherical && !graphTransmission && nl <= 0) || incoming.attenuation <= 0) continue;
#endif
#ifdef NXR_RENDER_USE_SHADOWS
        incoming.attenuation *= NxrShadowVisibility(i,input.world,geometricNormal,lights[i].xyz,
            float2(input.position.x,shadowData.raster.x-ViewPosition(input.position).y));
#endif
#ifdef NXR_RENDER_RECT_AREA
        if (graph) {
            float x = nv < 0.999999 ? (dot(view,incoming.direction) - alignment * nv) *
                rsqrt(1 - nv * nv) : 0;
            float3 flux = energy[i].rgb * incoming.attenuation;
            /* Spherical transmission has no receiver-facing cutoff. */
            const float projection = spherical ? nxrInvPi : nl;
            matteLight += flux * (projection * nxrInvPi);
            if (code != 4 && code != 9) {
                glossyLight += flux * VisibleDisk(weights.transform, x, alignment);
            }
#ifdef NXR_RENDER_TRANSMISSION
            if (graphTransmission && boundary) {
                throughLight += flux * VisibleDisk(exitFit,
                    dot(exitAxis, incoming.direction), dot(exitNormal, incoming.direction));
            } else if (graphTransmission && alignment < 0) {
                float inside = sqrt(saturate(1 - eta * eta * (1 - nv * nv)));
                float4 back = NxrSampleAreaFit(roughness * transmissionWidth, inside).transform;
                throughLight += flux * NxrDiskResponse(back, x, -alignment);
            }
#endif
            continue;
        }
#endif
        float3 direct = diffuse * (1-transmission);
        if (standard || phong) {
            float3 halfway = Unit(incoming.direction+view);
            float nh = saturate(dot(normal,halfway));
            float vh = saturate(dot(view,halfway));
#ifdef NXR_RENDER_CLEARCOAT
            if (coatNl > 0) {
                const float coatNh = saturate(dot(coatNormal,halfway));
                const float fresnel = Schlick((float3)0.04,1,vh).x;
                coatRadiance += fresnel*Ggx(coatRoughness,coatNl,coatNv,coatNh)*
                    energy[i].rgb*(coatNl*incoming.attenuation);
            }
#endif
            float3 fresnel = Schlick(f0,f90,vh);
            if (standard) {
                float specularLobe;
#ifdef NXR_RENDER_SUBSTRATE
                if (roughDiffuse > 1e-7) {
                    const float alignment = dot(incoming.direction, view) - nl * nv;
                    const float angular = alignment > 0.0
                        ? alignment / max(1e-7, max(nl, nv)) : alignment;
                    const float lightAlbedo = NxrRoughDiffuseAlbedo(nl, roughDiffuse, diffuseNorm);
                    direct = (diffuseSingle * (1.0 + roughDiffuse * angular) +
                              diffuseMultiple * max(1e-7, 1.0 - lightAlbedo)) * (1.0 - transmission);
                }
                if (anisotropy > 0.0) {
                    const float2 lightBrush =
                        float2(dot(brushTangent, incoming.direction), dot(brushBitangent, incoming.direction));
                    const float2 halfBrush = float2(dot(brushTangent, halfway), dot(brushBitangent, halfway));
                    specularLobe = NxrAnisotropicGGX(brushAlpha, brushView, lightBrush, halfBrush, nl, nv, nh);
                } else
#endif
                {
                    specularLobe = Ggx(roughness,nl,nv,nh);
                }
#ifdef NXR_RENDER_SUBSTRATE
                if (filmCoverage > 0) {
                    /*
                     * Interference replaces part of the punctual Fresnel response. Keep
                     * colored diffuse attenuation for the coated substrate.
                     */
                    fresnel = lerp(fresnel,filmFresnel,filmCoverage);
                    direct *= 1-Schlick(dielectric,f90,vh);
                } else
#endif
                {
                    const float3 reflectedEnergy = Schlick(dielectric,dielectricF90,vh);
#ifdef NXR_RENDER_SUBSTRATE
                    direct *= roughDiffuse > 1e-7 ? 1-reflectedEnergy : (float3)(1-MaxChannel(reflectedEnergy));
#else
                    direct *= 1-MaxChannel(reflectedEnergy);
#endif
                }
                direct += fresnel*specularLobe*compensation;
#ifdef NXR_RENDER_SUBSTRATE
                /*
                 * The fibers cover both punctual lobes, but the separate clearcoat
                 * above them still receives the full light at its own normal.
                 */
                if (sheenStrength > 0 && nl > 0) {
                    const float absorbed =
                        sheenStrength*max(sheenViewAlbedo,NxrSheenAlbedo(sheenCurve,nl));
                    direct = direct*(1-absorbed)+sheenColor*NxrSheenBrdf(sheenInverseAlpha,nl,nv,nh);
                }
#endif
            } else {
                direct += fresnel * (0.3183098861837907 * 0.25 * (lobeSpecular.a*0.5+1) *
                                     pow(nh,lobeSpecular.a) * properties.r);
            }
        }
        response += direct * energy[i].rgb * (nl * incoming.attenuation);
    }
#ifdef NXR_RENDER_RECT_AREA
    if (graph && (spherical || camera.w > 0)) {
        const float3 albedo = diffuse * (diffuseWeight * (1-transmission) / nxrInvPi);
#ifdef NXR_RENDER_CLOSURE_PROGRAM
        /*
         * The same film-space rank selects between refraction and diffuse
         * for both a single Principled node and a branch inside a graph.
         */
        if (layered || (graphTransmission && useGrid)) {
            if (!layered) {
                uint2 pixel = uint2(ViewPosition(input.position).xy);
                uint bottom = uint(round(2.0 / abs(clipViewport.y))) - 1u - pixel.y;
                float rank = specularColorMap.Load(int3(pixel.x & 63u, bottom & 63u, 0)).a;
                baseIncoming.w = frac(rank + 1.0/3.0);
            }
            if (graphTransmission) {
                if (OfferLobe(baseLobe, baseIncoming, transmittedWeight * transmission, throughLight, branchWeight)) {
                    refractedBase = boundary;
                }
            }
            if (spherical) OfferLobe(sphereLobe, sphereIncoming, albedo, matteLight, branchWeight);
            else if ((code & 1) == 0) {
                if (OfferLobe(baseLobe, baseIncoming, albedo, matteLight, branchWeight)) refractedBase = false;
            }
            if (!layered) response += ResolveLobe(baseLobe, baseIncoming, refractedBase);
        } else
#endif
        {
            if ((code & 1) == 0) response += NxrResolveDirect(albedo, matteLight, spherical);
            if (graphTransmission) response += NxrResolveDirect(transmittedWeight * transmission, throughLight, boundary);
        }
        if (code != 4 && code != 9) {
#ifdef NXR_RENDER_CLOSURE_PROGRAM
            if (layered) {
                if (nextCoat) OfferLobe(coatLobe, coatIncoming, reflectedWeight, glossyLight, branchWeight);
                else OfferLobe(specLobe, specIncoming, reflectedWeight, glossyLight, branchWeight);
                nextCoat = !nextCoat;
            } else
#endif
            {
                response += NxrResolveDirect(reflectedWeight, glossyLight);
            }
        }
    }
#endif
    float3 emissive = lobeEmission * viewEmission;
    if (mapActive.w > 0) emissive *= emissiveMap.Sample(emissiveSampler,MaterialUv(input,3)).rgb;
#ifdef NXR_RENDER_CLOSURE_PROGRAM
    if (layered) {
        glowSum += branchWeight * emissive;
        emissive = 0;
    }
#endif
    // Emission enters the lighting sum at the precision of a half-float target.
    const float3 emitted = asfloat(asuint(emissive) & 0xffffe000u);
    float3 outgoing = response + emitted;
    /*
     * Layered draws defer the half-float write until all bins are resolved.
     */
    bool storeLighting = code == 4 || graphTransmission || boundary;
#ifdef NXR_RENDER_CLOSURE_PROGRAM
    storeLighting = storeLighting && !layered;
#endif
    if (graph && (storeLighting || any(emitted != 0.0))) {
        outgoing = asfloat(asuint(outgoing) & 0xffffe000u);
    }
#ifdef NXR_RENDER_LIT_CUBE
    /*
     * The explicit cube replaces scene diffuse IBL, including at zero reflectivity.
     * Blend after direct lighting and emission, before fog and premultiplication.
     */
    if (classicCube.controls.x != 0.0) {
        const int flags = int(classicCube.controls.w);
        const float3 ray = NxrBasicCubeRay(-view, normal, classicCube.controls);
        const float3 direction = NxrBasicCubeLookup(ray, ray, 1.0, flags,
            classicCube.axisX.xyz, classicCube.axisY.xyz, classicCube.axisZ.xyz);
        const float3 cube = SampleMaterialCube(direction, (flags & 2) != 0);
        const float weight = properties.r * classicCube.controls.x;
        if (classicCube.controls.z == 1.0) {
            const float3 attenuation = lerp(1.0, cube, weight);
            outgoing *= attenuation;
#ifdef NXR_RENDER_AO_GUIDE
            ambientDiffuse *= attenuation;
#endif
#ifdef NXR_RENDER_GI_GUIDE
            diffuseGuide *= attenuation;
#endif
        } else {
            const float attenuation = classicCube.controls.z == 2.0 ? 1.0 - weight : 1.0;
            outgoing = outgoing * attenuation + cube * weight;
#ifdef NXR_RENDER_AO_GUIDE
            ambientDiffuse *= attenuation;
#endif
#ifdef NXR_RENDER_GI_GUIDE
            diffuseGuide *= attenuation;
#endif
        }
    }
#endif
#ifdef NXR_RENDER_CLEARCOAT
    outgoing = outgoing*coatTransmittance+coatRadiance*coatWeight;
#endif
#if defined(NXR_RENDER_AO_GUIDE) || defined(NXR_RENDER_GI_GUIDE) || defined(NXR_RENDER_SSR_GUIDE)
    const float fogVisibility = SceneFogVisibility(input.position, input.eyeDepth, noFog);
    guide = float4(normal, rasterCoverage.z > 0.0 ? -roughness : roughness);
#endif
#ifdef NXR_RENDER_AO_GUIDE
    ambient = ambientDiffuse * fogVisibility;
#ifdef NXR_RENDER_CLEARCOAT
    ambient *= coatTransmittance;
#endif
#endif
#ifdef NXR_RENDER_GI_GUIDE
    diffuseGuide *= fogVisibility;
#ifdef NXR_RENDER_CLEARCOAT
    diffuseGuide *= coatTransmittance;
#endif
#endif
#ifdef NXR_RENDER_SSR_GUIDE
    specularGuide *= fogVisibility;
#ifdef NXR_RENDER_CLEARCOAT
    specularGuide *= coatTransmittance;
#endif
#endif
#ifdef NXR_RENDER_CLOSURE_PROGRAM
        accumulated += branchWeight * outgoing;
        coverageLoss += branchWeight * (1-opticalAlpha);
#if defined(NXR_RENDER_AO_GUIDE) || defined(NXR_RENDER_GI_GUIDE) || defined(NXR_RENDER_SSR_GUIDE)
        if (branchWeight > dominant) {
            dominant = branchWeight;
            primaryGuide = guide;
        }
        totalAmbient += branchWeight * ambient;
        totalDiffuse += branchWeight * diffuseGuide;
        totalSpecular += branchWeight * specularGuide;
        ambient = diffuseGuide = specularGuide = 0;
#endif
    }
    float3 outgoing = accumulated;
    if (layered) {
        if (sphereLobe.w > 0) {
            outgoing += NxrResolveDirect(sphereLobe.rgb * sphereLobe.w, sphereIncoming.rgb, true);
        }
        outgoing += ResolveLobe(baseLobe, baseIncoming, refractedBase) + ResolveLobe(specLobe,specIncoming)
                  + ResolveLobe(coatLobe,coatIncoming);
        outgoing += asfloat(asuint(glowSum * saturate(1.0 - holdout)) & 0xffffe000u);
        outgoing = asfloat(asuint(outgoing) & 0xffffe000u);
    }
    float opticalAlpha = saturate(1.0 - coverageLoss - portalPass);
#if defined(NXR_RENDER_AO_GUIDE) || defined(NXR_RENDER_GI_GUIDE) || defined(NXR_RENDER_SSR_GUIDE)
    guide = primaryGuide;
    ambient = totalAmbient;
    diffuseGuide = totalDiffuse;
    specularGuide = totalSpecular;
#endif
#endif

    /*
     * The matte modulates emission before storage. Scattering already
     * contains the branch weights, including for Add Shader.
     */
    opticalAlpha *= saturate(1.0 - holdout);
#ifdef NXR_RENDER_ALPHA_HASH
    const float alpha = rasterCoverage.y > 0.0 ? coveredAlpha : 1.0;
    return ApplySceneFog(
        SceneOutput(float4(outgoing * alpha, alpha * opticalAlpha)),
        input.position, input.eyeDepth, noFog);
#else
    if (toCoverage) {
        clip(coveredAlpha > 0.0 ? 1.0 : -1.0);
#ifdef NXR_RENDER_CLOSURE_PROGRAM
        /*
         * Optical transparency affects destination visibility, independent
         * of the coverage factor already applied to the premultiplied RGB.
         */
        if (portalPass > 0.0 && rasterCoverage.y > 0.0) {
            const float4 color = float4(outgoing * coveredAlpha, coveredAlpha * opticalAlpha);
            return ApplySceneFog(SceneOutput(color), input.position, input.eyeDepth, noFog);
        }
#endif
        return CoverageColor(outgoing, coveredAlpha * opticalAlpha,
                             input.position, input.eyeDepth, noFog);
    }
    if (emission.w > 0.0) {
#ifdef NXR_RENDER_TOON
        clip(base.a * materialRaster.x - emission.w);
#else
        clip(base.a - emission.w);
#endif
    }
    const float alpha = (materialRaster.w > 0 ? saturate(base.a) : 1.0) * materialRaster.x;
    /*
     * Clamp the encoded, fogged source before premultiplication on an
     * opaque display canvas. Otherwise HDR highlights overpower vertex alpha.
     */
    if (fogRange.w < 0 && alpha < 1.0 && opticalAlpha == 1.0) {
        const float4 straight = ApplySceneFog(
            SceneOutput(float4(outgoing, 1.0)), input.position, input.eyeDepth, noFog);
        return saturate(straight) * alpha;
    }
    float4 result = float4(outgoing*alpha,alpha*opticalAlpha);
    return ApplySceneFog(SceneOutput(result),input.position,input.eyeDepth,noFog);
#endif
#endif
}

/*
 * Classic coverage borrows the Standard specular-color slot and keeps its own UV
 * transform and sampler. Resolve the combined footprint before clipping or hashing.
 */
float4 LitSurfaceColor(LitVarying input, float4 texel, bool front, bool hasBase NXR_RENDER_GUIDE_PARAMETERS) {
    const float clipCoverage = SceneClipCoverage(input.position);
    float mappedCoverage = -1.0;
#ifndef NXR_RENDER_SHADOW_RECEIVER
    const bool hasAlpha = surface.w >= 0 && opticalMapActive.y != 0;
    const float2 alphaUv = hasAlpha ? MaterialUv(input, 5) : input.uv;
    if (hasAlpha) {
        texel.a *= specularColorMap.Sample(specularColorSampler, alphaUv).g;
    }
#ifdef NXR_RENDER_SUBSTRATE
    const bool packedAlpha = substrateRows[6].z > 0.0;
    if (packedAlpha) {
        /*
         * The shared extension layout reads the mask with its own UV and filtering.
         * Coverage must derive from the finished product, including packed alpha.
         */
        texel.a *= SubstrateSample(input, 6).g;
    }
#else
    const bool packedAlpha = false;
#endif
    if (kAlphaToCoverage && emission.w > 0.0 && (hasBase || hasAlpha) && !packedAlpha) {
        mappedCoverage = MappedAlphaCoverage(input.uv, alphaUv, input.color.a, texel.a,
            tint.a * materialRaster.x, clipCoverage, emission.w, input.position.xy,
            hasBase, hasAlpha, specularColorMap, specularColorSampler);
    }
#endif
    return ScaleBlendSource(ShadeLit(
        input, texel, front, clipCoverage, mappedCoverage NXR_RENDER_GUIDE_ARGUMENTS));
}

NXR_RENDER_COLOR_RESULT LitFragment(LitVarying input, bool front : SV_IsFrontFace) NXR_RENDER_COLOR_SEMANTIC {
    NXR_RENDER_GUIDE_LOCALS
    const float4 color = LitSurfaceColor(input, 1.0, front, false NXR_RENDER_GUIDE_ARGUMENTS);
    return NXR_RENDER_GUIDE_OUT(color);
}

NXR_RENDER_COLOR_RESULT LitMappedFragment(LitVarying input, bool front : SV_IsFrontFace) NXR_RENDER_COLOR_SEMANTIC {
    NXR_RENDER_GUIDE_LOCALS
    const float4 texel = image.Sample(materialSampler,input.uv);
    const float4 color = LitSurfaceColor(input, texel, front, true NXR_RENDER_GUIDE_ARGUMENTS);
    return NXR_RENDER_GUIDE_OUT(color);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
