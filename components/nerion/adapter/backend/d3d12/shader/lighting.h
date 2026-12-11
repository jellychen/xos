/**
 * @file lighting.h
 * @brief Native punctual, diffuse and GGX forward lighting for the D3D12 raster pipeline.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_LIGHTING_H
#define NXR_ADAPTER_D3D12_SHADER_LIGHTING_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief HLSL fragment and vertex entry points consuming the shared scene-lighting layout.
 */
inline constexpr char kLitShader[] = R"hlsl(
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
#if defined(NXR_TRANSMISSION) || defined(NXR_CLEARCOAT) || defined(NXR_SUBSTRATE)
    float4 mapRows[16];
    float4 volumeParameters;
    float4 absorption;
    float4 modelScale;
#else
    float4 mapRows[12];
#endif
#if defined(NXR_CLEARCOAT) || defined(NXR_SUBSTRATE)
    float4 coatParameters;
    uint4 coatMaps;
    float4 coatRows[6];
#endif
#ifdef NXR_SUBSTRATE
    float4 filmParameters;
    float4 sheenParameters;
    float4 substrateRows[9];
    float4 substrateUvs[8];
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
#ifdef NXR_TRANSMISSION
Texture2D transmissionMap : register(t18);
Texture2D thicknessMap : register(t19);
SamplerState transmissionSampler : register(s14);
SamplerState thicknessSampler : register(s15);
#endif
#ifdef NXR_CLEARCOAT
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
#ifdef NXR_ALPHA_HASH
    float3 hashPosition : TEXCOORD8;
#endif
    float4 color : COLOR;
};

float3 Unit(float3 value) {
    return value * rsqrt(max(dot(value,value),1e-20));
}

