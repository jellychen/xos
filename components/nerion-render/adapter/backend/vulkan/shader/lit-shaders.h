/**
 * @file lit-shaders.h
 * @brief GLSL entry points for Vulkan's forward Phong and metallic-roughness draws.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_LIT_SHADERS_H
#define NXR_RENDER_ADAPTER_VULKAN_LIT_SHADERS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Shared draw data in both shader stages, packed by VulkanLitFrame.
 */
inline constexpr auto vulkanLitMaterial = R"glsl(
layout(std140,set=2,binding=0) uniform DrawMaterial {
    mat4 model;
    mat4 normalMatrix;
    vec4 material[76];
};
)glsl";

/**
 * @brief Apply position, normal, and tangent morphs before skinning and displacement.
 */
inline constexpr auto vulkanLitVertex = R"glsl(
layout(std140,set=2,binding=1) uniform SceneLighting { Lighting lighting; };
layout(location=0) in vec3 position;
layout(location=1) in vec2 uv;
layout(location=2) in vec3 normal;
layout(location=3) in vec4 tangent;
layout(location=4) in vec2 uv1;
layout(location=5) in vec2 uv2;
layout(location=6) in vec2 uv3;
#ifdef NXR_RENDER_VERTEX_COLORS
layout(location=7) in vec4 vertexColor;
#endif
#if defined(NXR_RENDER_VERTEX_COLORS) || defined(NXR_RENDER_MESH_INSTANCES)
layout(location=6) out vec4 interpolatedColor;
#endif
layout(location=0) out vec2 texcoord;
layout(location=4) out vec4 uv01;
layout(location=5) out vec4 uv23;
layout(location=1) out vec3 worldPosition;
layout(location=2) out vec3 worldNormal;
layout(location=3) out vec4 worldTangent;
layout(location=7) out vec3 worldBitangent;
layout(location=10) out vec2 parametric;
layout(location=11) out vec3 generator;
layout(location=12) out vec4 layerColor;
layout(location=13) out vec3 graphTangent;
layout(location=8) out vec2 clipDepth;
layout(location=9) out vec3 hashPosition;
layout(push_constant) uniform DrawParameters {
    mat4 transform;
    vec4 tint;
    uvec4 offsets;
} drawParameters;
layout(set=1,binding=9) uniform sampler2D displacementMap;

#ifdef NXR_RENDER_DEFORMED
layout(std430,set=0,binding=0) readonly buffer Geometry { uvec4 streams[]; };
layout(std430,set=0,binding=1) readonly buffer Pose { uvec4 data[]; };

mat4 NxrJoint(uint joint, uint base) {
    uint i = base + joint * 4u;
    return mat4(uintBitsToFloat(data[i]), uintBitsToFloat(data[i+1u]),
                uintBitsToFloat(data[i+2u]), uintBitsToFloat(data[i+3u]));
}

void NxrDeform(inout vec3 position, inout vec3 normal, inout vec3 tangent, inout vec4 color) {
    const uint index = uint(gl_VertexIndex);
    const uvec4 offsets = drawParameters.offsets;
    uint first = offsets.z;
    uint count = offsets.w;
    if (count != 0u && data[first].z == 0xfffffffdu) {
        // Apply the base RGB multiplier before visiting the colored target records.
        color.rgb *= uintBitsToFloat(data[first].xyw);
        ++first;
        --count;
    }
    for (uint k = 0; k < count; ++k) {
        uvec4 entry = data[first + k];
        const float weight = uintBitsToFloat(entry.w);
        // Color records carry RGBA deltas beside the position, normal and tangent records.
        if (entry.z == 0xfffffffeu) {
#ifdef NXR_RENDER_VERTEX_COLORS
            color += uintBitsToFloat(streams[entry.y + index]) * weight;
#endif
            continue;
        }
        if (entry.x != 0xffffffffu) {
            position += uintBitsToFloat(streams[entry.x + index]).xyz * weight;
        }
        if (entry.y != 0xffffffffu) {
            normal += uintBitsToFloat(streams[entry.y + index]).xyz * weight;
        }
        if (entry.z != 0xffffffffu) {
            tangent += uintBitsToFloat(streams[entry.z + index]).xyz * weight;
        }
    }
    if (offsets.x != 0xffffffffu) {
        const uint start = offsets.x + index * 2u;
        const uvec4 joints = uvec4(uintBitsToFloat(streams[start]));
        const vec4 weights = uintBitsToFloat(streams[start + 1u]);
        const mat4 skin = NxrJoint(joints.x, offsets.y) * weights.x
                        + NxrJoint(joints.y, offsets.y) * weights.y
                        + NxrJoint(joints.z, offsets.y) * weights.z
                        + NxrJoint(joints.w, offsets.y) * weights.w;
        position = (skin * vec4(position, 1.0)).xyz;
        normal = mat3(skin) * normal;
        tangent = mat3(skin) * tangent;
    }
}
#endif

