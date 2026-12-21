/**
 * @file raster.h
 * @brief HLSL for mesh raster, rectangle batches, premultiplied View composition and output
 * transfer.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_RASTER_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_RASTER_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Compile entry points independently. Scene transforms already use zero-to-one clip depth.
 */
inline constexpr char kRasterShader[] = R"hlsl(
cbuffer DrawParameters : register(b0) {
    column_major float4x4 transform;
    float4 tint;
    float4 coverage;
};
Texture2D image : register(t0);
SamplerState linearClamp : register(s0);
SamplerState pointClamp : register(s1);
SamplerState materialSampler : register(s2);

float2 TextureUv(float4 uv01, float4 uv23, float4 u, float4 v) {
    if (u.w < 0.0) return uv01.xy;
    float2 uv = u.w < 1.0 ? uv01.xy : u.w < 2.0 ? uv01.zw : u.w < 3.0 ? uv23.xy : uv23.zw;
    return float2(dot(u.xyz,float3(uv,1)),dot(v.xyz,float3(uv,1)));
}

struct Varying {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float eyeDepth : TEXCOORD7;
#ifdef NXR_RENDER_ALPHA_HASH
    float3 hashPosition : TEXCOORD8;
#endif
#ifdef NXR_RENDER_INSTANCED
    nointerpolation float3 instanceTint : TEXCOORD9;
#endif
#ifdef NXR_RENDER_BASIC_MAPS
    float4 basicExtra : TEXCOORD10;
    float2 basicOcclusion : TEXCOORD11;
#endif
#ifdef NXR_RENDER_BASIC_CUBE
    float3 cubeRay : TEXCOORD12;
    float3 cubeBack : TEXCOORD13;
    float2 cubeStrengthUv : TEXCOORD14;
#endif
};

Varying MeshVertex(float3 position : POSITION, float4 color : COLOR, float2 uv : TEXCOORD,
                   float2 uv1 : TEXCOORD1, float2 uv2 : TEXCOORD2, float2 uv3 : TEXCOORD3,
#ifdef NXR_RENDER_BASIC_CUBE
                   float3 vertexNormal : NORMAL,
#endif
                   uint index : SV_VertexID
#ifdef NXR_RENDER_INSTANCED
                   , uint instance : SV_InstanceID
#endif
                   ) {
    Varying result;
    result.color = coverage.y > 0.0 ? color : 1.0;
#ifdef NXR_RENDER_BASIC_CUBE
    float3 normal = vertexNormal;
#elif defined(NXR_RENDER_DEFORM)
    float3 normal = 0;
#endif
#ifdef NXR_RENDER_ALPHA_HASH
    result.hashPosition = position;
#endif
#ifdef NXR_RENDER_INSTANCED
    const bool compact = coverage.z != 0.0;
    const uint offset = InstanceOffset(instance, compact);
#ifdef NXR_RENDER_DEFORM
    float3 tangent = 0;
    const uint2 morph = InstanceMorph(offset, compact);
    MorphVertex(index, morph.x, morph.y, position, normal, tangent, result.color);
#endif
    result.position = InstanceClip(offset, compact, float4(position, 1),
                                   float3(transform[0][0], transform[1][0], transform[2][0]));
    result.instanceTint = InstanceTint(offset, compact);
#else
#ifdef NXR_RENDER_DEFORM
    float3 tangent = 0;
    Deform(index,coverage.zw,position,normal,tangent,result.color);
#endif
    result.position = mul(transform, float4(position, 1));
#endif
    result.eyeDepth = result.position.w;
    result.uv = TextureUv(float4(uv,uv1),float4(uv2,uv3),baseUvX,baseUvY);
#ifdef NXR_RENDER_BASIC_MAPS
    const float4 uv01 = float4(uv, uv1);
    const float4 uv23 = float4(uv2, uv3);
    result.basicExtra = float4(TextureUv(uv01, uv23, basicAlphaX, basicAlphaY),
                                TextureUv(uv01, uv23, basicLightX, basicLightY));
    result.basicOcclusion = TextureUv(uv01, uv23, basicAoX, basicAoY);
#endif
#ifdef NXR_RENDER_BASIC_CUBE
    /*
     * Drive the environment with the deformed world-space normal. Coarse Basic
     * meshes interpolate these vertex rays rather than shading a ray per fragment.
     */
#ifdef NXR_RENDER_INSTANCED
    const float4x4 cubeModel = InstanceModel(offset, compact);
    const float4x4 cubeNormal = InstanceNormal(offset, compact);
#else
    const float4x4 cubeModel = basicCubeModel;
    const float4x4 cubeNormal = basicCubeNormal;
#endif
    const float3 world = mul(cubeModel, float4(position, 1.0)).xyz;
    const float3 frameNormal = mul(cubeNormal, float4(normal, 0.0)).xyz;
    const float3 worldNormal = frameNormal * rsqrt(max(dot(frameNormal, frameNormal), 1e-20));
    const float3 incident = NxrBasicCubeIncident(world, basicCubeEye);
    result.cubeRay = NxrBasicCubeRay(incident, worldNormal, basicCube.controls);
    result.cubeBack = (int(basicCube.controls.w) & 9) == 9
        ? refract(incident, -worldNormal, basicCube.controls.y) : 0.0;
    result.cubeStrengthUv = TextureUv(uv01, uv23, basicCubeStrengthX, basicCubeStrengthY);
#endif
    return result;
}