LitVarying LitVertex(float3 position : POSITION, float4 color : COLOR, float2 uv : TEXCOORD,
                     float2 uv1 : TEXCOORD1, float2 uv2 : TEXCOORD2, float2 uv3 : TEXCOORD3,
                     float3 normal : NORMAL, float4 tangent : TANGENT, uint index : SV_VertexID) {
    LitVarying result;
    result.color = coverage.y > 0.0 ? color : 1.0;
#ifdef NXR_ALPHA_HASH
    result.hashPosition = position;
#endif
#ifdef NXR_DEFORM
    Deform(index,coverage.zw,position,normal,tangent.xyz,result.color);
#endif
    const float4 local = float4(position,1);
    result.position = mul(transform,local);
    result.eyeDepth = result.position.w;
    result.world = mul(model,local).xyz;
    result.normal = Unit(mul(worldNormal,float4(normal,0)).xyz);
    result.uv01 = float4(uv,uv1);
    result.uv23 = float4(uv2,uv3);
    result.uv = TextureUv(result.uv01,result.uv23,baseUvX,baseUvY);
    result.tangent = float4(Unit(mul(model,float4(tangent.xyz,0)).xyz),
                             tangent.w * (materialRaster.z > 0 ? -1 : 1));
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

float3 MapTangentNormal(LitVarying input, float3 n, float face, float2 uv, float3 mapped,
                        bool coating) {
    if (abs(input.tangent.w) > 0.5) {
        return Unit((Unit(input.tangent.xyz)*mapped.x + Unit(input.bitangent)*mapped.y)*face +
                    n*mapped.z);
    }

    /*
     * Track the transformed chart in screen space when the model omits explicit tangents.
     * D3D12 derivatives run down screen rows, like the Metal fragment derivatives.
     */
    float3 x = cross(-ddy(input.world),n);
    float3 y = cross(n,ddx(input.world));
    float2 du = ddx(uv), dv = ddy(uv);
    float3 t = x*du.x-y*dv.x;
    float3 b = x*du.y-y*dv.y;
    float scale = rsqrt(max(max(dot(t,t),dot(b,b)),1e-20));
    /*
     * glTF coating normals use an upward tangent-space Y. The loader already adjusts
     * the base normal-map scale for derivative frames, so only the coating reverses it here.
     */
    if (coating) mapped.y = -mapped.y;
    return Unit((t*mapped.x+b*mapped.y)*(scale*face)+n*mapped.z);
}

float3 ApplyNormalMap(LitVarying input, float3 n, float face, float2 uv, float3 mapped) {
    if (mapParameters.w > 0) return Unit(mul(worldNormal,float4(mapped,0)).xyz)*face;
    mapped.xy *= mapParameters.xy;
    return MapTangentNormal(input,n,face,uv,mapped,false);
}

float3 SurfaceNormal(LitVarying input, float3 n, float face) {
    if (mapActive.x == 0) return n;
    const float2 uv = MaterialUv(input,0);
    const float3 mapped = normalMap.Sample(normalSampler,uv).xyz*2-1;
    return ApplyNormalMap(input,n,face,uv,mapped);
}

#ifdef NXR_CLEARCOAT
float2 CoatUv(LitVarying input, uint slot) {
    return TextureUv(input.uv01,input.uv23,coatRows[2*slot],coatRows[2*slot+1]);
}
#endif

#ifdef NXR_SUBSTRATE
/*
 * Read the authored channel and transform of one optional substrate map. Regions
 * with zero extent have no map and return neutral color for the material factor.
 */
float4 SubstrateSample(LitVarying input, uint mapIndex) {
    const uint slot = mapIndex+1;
    const float4 region = substrateRows[slot];
    if (region.z <= 0) return 1;
    const float2 uv = TextureUv(input.uv01,input.uv23,
                               substrateUvs[2*mapIndex],substrateUvs[2*mapIndex+1]);
    return NxrDataSample(uv,region,int(substrateRows[7].x),
                         int(substrateRows[7+(slot+1)/4][(slot+1)%4]));
}
#endif

float2 Dfg(float roughness, float nv) {
    const float4 digits = dfgMap.SampleLevel(linearClamp,float2(roughness,nv),0);
    return digits.rb+digits.ga/255.0;
}

float4 ShadeLit(LitVarying input, float4 texel, bool front, float clipCoverage) {
    const float4 base = tint * input.color * texel;
    const float mx = materialRaster.z;
    float3 geometric = Unit(cross(ddx(input.world), -ddy(input.world)));
    float3 authored = input.normal;
    bool flat = materialRaster.y > 0 || dot(authored,authored) <= 1e-20;
    float face = front == (mx == 0) ? 1.0 : -1.0;
    float3 geometricNormal = flat ? geometric : Unit(authored)*face;
#ifdef NXR_SHADOW_RECEIVER
    /*
     * Retain the receiver's depth policy even outside a shadow. The complement of
     * combined light visibility controls opacity independently of light color and energy.
     */
#ifdef NXR_USE_SHADOWS
    const float2 pixel = float2(input.position.x,shadowData.raster.x-input.position.y);
    float visibility = 1.0;
    [loop]
    for (int i = 0; i < min(int(camera.w),NXR_MAX_LIGHTS); ++i) {
        visibility *= NxrShadowVisibility(i,input.world,geometricNormal,lights[i].xyz,pixel);
    }
    const float alpha = materialRaster.x*(1-visibility);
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
    const bool toCoverage = rasterCoverage.x > 0.0;
    float coveredAlpha = 1.0;
    const float authoredAlpha = base.a * materialRaster.x * clipCoverage;
#ifdef NXR_ALPHA_HASH
    coveredAlpha = toCoverage ? AlphaCoverage(authoredAlpha, emission.w) : authoredAlpha;
    if (!toCoverage) {
        clip(coveredAlpha - emission.w);
    }
    clip(coveredAlpha - AlphaHashThreshold(input.hashPosition));
#else
    if (toCoverage) {
        coveredAlpha = AlphaCoverage(authoredAlpha, emission.w);
    }
#endif
    float3 normal = SurfaceNormal(input,geometricNormal,face);
    float3 view = eyeDirection.w > 0 ? eyeDirection.xyz : Unit(camera.xyz - input.world);
    float nv = saturate(dot(normal,view));

    bool standard = surface.w == 1;
    bool phong = surface.w == 2;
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
    float4 properties = mapActive.y > 0 ? propertyMap.Sample(propertySampler,MaterialUv(input,1)) : 1;
    float metal = saturate(surface.y*properties.b);
    float roughness = min(max(surface.x*properties.g,0.045)+variance,1);
    float occlusion = mapActive.z > 0
        ? lerp(1,occlusionMap.Sample(occlusionSampler,MaterialUv(input,2)).r,mapParameters.z)
        : 1;
#ifdef NXR_CLEARCOAT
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
    coatRoughness = min(max(coatRoughness,0.045)+variance,1);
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
            EnvironmentRadiance(projected,coatRoughness,environment.yz,atlas);
    }
#endif
    float3 diffuse = base.rgb * (1-metal) * 0.3183098861837907;
    float dielectricF90 = specular.a;
    float3 specularTint = specular.rgb;
    if (opticalMapActive.x != 0) {
        dielectricF90 *= specularIntensityMap.Sample(specularIntensitySampler,MaterialUv(input,4)).a;
    }
    if (opticalMapActive.y != 0) {
        specularTint *= specularColorMap.Sample(specularColorSampler,MaterialUv(input,5)).rgb;
    }
    float3 dielectric = saturate(surface.z*specularTint)*dielectricF90;
    float3 f0 = standard ? lerp(dielectric,base.rgb,metal) : specular.rgb;
    float f90 = standard ? lerp(dielectricF90,1,metal) : 1;
    float transmission = 0;
    float opticalAlpha = 1;
#ifdef NXR_TRANSMISSION
    transmission = volumeParameters.x;
    if (opticalMapActive.z != 0) {
        transmission *= transmissionMap.Sample(transmissionSampler,MaterialUv(input,6)).r;
    }
    transmission = saturate(transmission);
    float thickness = volumeParameters.y;
    if (opticalMapActive.w != 0) {
        thickness *= thicknessMap.Sample(thicknessSampler,MaterialUv(input,7)).g;
    }
#endif
    const float3 ambientLight = Irradiance(normal);
    float3 response = diffuse * ambientLight * (occlusion*(1-transmission));
    float3 compensation = 1;
#ifdef NXR_SUBSTRATE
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
#endif
    if (standard) {
        const float2 dfg = Dfg(roughness,nv);
        float ess = clamp(dfg.x+dfg.y,0.001,1);
        float missing = 1-ess;
        float3 singleScatter = dielectric*dfg.x + dielectricF90*dfg.y;
        float3 meanFresnel = dielectric + (dielectricF90-dielectric)/21;
        float3 albedo = singleScatter + missing*singleScatter*meanFresnel/(1-missing*meanFresnel);
#ifdef NXR_SUBSTRATE
        float3 diffuseEnergy = (float3)(1-MaxChannel(albedo));
        float3 filmSingle = 0;
        float3 filmMultiple = 0;
        if (filmParameters.x > 0) {
            filmCoverage = filmParameters.x*SubstrateSample(input,0).r;
            float thickness = lerp(filmParameters.z,filmParameters.w,SubstrateSample(input,1).g);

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
            sheenColor = sheenParameters.rgb*SubstrateSample(input,2).rgb;
            const float roughness = max(max(sheenParameters.w,0.0001)*SubstrateSample(input,3).a,0.0001);
            sheenInverseAlpha = 1/(roughness*roughness);
            sheenCurve = NxrSheenAlbedoCurve(roughness);
            sheenViewAlbedo = NxrSheenAlbedo(sheenCurve,nv);
            sheenStrength = MaxChannel(sheenColor);
        }
        const float sheenEnergy = 1-sheenStrength*sheenViewAlbedo;
        response = response*diffuseEnergy*sheenEnergy;
        if (sheenStrength > 0) {
            response += ambientLight*(nxrInvPi*sheenViewAlbedo*occlusion)*sheenColor;
        }
#else
        const float diffuseEnergy = 1-MaxChannel(albedo);
        response *= diffuseEnergy;
#endif
        if (environment.x > 0) {
            /*
             * The widest band already contains the cosine integral divided by pi.
             * Single scattering follows the reflected ray; multi-scattering uses irradiance.
             */
            EnvLayout atlas = AtlasLayout(imageExtents.xy,environment.w < 0);
            float4 address = atlas.base < 0 ? 0 : EnvironmentAddress(normal,environment.yz);
            float3 irradiance = EnvironmentSample(address,atlas.lastBand,
                                                  atlas.base*exp2(-atlas.lastBand),atlas);
            float3 radiance = irradiance;
            if (atlas.base >= 0 && (roughness < 1 || captureOrigin.w > 0)) {
                float3 ray = Unit(lerp(reflect(-view,normal),normal,pow(roughness,4)));
                ray = BoxProjected(ray,input.world,captureOrigin,captureLow.xyz,captureHigh.xyz);
                radiance = EnvironmentRadiance(ray,roughness,environment.yz,atlas);
            }
            float3 single = f0*dfg.x + f90*dfg.y;
            float3 mean = f0 + (f90-f0)/21;
            float3 multiple = missing*single*mean/(1-missing*mean);
            float specularOcclusion = occlusion < 1
                ? saturate(pow(max(nv+occlusion,0),exp2(-16*roughness-1))-1+occlusion) : 1;
#ifdef NXR_SUBSTRATE
            if (filmCoverage > 0) {
                single = filmSingle;
                multiple = filmMultiple;
            }
#endif
            float3 skyResponse =
                irradiance*(diffuse/0.3183098861837907*diffuseEnergy*occlusion*(1-transmission)) +
                (radiance*single+irradiance*multiple)*specularOcclusion;
#ifdef NXR_SUBSTRATE
            /*
             * The last radiance band already includes the cosine integral. Accumulate
             * the broad fiber reflection and reserve its energy from the base layer.
             */
            if (sheenStrength > 0) {
                skyResponse = skyResponse*sheenEnergy+
                              irradiance*sheenColor*(sheenViewAlbedo*occlusion);
            }
#endif
            response += environment.x*skyResponse;
        }
#ifdef NXR_TRANSMISSION
        if (transmission > 0 && materialRaster.x > 0 && (materialRaster.w == 0 || base.a > 0)) {
            /*
             * The DFG lookup reserves the reflected energy at the interface. Apply the
             * corresponding transmitted fraction and keep the source's coverage separately.
             */
            NxrTransmittedLight incident = NxrTransmitBackdrop(input.world,view,normal,
                worldToClip,backdrop,modelScale.xyz,thickness,volumeParameters.z,roughness,
                absorption.w,volumeParameters.w,absorption.xyz,base.rgb*(1-metal));
            const float3 reflection = f0*dfg.x+f90*dfg.y;
            response += (1-reflection)*incident.attenuation*incident.incident.rgb*transmission;
            opticalAlpha -= (1-incident.incident.a)*dot(incident.attenuation,(float3)(1.0/3.0))*transmission;
        }
#endif
        compensation += f0*(1/ess-1);
    } else if (environment.x > 0) {
        EnvLayout atlas = AtlasLayout(imageExtents.xy,environment.w < 0);
        float4 address = atlas.base < 0 ? 0 : EnvironmentAddress(normal,environment.yz);
        response += base.rgb * environment.x * EnvironmentSample(
            address,atlas.lastBand,atlas.base*exp2(-atlas.lastBand),atlas);
    }

    /*
     * Lights are packed on the CPU into the shared punctual-light representation.
     * Use its directional, point and spot attenuation for every supported lobe.
     */
    [loop]
    for (int i = 0; i < int(camera.w); ++i) {
        NxrPunctualSample incoming = NxrEvaluatePunctualLight(
            input.world,lights[i],cones[i],energy[i].w,decay[i/4][i%4]);
        float nl = saturate(dot(normal,incoming.direction));
#ifdef NXR_CLEARCOAT
        const float coatNl = coatWeight > 0 ? saturate(dot(coatNormal,incoming.direction)) : 0;
        if (max(nl,coatNl) <= 0 || incoming.attenuation <= 0) continue;
#else
        if (nl <= 0 || incoming.attenuation <= 0) continue;
#endif
#ifdef NXR_USE_SHADOWS
        incoming.attenuation *= NxrShadowVisibility(i,input.world,geometricNormal,lights[i].xyz,
            float2(input.position.x,shadowData.raster.x-input.position.y));
#endif
        float3 direct = diffuse * (1-transmission);
        if (standard || phong) {
            float3 halfway = Unit(incoming.direction+view);
            float nh = saturate(dot(normal,halfway));
            float vh = saturate(dot(view,halfway));
#ifdef NXR_CLEARCOAT
            if (coatNl > 0) {
                const float coatNh = saturate(dot(coatNormal,halfway));
                const float fresnel = Schlick((float3)0.04,1,vh).x;
                coatRadiance += fresnel*Ggx(coatRoughness,coatNl,coatNv,coatNh)*
                    energy[i].rgb*(coatNl*incoming.attenuation);
            }
#endif
            float3 fresnel = Schlick(f0,f90,vh);
            if (standard) {
#ifdef NXR_SUBSTRATE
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
                    direct *= 1-MaxChannel(Schlick(dielectric,dielectricF90,vh));
                }
                direct += fresnel*Ggx(roughness,nl,nv,nh)*compensation;
#ifdef NXR_SUBSTRATE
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
                direct += fresnel * (0.3183098861837907 * 0.25 * (specular.a*0.5+1) *
                                     pow(nh,specular.a));
            }
        }
        response += direct * energy[i].rgb * (nl * incoming.attenuation);
    }
    float3 emissive = emission.rgb;
    if (mapActive.w > 0) emissive *= emissiveMap.Sample(emissiveSampler,MaterialUv(input,3)).rgb;
    float3 outgoing = response+emissive;