void main() {
    hashPosition = position;
    vec3 p = position;
    vec3 n = normal;
    vec3 t = tangent.xyz;
#ifdef NXR_RENDER_VERTEX_COLORS
    vec4 color = vertexColor;
#else
    vec4 color = vec4(1.0);
#endif
#ifdef NXR_RENDER_DEFORMED
    NxrDeform(p, n, t, color);
#endif
#ifdef NXR_RENDER_MESH_INSTANCES
    const uint start = NxrInstanceStart(drawParameters.offsets, uint(gl_InstanceIndex));
    NxrInstanceMorph(start, uint(gl_VertexIndex), drawParameters.offsets.w,
                     p, n, t, color);
#endif
    bool secondary = material[12].w > 0.0;
    uv01 = vec4(uv, secondary ? uv1 : vec2(0.0));
    uv23 = secondary ? vec4(uv2, uv3) : vec4(0.0);
    if (material[4].w > 0.0 && dot(n, n) > 0.0) {
        vec2 displacementUv = NxrTextureUv(uv01, uv23, material[21], material[22]);
        float height = textureLod(displacementMap, displacementUv, 0.0).r * material[4].y + material[4].z;
        p += normalize(n) * height;
    }
    const vec4 local = vec4(p, 1.0);
#ifdef NXR_RENDER_MESH_INSTANCES
    const mat4 transform = NxrInstanceClip(start, drawParameters.offsets);
    const mat4 model = NxrInstanceModel(start, drawParameters.offsets.w);
    const mat4 normalMatrix = NxrInstanceNormal(start, drawParameters.offsets.w);
    gl_Position = transform * local;
#else
    gl_Position = drawParameters.transform * local;
#endif
    clipDepth = gl_Position.zw;
    texcoord = NxrTextureUv(uv01, uv23, material[11], material[12]);
    worldPosition = (model * local).xyz;
    const vec3 world = mat3(normalMatrix) * n;
    vec2 xy = position.xy - vec2(material[14].w,material[16].w);
    generator = model[1].xyz * (xy.x * material[18].w) -
                model[0].xyz * (xy.y * material[20].w);
    int slot = gl_VertexIndex % 3;
    parametric = slot == 2 ? vec2(0) : (slot == 0 ? vec2(1,0) : vec2(0,1));
    worldNormal = world * inversesqrt(max(dot(world, world), 1e-20));
    worldTangent = vec4(mat3(model) * t, tangent.w * normalMatrix[3][3]);
    graphTangent = mat3(normalMatrix) * t;
    graphTangent *= inversesqrt(max(dot(graphTangent,graphTangent),1e-20));
    worldBitangent = vec3(0.0);
    if (material[8].w > 0.0 && abs(worldTangent.w) > 0.5) {
        // Resolve each axis at the vertices before interpolating the glTF tangent frame.
        vec3 tAxis = worldTangent.xyz * inversesqrt(max(dot(worldTangent.xyz, worldTangent.xyz), 1e-20));
        vec3 bAxis = cross(worldNormal, tAxis);
        worldTangent.xyz = tAxis;
        worldBitangent = bAxis * (worldTangent.w * inversesqrt(max(dot(bAxis, bAxis), 1e-20)));
    }
    // Recycle the tangent lanes for Basic's interpolated rays without adding varyings.
    if (NxrBasicCubeEnabled(material[5].y, material[10])) {
        vec4 eye = lighting.eyeDirection.w > 0.0
            ? vec4(-lighting.eyeDirection.xyz, 0.0) : vec4(lighting.camera.xyz, 1.0);
        vec3 incident = NxrBasicCubeIncident(worldPosition, eye);
        worldTangent.xyz = NxrBasicCubeRay(incident, worldNormal, material[10]);
        if ((int(material[10].w) & 9) == 9) {
            worldBitangent = refract(incident, -worldNormal, material[10].y);
        }
    }
    layerColor = color;
    if (material[22].w != 0.0) color = vec4(1.0);
#ifdef NXR_RENDER_MESH_INSTANCES
    interpolatedColor = color * NxrInstanceTint(start, drawParameters.offsets.w);
#elif defined(NXR_RENDER_VERTEX_COLORS)
    interpolatedColor = color;
#endif
}
)glsl";