Varying CanvasVertex(uint index : SV_VertexID, float4 bounds : POSITION, float4 color : COLOR) {
    Varying result;
    float2 corner = float2(index & 1, index >> 1);
    result.position = float4(bounds.xy + corner * bounds.zw, 0, 1);
    result.uv = 0;
    result.color = color;
    result.eyeDepth = 0;
#ifdef NXR_RENDER_ALPHA_HASH
    result.hashPosition = 0;
#endif
#ifdef NXR_RENDER_INSTANCED
    result.instanceTint = 1;
#endif
#ifdef NXR_RENDER_BASIC_MAPS
    result.basicExtra = 0;
    result.basicOcclusion = 0;
#endif
#ifdef NXR_RENDER_BASIC_CUBE
    result.cubeRay = 0;
    result.cubeBack = 0;
    result.cubeStrengthUv = 0;
#endif
    return result;
}

float4 SolidFragment(Varying input) : SV_Target {
    return float4(input.color.rgb * input.color.a, input.color.a);
}

Varying ScreenVertex(uint index : SV_VertexID) {
    Varying result;
    result.uv = float2((index << 1) & 2, index & 2);
    result.position = float4(result.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    result.color = 1;
    result.eyeDepth = 0;
#ifdef NXR_RENDER_ALPHA_HASH
    result.hashPosition = 0;
#endif
#ifdef NXR_RENDER_INSTANCED
    result.instanceTint = 1;
#endif
#ifdef NXR_RENDER_BASIC_MAPS
    result.basicExtra = 0;
    result.basicOcclusion = 0;
#endif
#ifdef NXR_RENDER_BASIC_CUBE
    result.cubeRay = 0;
    result.cubeBack = 0;
    result.cubeStrengthUv = 0;
#endif
    return result;
}

float4 CompositeFragment(Varying input) : SV_Target {
    float4 color;
    float2 offset = tint.zw;
    /*
     * Eevee Film uses a Gaussian fit of the Blackman-Harris reconstruction
     * filter. A radius of 1.5 pixels limits the gather to a 3 by 3 footprint.
     * Keep the ordinary composite on its single filtered texture lookup.
     */
    if (dot(offset, offset) > 0.0) {
        uint w, h;
        image.GetDimensions(w, h);
        int2 extent = int2(w, h);
        int2 center = int2(input.uv * float2(extent));
        float weightSum = 0.0;
        color = float4(0.0, 0.0, 0.0, 0.0);
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                float2 delta = float2(float(x), float(y)) + offset;
                float distance2 = dot(delta, delta);
                if (distance2 < 2.25) {
                    int2 pixel = clamp(center + int2(x, y), int2(0, 0), extent - int2(1, 1));
                    float4 tap = image.Load(int3(pixel, 0));
                    /*
                     * Use YCoCg luminance to bound the influence of an isolated
                     * HDR highlight before it enters the linear accumulation.
                     */
                    float light = max(0.0, dot(tap.rgb, float3(0.25, 0.5, 0.25)));
                    float weight = exp(-0.5 * distance2 / (2.25 * 0.284 * 0.284)) / (4.0 + light);
                    color += tap * weight;
                    weightSum += weight;
                }
            }
        }
        color /= weightSum;
    } else {
        color = image.Sample(linearClamp, input.uv);
    }
    float luminance = dot(color.rgb, float3(0.2126, 0.7152, 0.0722));
    color.rgb = lerp(color.rgb, luminance.xxx, tint.x);
    return color * tint.y;
}

float4 DownsampleFragment(Varying input) : SV_Target {
    /*
     * Each descriptor exposes just the preceding mip. Sampling its normalized pixel
     * centers preserves premultiplied alpha and also handles odd extents.
     */
    return image.SampleLevel(linearClamp,input.uv,0);
}

