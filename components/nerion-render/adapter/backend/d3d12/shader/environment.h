/**
 * @file environment.h
 * @brief Sample the common prefiltered cubemap atlas using HLSL texture lookups.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_ENVIRONMENT_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_ENVIRONMENT_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Native face, band and gutter addressing shared by the lit and sky shaders.
 */
inline constexpr char kEnvironmentShader[] = R"hlsl(
#ifndef NXR_RENDER_ENVIRONMENT_REGISTER
#define NXR_RENDER_ENVIRONMENT_REGISTER t10
#endif
Texture2D environmentAtlas : register(NXR_RENDER_ENVIRONMENT_REGISTER);

struct EnvLayout {
    float2 extent;
    float base;
    float lastBand;
    bool linearAtlas;
};

EnvLayout AtlasLayout(float2 extent, bool linearAtlas) {
    EnvLayout result;
    result.extent = extent;
    result.base = float(int(extent.x)/3-2);
    result.lastBand = result.base == 512 ? 6 : 5;
    result.linearAtlas = linearAtlas;
    return result;
}

float3 CubeFace(float3 direction, float2 rotation) {
    float3 ray = float3(rotation.x*direction.x + rotation.y*direction.z, direction.y,
                        rotation.x*direction.z - rotation.y*direction.x);
    float3 axis = abs(ray);
    if (axis.x >= axis.y && axis.x >= axis.z) {
        bool positive = ray.x >= 0;
        float2 uv = float2(positive ? -ray.z : ray.z,-ray.y)*(0.5/max(axis.x,1e-15))+0.5;
        return float3(uv,positive ? 0 : 1);
    }
    if (axis.y >= axis.z) {
        bool positive = ray.y >= 0;
        float2 uv = float2(ray.x,positive ? ray.z : -ray.z)*(0.5/axis.y)+0.5;
        return float3(uv,positive ? 2 : 3);
    }
    bool positive = ray.z >= 0;
    float2 uv = float2(positive ? ray.x : -ray.x,-ray.y)*(0.5/axis.z)+0.5;
    return float3(uv,positive ? 4 : 5);
}

float3 NxrEnvironmentRay(float3 ray, float4 rotation) {
    /*
     * A level horizon stores cos(-yaw), sin(-yaw), 0, 0. For a tilted
     * panorama the same lanes hold the inverse quaternion in W Y X Z order.
     * Both paths are uniform across the draw, including the SSR fallback.
     */
    if (rotation.z == 0.0 && rotation.w == 0.0) {
        return float3(rotation.x * ray.x + rotation.y * ray.z, ray.y,
                      rotation.x * ray.z - rotation.y * ray.x);
    }
    float3 v = rotation.zyw;
    return ray + 2.0 * cross(v, cross(v, ray) + rotation.x * ray);
}

float4 EnvironmentAddress(float3 ray, float4 rotation) {
    float3 face = CubeFace(NxrEnvironmentRay(ray, rotation), float2(1, 0));
    float row = floor(face.z/3);
    float2 tile = float2(face.z-3*row,row);
    return float4(tile+saturate(face.xy),2*tile+1);
}

float3 EnvironmentSample(float4 address, float band, float nominal, EnvLayout atlas) {
    /*
     * Each roughness band has a one-texel cross-face gutter. Sample from level zero
     * so face discontinuities never influence the derivative or the selected band.
     */
    float2 uv = float2(0.5,0.5);
    if (atlas.base >= 0) {
        float lower = 2*(atlas.base+2);
        float halfBase = atlas.base*0.5;
        float2 origin = band < 2 ? float2(0,lower*band)
            : float2(3*(halfBase+2),lower+2*(halfBase-2*nominal+2*(band-2)));
        uv = (origin + max(8,nominal)*address.xy + address.zw)/atlas.extent;
    }
    float4 color = environmentAtlas.SampleLevel(linearClamp,uv,0);
    return atlas.linearAtlas ? color.rgb : color.rgb*color.a*16;
}

float3 EnvironmentBands(float3 ray, float bandPosition, float4 rotation, EnvLayout atlas) {
    float band = floor(bandPosition);
    float nominal = atlas.base*exp2(-band);
    float4 address = atlas.base < 0 ? 0 : EnvironmentAddress(ray,rotation);
    float3 sharp = EnvironmentSample(address,band,nominal,atlas);
    if (band >= atlas.lastBand || band == bandPosition || atlas.base < 0) return sharp;
    float3 soft = EnvironmentSample(address,band+1,nominal*0.5,atlas);
    return lerp(sharp,soft,bandPosition-band);
}