#ifdef NXR_CLEARCOAT
    outgoing = outgoing*coatTransmittance+coatRadiance*coatWeight;
#endif
    const bool noFog = baseUvY.w > 0.0;
#ifdef NXR_ALPHA_HASH
    const float alpha = rasterCoverage.y > 0.0 ? coveredAlpha : 1.0;
    return ApplySceneFog(
        SceneOutput(float4(outgoing * alpha, alpha * opticalAlpha)),
        input.position, input.eyeDepth, noFog);
#else
    if (toCoverage) {
        clip(coveredAlpha > 0.0 ? 1.0 : -1.0);
        return CoverageColor(outgoing, coveredAlpha * opticalAlpha,
                             input.position, input.eyeDepth, noFog);
    }
    if (emission.w > 0.0) {
        clip(base.a - emission.w);
    }
    const float alpha = (materialRaster.w > 0 ? saturate(base.a) : 1.0) * materialRaster.x;
    float4 result = float4(outgoing*alpha,alpha*opticalAlpha);
    return ApplySceneFog(SceneOutput(result),input.position,input.eyeDepth,noFog);
#endif
#endif
}

float4 LitFragment(LitVarying input, bool front : SV_IsFrontFace) : SV_Target {
    return ShadeLit(input, 1, front, SceneClipCoverage(input.position));
}

float4 LitMappedFragment(LitVarying input, bool front : SV_IsFrontFace) : SV_Target {
    const float clipCoverage = SceneClipCoverage(input.position);
    return ShadeLit(input, image.Sample(materialSampler,input.uv), front, clipCoverage);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