float3 Aces(float3 color) {
    const float3x3 inputMatrix = {0.59719,0.35458,0.04823, 0.07600,0.90834,0.01566,
                                  0.02840,0.13383,0.83777};
    const float3x3 outputMatrix = {1.60475,-0.53108,-0.07367, -0.10208,1.10813,-0.00605,
                                   -0.00327,-0.07276,1.07602};
    color = mul(inputMatrix, color / 0.6);
    return mul(outputMatrix,(color * (color + 0.0245786) - 0.000090537) /
                            (color * (0.983729 * color + 0.4329510) + 0.238081));
}

float3 Agx(float3 color) {
    const float3x3 to2020 = {0.6274,0.3293,0.0433, 0.0691,0.9195,0.0113, 0.0164,0.088,0.8956};
    const float3x3 inset = {0.85662715,0.09512124,0.04825161, 0.13731897,0.76124199,0.10143904,
                             0.11189821,0.07679942,0.81130237};
    const float3x3 outset = {1.12710058,-0.11060664,-0.01649394, -0.14132976,1.15782370,-0.01649394,
                             -0.14132976,-0.11060664,1.25193641};
    const float3x3 toSrgb = {1.6605,-0.5876,-0.0728, -0.1246,1.1329,-0.0083, -0.0182,-0.1006,1.1187};
    float3 x = saturate((log2(max(mul(inset,mul(to2020,color)),1e-10)) + 12.47393) / 16.5);
    float3 x2 = x*x;
    float3 y = x2*x2*(15.5*x2-40.14*x+31.96) + x2*(0.4298-6.868*x)+0.1191*x-0.00232;
    return mul(toSrgb,pow(max(mul(outset,y),0),2.2));
}

/*
 * Preserve all three channels on the same arithmetic path at the shoulder.
 * A zero peak needs a finite denominator even when both sides are evaluated.
 */
float3 Neutral(float3 exposed) {
    const float darkest = min(exposed.r, min(exposed.g, exposed.b));
    const float offset = darkest < 0.08 ? darkest * (1.0 - 6.25 * darkest) : 0.04;
    const float3 color = exposed - offset;
    const float peak = max(color.r, max(color.g, color.b));
    const float shoulder = 0.76;
    const float range = 1.0 - shoulder;
    const float compressed = 1.0 - range * range / (max(peak - shoulder, 0.0) + range);
    const float chroma = 1.0 / (1.0 + 0.15 * max(peak - compressed, 0.0));
    const float3 mapped = lerp(compressed.xxx, color * (compressed / max(peak, shoulder)), chroma);
    return peak < shoulder ? color : mapped;
}

/*
 * Convert nonnegative straight RGB to display space. A scene can still mix
 * these highlights with fog before the attachment clamps individual samples.
 */
float3 DisplaySrgb(float3 rgb, float exponent) {
    return lerp(12.92*rgb,1.055*pow(rgb,exponent)-0.055,step(0.0031308,rgb));
}

float4 OutputColor(float4 color, float4 encoding, float exponent) {
    /*
     * Floating-point additive passes can accumulate coverage above one.
     * Limit coverage before unpremultiplying so the output curve sees the
     * accumulated radiance at full opacity.
     */
    const float alpha = saturate(color.a);
    if (alpha <= 0) return 0;
    float3 rgb = max(color.rgb / alpha, 0);
    if (encoding.w > 0) {
        rgb = lerp(rgb/12.92,pow((rgb+0.055)/1.055,2.4),step(0.04045,rgb));
    } else {
        if (encoding.y > 0 && encoding.y < 7) rgb *= encoding.x;
        if (encoding.y == 1) rgb = Aces(rgb);
        if (encoding.y == 2) rgb /= 1+rgb;
        if (encoding.y == 4) {
            rgb = max(rgb-0.004,0);
            rgb = pow(rgb*(6.2*rgb+0.5)/(rgb*(6.2*rgb+1.7)+0.06),2.2);
        }
        if (encoding.y == 5) rgb = Agx(rgb);
        if (encoding.y == 6) rgb = Neutral(rgb);
        rgb = saturate(rgb);
        if (encoding.z > 0) rgb = DisplaySrgb(rgb, exponent);
    }
    return float4(rgb*alpha,alpha);
}

