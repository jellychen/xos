/**
 * @file environment.h
 * @brief Sample the common prefiltered cubemap atlas using HLSL texture lookups.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_ENVIRONMENT_H
#define NXR_ADAPTER_D3D12_SHADER_ENVIRONMENT_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Native face, band and gutter addressing shared by the lit and sky shaders.
 */
inline constexpr char kEnvironmentShader[] = R"hlsl(
#ifndef NXR_ENVIRONMENT_REGISTER
#define NXR_ENVIRONMENT_REGISTER t10
#endif
Texture2D environmentAtlas : register(NXR_ENVIRONMENT_REGISTER);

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

float4 EnvironmentAddress(float3 ray, float2 rotation) {
    float3 face = CubeFace(ray,rotation);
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

float3 EnvironmentRadiance(float3 ray, float roughness, float2 rotation, EnvLayout atlas) {
    float bandPosition = roughness*(2-roughness)*atlas.lastBand;
    float band = floor(bandPosition);
    float nominal = atlas.base*exp2(-band);
    float4 address = atlas.base < 0 ? 0 : EnvironmentAddress(ray,rotation);
    float3 sharp = EnvironmentSample(address,band,nominal,atlas);
    if (band >= atlas.lastBand || band == bandPosition || atlas.base < 0) return sharp;
    float3 soft = EnvironmentSample(address,band+1,nominal*0.5,atlas);
    return lerp(sharp,soft,bandPosition-band);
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

NXR_COLOR_RESULT SkyFragment(Varying input) NXR_COLOR_SEMANTIC {
    const float2 ndc = input.uv * float2(2,-2) + float2(-1,1);
    float3 ray = mul(transform,float4(ndc,1,0)).xyz;
    float4 cameraRay = mul(transform,float4(0,0,0,1));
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
    }
    float3 color = EnvironmentRadiance(ray,coverage.x,tint.yz,AtlasLayout(coverage.yz,tint.w > 0));
    float4 skyColor = float4(color*tint.x,1);
    return NXR_COLOR_OUT(SceneOutput(skyColor));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