/**
 * @brief Adapt GLSL coverage, derivative direction and texture bindings to Vulkan.
 */
inline constexpr auto vulkanLitFragmentDefines = R"glsl(
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define float3x3 mat3
#define float4x4 mat4
#define int2 ivec2
#define NXR_RENDER_CONSTANT const
#define NXR_RENDER_AREA_BINDING(slot) layout(std140,set=2,binding=slot)
#define NXR_RENDER_AREA_PARAMETERS
#define NXR_RENDER_AREA_ARGUMENTS
#define NXR_RENDER_AREA_VIEW
#define NXR_RENDER_AREA_ACCUMULATOR inout float3
#define NXR_RENDER_DX dFdx
#define NXR_RENDER_DY(value) (-dFdy(value))
#define rsqrt inversesqrt
#define NXR_RENDER_SAMPLE(map,coord) texture(map,coord)
#define NXR_RENDER_DFG(uv) NxrDfgLookup(uv, nxrExtendedPbr && material[60].x >= 0.0)
#define NXR_RENDER_MAP_UV(slot) NxrTextureUv(uv01, uv23, material[11+2*(slot)], material[12+2*(slot)])
#define NXR_RENDER_TRANSFORM_NORMAL(value) (mat3(normalMatrix) * (value))
#define NXR_RENDER_DISCARD() discard
#ifdef NXR_RENDER_AMBIENT_GUIDES
#define NXR_RENDER_OUTPUT(color) outputColor = color; guideNormal = vec4(normal, (materialMaps & 262144) != 0 ? -roughness : roughness); guideResponse = NxrPackScreenResponse(ambientDiffuse * coatTransmittance, diffuseResponse, specularResponse)
#else
#define NXR_RENDER_OUTPUT(color) outputColor = color
#endif
#define NXR_RENDER_ALPHA_TEST true
#define NXR_RENDER_CLEARCOAT
// The pipeline selects the material family without changing the fragment interface.
layout(constant_id=0) const bool nxrExtendedPbr = true;
layout(constant_id=1) const bool nxrPbrMaterial = false;
)glsl";

/**
 * @brief Bind the same material data sampler operations in forward and masked shadow fragments.
 */
inline constexpr auto vulkanMaterialDataDefines = R"glsl(
#define NXR_RENDER_DATA_PARAMETERS
#define NXR_RENDER_DATA_ARGUMENTS
#define NXR_RENDER_DATA_NATIVE(uv) NXR_RENDER_SAMPLE(dfgMap,uv)
#define NXR_RENDER_DATA_NATIVE_LOD(uv,lod) textureLod(dfgMap,uv,lod)
#define NXR_RENDER_DATA_READ(pixel) texelFetch(dfgMap,pixel,0)
#define NXR_RENDER_DATA_LOD(uv,extent) textureQueryLod(dfgMap, (uv) * vec2(extent) / vec2(textureSize(dfgMap, 0))).y
#define NXR_RENDER_SAMPLE_DATA(slot,uv) NxrDataSample(NXR_RENDER_DATA_ARGUMENTS uv, material[53+(slot)], int(material[60].x), int(material[60+((slot)+1)/4][((slot)+1)%4]))
#define NXR_RENDER_ALPHA_UV NxrTextureUv(uv01, uv23, material[62], material[63])
)glsl";

/**
 * @brief Bind the view light block and the immutable material maps.
 */