float3 EnvironmentRadiance(float3 ray, float roughness, float4 rotation, EnvLayout atlas) {
    float bandPosition = roughness*(2-roughness)*atlas.lastBand;
    return EnvironmentBands(ray, bandPosition, rotation, atlas);
}

float3 BoxProjected(float3 ray, float3 receiver, float4 origin, float3 low, float3 high) {
    if (origin.w == 0 || any(receiver < low) || any(receiver > high)) return ray;
    float3 magnitude = abs(ray);
    float3 bounds = lerp(low,high,step(0.0,ray));
    float3 distance = abs(bounds-receiver)/max(magnitude,1e-7);
    distance += (1-step(1e-7,magnitude))*3e38;
    float exitDistance = min(distance.x,min(distance.y,distance.z));
    float3 direction = (receiver-origin.xyz)+ray*exitDistance;
    return exitDistance < 3e38 && dot(direction,direction) > 1e-20 ? direction : ray;
}

/*
 * Project a ray differential onto the selected cube face. Compute the quotient
 * derivative in direction space so neither tile offsets nor MSAA helper lanes
 * can introduce jumps into the mip estimate.
 */
float3 SkyRotation(float3 ray, float2 rotation) {
    return float3(rotation.x * ray.x + rotation.y * ray.z, ray.y,
                  rotation.x * ray.z - rotation.y * ray.x);
}

float3 SkyGradient(float3 delta, float3 direction, float3 axis) {
    return delta - direction * (dot(delta, axis) / dot(direction, axis));
}

NXR_RENDER_COLOR_RESULT SkyFragment(Varying input) NXR_RENDER_COLOR_SEMANTIC {
    const float2 ndc = input.uv * float2(2,-2) + float2(-1,1);
    float3 ray = mul(transform,float4(ndc,1,0)).xyz;
    float4 cameraRay = mul(transform,float4(0,0,0,1));
    float3 exitAxis = 0;
    if (cameraRay.w != 0) {
        /*
         * Orthographic rays start on a plane through the environment cube. Match its
         * interior back face by finding the exit of the forward ray through that cube.
         */
        const float3 forward = cameraRay.xyz;
        const float3 inverse = 1.0 / (max(abs(forward),1e-9) * (2*step(0.0,forward)-1));
        const float3 a = (-0.5-ray)*inverse;
        const float3 b = (0.5-ray)*inverse;
        const float3 low = min(a,b), high = max(a,b);
        const float nearHit = max(low.x,max(low.y,low.z));
        const float farHit = min(high.x,min(high.y,high.z));
        clip(farHit-nearHit);
        ray += forward*farHit;
        exitAxis = farHit == high.x ? float3(1,0,0)
                 : farHit == high.y ? float3(0,1,0) : float3(0,0,1);
    }
    EnvLayout atlas = AtlasLayout(coverage.yz, tint.w > 0);
    float2 rotation = tint.yz;
    float mode = coverage.x;
    float bandPosition = mode * (2.0 - mode) * atlas.lastBand;
    if (mode < 0.0) {
        float4 columnX = mul(transform, float4(1,0,0,0));
        float4 columnY = mul(transform, float4(0,1,0,0));
        float3 stepX = columnX.xyz * columnX.w;
        float3 stepY = columnY.xyz * columnY.w;
        if (cameraRay.w != 0 && abs(dot(cameraRay.xyz, exitAxis)) > 1e-8) {
            /*
             * For an orthographic camera the origin moves across the exit plane.
             * Remove the part of its displacement parallel to the viewing ray.
             */
            stepX = SkyGradient(stepX, cameraRay.xyz, exitAxis);
            stepY = SkyGradient(stepY, cameraRay.xyz, exitAxis);
        }
        float3 direction = SkyRotation(ray, rotation);
        float3 axis = abs(direction);
        float major = max(axis.x, max(axis.y, axis.z));
        float3 face = major == axis.x ? float3(1,0,0)
                    : major == axis.y ? float3(0,1,0) : float3(0,0,1);
        float scale = 0.5 * atlas.base / max(major, 1e-8);
        float3 dx = SkyGradient(SkyRotation(stepX, rotation), direction, face) * scale;
        float3 dy = SkyGradient(SkyRotation(stepY, rotation), direction, face) * scale;
        atlas.lastBand = -mode;
        float area = max(dot(dx, dx), dot(dy, dy));
        bandPosition = min(0.5 * log2(max(1.0, area)), atlas.lastBand);
    }
    float3 color = EnvironmentBands(ray, bandPosition, float4(1, 0, 0, 0), atlas);
    float4 skyColor = float4(color*tint.x,1);
    return NXR_RENDER_COLOR_OUT(SceneOutput(skyColor));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