float4 SceneOutput(float4 color) {
    /*
     * The negative height flag also identifies a display-space MSAA resolve. Reuse the
     * View's transfer settings so the per-draw signature remains within 64 DWORDs.
     */
    if (fogRange.w >= 0) return color;
    /*
     * Positive fog modes use the direct sRGB resolve without a tone curve.
     * Clipping the straight color here darkens bright surfaces in partial fog.
     * Restore premultiplication before ApplySceneFog blends the two radiances.
     */
    /*
     * Keep r187 canvas rounding independent of the fullscreen output transform.
     * A different exponent can move a single sample into the next byte.
     */
    const float canvasExponent = 0.41666;
    if (fogColor.w > 0.0) {
        const float alpha = saturate(color.a);
        if (alpha <= 0.0) return 0.0;
        return float4(DisplaySrgb(max(color.rgb / alpha, 0.0), canvasExponent) * alpha, alpha);
    }
    const float curve = fogColor.w == -2 ? 1 : fogColor.w == -1 ? 6 : 0;
    return OutputColor(color,float4(fogDepth.x,curve,1,0), canvasExponent);
}

/*
 * A replace draw deposits the whole RGB in each selected sample. Only blending
 * premultiplies RGB. Preserve source alpha for the hardware sample mask in both cases.
 */
float4 CoverageColor(float3 rgb, float alpha, float4 position, float eyeDepth, bool noFog) {
    const float storedAlpha = rasterCoverage.y > 0.0 ? alpha : 1.0;
    const float4 value = SceneOutput(float4(rgb * storedAlpha, storedAlpha));
    return float4(ApplySceneFog(value, position, eyeDepth, noFog).rgb, alpha);
}

/*
 * A derivative of the sampled alpha can read an unshaded helper at a triangle
 * edge. Derive the UV steps from the interpolants and sample both neighbors
 * explicitly, only where the initial coverage reports a fractional result.
 */
float MappedAlphaCoverage(float2 uv, float2 alphaUv, float vertexAlpha, float mapAlpha,
                          float opacity, float clipCoverage, float cutoff, float2 rasterPosition,
                          bool colorAlpha, bool greenAlpha, Texture2D alphaTexture,
                          SamplerState alphaSampler) {
    const float alpha = mapAlpha * vertexAlpha * opacity * clipCoverage;
    const float initial = AlphaCoverage(alpha, cutoff);
    const float2 dx = ddx_fine(uv);
    const float2 dy = ddy_fine(uv);
    const float2 alphaDx = ddx_fine(alphaUv);
    const float2 alphaDy = ddy_fine(alphaUv);
    const float2 colorStep = float2(ddx_fine(vertexAlpha), ddy_fine(vertexAlpha));
    const float2 clipStep = float2(ddx_fine(clipCoverage), ddy_fine(clipCoverage));
    [branch]
    if (initial <= 0.0 || initial >= 1.0) {
        return initial;
    }

    const float2 lane = 1.0 - 2.0 * float2(uint2(rasterPosition) & 1u);
    const float2 right = uv + lane.x * dx;
    const float2 down = uv + lane.y * dy;
    float2 sampledAlpha = 1.0;
    if (colorAlpha) {
        sampledAlpha = float2(image.SampleGrad(materialSampler, right, dx, dy).a,
                              image.SampleGrad(materialSampler, down, dx, dy).a);
    }
    if (greenAlpha) {
        const float2 nextX = alphaUv + lane.x * alphaDx;
        const float2 nextY = alphaUv + lane.y * alphaDy;
        sampledAlpha *= float2(alphaTexture.SampleGrad(alphaSampler, nextX, alphaDx, alphaDy).g,
                               alphaTexture.SampleGrad(alphaSampler, nextY, alphaDx, alphaDy).g);
    }
    const float2 adjacent = sampledAlpha * (vertexAlpha + lane * colorStep) *
        opacity * saturate(clipCoverage + lane * clipStep);
    const float2 difference = abs(adjacent - alpha);
    return ResolveAlphaCoverage(alpha, cutoff, difference.x + difference.y);
}

/*
 * Point sprites use the same generated coordinates for both coverage images.
 */
float MappedAlphaCoverage(float2 uv, float vertexAlpha, float mapAlpha, float opacity,
                          float clipCoverage, float cutoff, float2 rasterPosition,
                          bool colorAlpha, bool greenAlpha, Texture2D alphaTexture,
                          SamplerState alphaSampler) {
    return MappedAlphaCoverage(uv, uv, vertexAlpha, mapAlpha, opacity, clipCoverage,
        cutoff, rasterPosition, colorAlpha, greenAlpha, alphaTexture, alphaSampler);
}

/*
 * The base texture already occupies the common shader binding on every mesh.
 */
float MappedAlphaCoverage(float2 uv, float vertexAlpha, float mapAlpha, float opacity,
                          float clipCoverage, float cutoff, float2 rasterPosition) {
    return MappedAlphaCoverage(uv, vertexAlpha, mapAlpha, opacity, clipCoverage, cutoff,
                               rasterPosition, true, false, image, materialSampler);
}