inline constexpr auto vulkanLitFragmentInputs = R"glsl(
#ifdef NXR_RENDER_AMBIENT_GUIDES
layout(location=1) out vec4 guideNormal;
layout(location=2) out uvec4 guideResponse;
#endif
layout(std140,set=2,binding=1) uniform Lights { Lighting lighting; };
layout(std140,set=2,binding=2) uniform DfgTable { uvec4 dfgTable[960]; };
#ifdef NXR_RENDER_VERTEX_COLORS
layout(location=6) in vec4 interpolatedColor;
#endif
layout(set=1,binding=0) uniform sampler2D baseMap;
layout(set=1,binding=1) uniform sampler2D propertyMap;
layout(set=1,binding=2) uniform sampler2D surfaceMap;
layout(set=1,binding=3) uniform sampler2D emissiveMap;
layout(set=1,binding=4) uniform sampler2D aoMap;
layout(set=1,binding=5) uniform sampler2D dfgMap;
layout(set=1,binding=6) uniform sampler2D environmentMap;
layout(set=1,binding=7) uniform sampler2D specularIntensityMap;
layout(set=1,binding=8) uniform sampler2D specularColorMap;
layout(set=1,binding=12) uniform sampler2D clearcoatMap;
layout(set=1,binding=13) uniform sampler2D clearcoatRoughnessMap;
layout(set=1,binding=14) uniform sampler2D clearcoatNormalMap;
#ifdef NXR_RENDER_TRANSMISSION
layout(set=1,binding=10) uniform sampler2D transmissionMap;
layout(set=1,binding=11) uniform sampler2D thicknessMap;
layout(set=3,binding=0) uniform sampler2D backdropMap;
#define NXR_RENDER_BACKDROP_PARAMETERS
#define NXR_RENDER_BACKDROP_ARGUMENTS
#define NXR_RENDER_BACKDROP_SIZE(lod) vec2(textureSize(backdropMap, int(lod)))
// The shared projection is bottom-up, while Vulkan color captures use top-down image rows.
#define NXR_RENDER_BACKDROP_SAMPLE(uv,lod) textureLod(backdropMap, vec2((uv).x, 1.0 - (uv).y), lod)
#endif
layout(location=0) in vec2 texcoord;
layout(location=4) in vec4 uv01;
layout(location=5) in vec4 uv23;
layout(location=1) in vec3 worldPosition;
layout(location=2) in vec3 worldNormal;
layout(location=3) in vec4 worldTangent;
layout(location=7) in vec3 worldBitangent;
layout(location=10) in vec2 parametric;
layout(location=11) in vec3 generator;
layout(location=12) in vec4 layerColor;
layout(location=13) in vec3 graphTangent;
layout(location=8) in vec2 clipDepth;
layout(location=9) in vec3 hashPosition;
layout(location=0) out vec4 outputColor;
)glsl";

/**
 * @brief Read the front face selected by the pipeline before evaluating the material.
 */
inline constexpr auto vulkanLitFragmentEntry = R"glsl(
void main() {
    wireJacobian = mat2(dFdx(parametric), dFdy(parametric));
    wirePlane = mat2x3(dFdx(worldPosition), dFdy(worldPosition));
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(
        gl_FragCoord, lighting.raster.clipping, rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard;
    }
    const vec2 uv = texcoord;
    // The pipeline already reverses winding for mirrored transforms and culls single-sided backs.
    const float face = gl_FrontFacing ? 1.0 : -1.0;
)glsl";

/**
 * @brief Sample sky radiance only at pixels that survive the far-depth test.
 */
inline constexpr auto vulkanSkyFragment = R"glsl(
layout(early_fragment_tests) in;

void main() {
    NxrRadianceLayout atlas = NxrRadianceAtlas(environmentMap, material[10].w < 0.0);
    vec4 rotation = vec4(material[10].yz, material[9].zw);
    float mode = material[9].y;
    float bandPosition = mode * (2.0 - mode) * atlas.lastBand;
    if (mode < 0.0) {
        /*
         * Differentiate the continuous cube surface before unfolding faces into tiles.
         * Adjacent pixels straddling a seam must not select the coarsest sky level.
         */
        vec3 direction = NxrEnvironmentRay(worldPosition, rotation);
        vec3 axis = abs(direction);
        vec3 surface = direction * (0.5 * atlas.base / max(max(axis.x, axis.y), max(axis.z, 1e-8)));
        vec3 dx = dFdx(surface);
        vec3 dy = dFdy(surface);
        atlas.lastBand = -mode;
        float area = max(dot(dx, dx), dot(dy, dy));
        bandPosition = min(0.5 * log2(max(1.0, area)), atlas.lastBand);
    }
    vec3 sky = NxrEnvironmentBands(environmentMap, worldPosition, bandPosition, rotation, atlas);
    outputColor = NxrFogged(vec4(sky * material[10].x, 1.0), lighting.raster.fog, 1.0);
#ifdef NXR_RENDER_AMBIENT_GUIDES
    // Empty camera depth has neither a geometric normal nor a lighting response.
    guideNormal = vec4(0.0, 0.0, 0.0, 1.0);
    guideResponse = uvec4(0u);
#endif
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