/*
 * Keep the source mesh coordinates for the stochastic test. Morph and skin
 * change the rasterized silhouette without moving the noise grid relative to the mesh.
 */
float4 MeshColor(float4 texel, Varying input, float clipCoverage, float mappedCoverage) {
    const float cutoff = coverage.x;
#ifdef NXR_RENDER_INSTANCED
    const float3 rgb = texel.rgb * input.instanceTint;
#else
    const float3 rgb = texel.rgb * tint.rgb;
#endif
    const bool noFog = baseUvY.w > 0.0;
#ifdef NXR_RENDER_ALPHA_HASH
    float alpha = texel.a * tint.a * clipCoverage;
    if (kAlphaToCoverage) {
        alpha = mappedCoverage >= 0.0 ? mappedCoverage : AlphaCoverage(alpha, cutoff);
    } else {
        clip(alpha - cutoff);
    }
    clip(alpha - AlphaHashThreshold(input.hashPosition));
    const float storedAlpha = rasterCoverage.y > 0.0 ? alpha : 1.0;
    return CoverageColor(rgb, storedAlpha, input.position, input.eyeDepth, noFog);
#else
    if (kAlphaToCoverage) {
        const float alpha = mappedCoverage >= 0.0 ? mappedCoverage : AlphaCoverage(
            tint.a * clipCoverage * (cutoff == -1.0 ? 1.0 : texel.a), cutoff);
        clip(alpha > 0.0 ? 1.0 : -1.0);
        return CoverageColor(rgb, alpha, input.position, input.eyeDepth, noFog);
    }
    if (cutoff > 0.0) {
        clip(texel.a - cutoff);
    }
    const float alpha = cutoff < -1.0 ? texel.a * tint.a : tint.a;
    return ApplySceneFog(
        SceneOutput(float4(rgb * alpha, alpha)), input.position, input.eyeDepth, noFog);
#endif
}

NXR_RENDER_COLOR_RESULT MeshFragment(Varying input) NXR_RENDER_COLOR_SEMANTIC {
    return NXR_RENDER_COLOR_OUT(ScaleBlendSource(MeshColor(input.color, input, SceneClipCoverage(input.position), -1.0)));
}

NXR_RENDER_COLOR_RESULT MappedFragment(Varying input) NXR_RENDER_COLOR_SEMANTIC {
    const float clipCoverage = SceneClipCoverage(input.position);
    const float4 texel = image.Sample(materialSampler,input.uv);
    float mappedCoverage = -1.0;
    if (kAlphaToCoverage && coverage.x > 0.0) {
        mappedCoverage = MappedAlphaCoverage(input.uv, input.color.a, texel.a, tint.a,
                                             clipCoverage, coverage.x, input.position.xy);
    }
    return NXR_RENDER_COLOR_OUT(ScaleBlendSource(MeshColor(texel * input.color, input, clipCoverage, mappedCoverage)));
}

float4 OutputFragment(Varying input) : SV_Target {
    return OutputColor(image.Sample(pointClamp, input.uv), tint, 1.0 / 2.4);
}
)hlsl";

/**
 * @brief Transfer the native resolved texel, preserving premultiplied color and alpha.
 */
inline constexpr char kOutputCopyShader[] = R"hlsl(
float4 OutputCopyFragment(Varying input) : SV_Target {
    /*
     * Position is atlas-relative. The fullscreen triangle interpolates UV from
     * zero to one inside the destination viewport, including offset cube faces.
     * Each covered pixel center maps to one source texel without filtering.
     */
    uint width, height;
    image.GetDimensions(width, height);
    return image.Load(int3(int2(input.uv * float2(width, height)), 0));
}
)hlsl";

/**
 * @brief Combine row reversal and the four-sample resolve in one GPU operation.
 * @details The attachment already holds the scene's requested color encoding.
 *          Average RGBA in that encoding, preserving premultiplied transparency.
 */
inline constexpr char kMirroredResolveShader[] = R"hlsl(
Texture2DMS<float4, 4> samples : register(t0);

float4 MirroredResolveFragment(float4 position : SV_Position) : SV_Target {
    uint width, height, count;
    samples.GetDimensions(width, height, count);
    const int2 pixel = int2(int(position.x), int(height) - 1 - int(position.y));
    return 0.25 * (samples.Load(pixel, 0) + samples.Load(pixel, 1)
                 + samples.Load(pixel, 2) + samples.Load(pixel, 3));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
