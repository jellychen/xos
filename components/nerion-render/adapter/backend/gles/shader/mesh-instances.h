/**
 * @file mesh-instances.h
 * @brief Vertex stage interfaces for GLES 3.0 instance uniform blocks and integer textures.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_MESH_INSTANCES_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_MESH_INSTANCES_H

#include "../../../compact-raster-instance.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Fallback batch capacity fitting inside the GLES 3 minimum uniform block size.
 */
inline constexpr unsigned kGlesMinimumMeshInstances = 64;
static_assert(kGlesMinimumMeshInstances * sizeof(RasterInstance) <= 16 * 1024);

/**
 * @brief Placement records per texture row and maximum records in one command.
 * @details Both dimensions fit within the GLES 3.0 minimum texture size of 2048.
 */
inline constexpr unsigned kGlesInstanceRow        = 64;
inline constexpr unsigned kGlesInstanceTexels     = sizeof(RasterInstance) / 16;
inline constexpr unsigned kGlesInstanceClipTexels = sizeof(Matrix) / 16;
inline constexpr unsigned kGlesInstanceAttributeTexels =
    kGlesInstanceTexels - kGlesInstanceClipTexels;
inline constexpr unsigned kGlesInstanceClipWidth  = kGlesInstanceRow * kGlesInstanceClipTexels;
inline constexpr unsigned kGlesInstanceWidth      = kGlesInstanceRow * kGlesInstanceTexels;
inline constexpr unsigned kGlesLargeMeshInstances = 16'384;
static_assert(kGlesInstanceWidth <= 2048 && kGlesLargeMeshInstances / kGlesInstanceRow <= 2048);

/**
 * @brief Number of texels in one compact row. Clip origins occupy the first 64 texels.
 */
inline constexpr unsigned kGlesCompactInstanceWidth =
    kGlesInstanceRow * (sizeof(CompactRasterInstance) / sizeof(glm::vec4));

/**
 * @brief Declare the optional native instance stream for either mesh vertex program.
 * @param capacity Driver-supported uniform record count, or zero for individual draws.
 * @param texture Whether to fetch a large batch from a texture instead of a uniform block.
 * @return Source inserted before the vertex entry point.
 */
[[nodiscard]] inline std::string GlesMeshInstances(unsigned capacity, bool texture) {
    if (!capacity && !texture) {
        return {};
    }
    std::string source = R"glsl(#define NXR_RENDER_MESH_INSTANCES
struct NxrRasterInstance { mat4 transform; mat4 model; mat4 normal; vec4 tint; };
uniform vec2 instanceClipShift;

mat4 NxrInstanceClip(mat4 transform) {
    if (instanceClipShift.x != 0.0 || instanceClipShift.y != 0.0) {
        // Shift the clip matrix rows before multiplying vertices, matching the centered CPU path.
        for (int column = 0; column < 4; ++column) {
            transform[column].xy += instanceClipShift * transform[column].w;
        }
    }
    return transform;
}
)glsl";
    if (texture) {
        // The integer format preserves the packed Morph offsets and counts exactly.
        return source + "#define NXR_RENDER_INSTANCE_ROW " + std::to_string(kGlesInstanceRow) +
               "\n#define NXR_RENDER_INSTANCE_CLIP_TEXELS " +
               std::to_string(kGlesInstanceClipTexels) +
               "\n#define NXR_RENDER_INSTANCE_CLIP_WIDTH " +
               std::to_string(kGlesInstanceClipWidth) +
               "\n#define NXR_RENDER_INSTANCE_ATTRIBUTE_TEXELS " +
               std::to_string(kGlesInstanceAttributeTexels) +
               R"glsl(

uniform highp usampler2D instanceTexture;
uniform vec4 instanceBasis[11];
vec4 NxrInstanceColumn(ivec2 first, int column) {
    return uintBitsToFloat(texelFetch(instanceTexture, first + ivec2(column, 0), 0));
}
mat4 NxrInstanceMatrix(ivec2 first, int column) {
    return mat4(NxrInstanceColumn(first, column), NxrInstanceColumn(first, column + 1),
                NxrInstanceColumn(first, column + 2), NxrInstanceColumn(first, column + 3));
}
NxrRasterInstance NxrLoadInstance(int id, bool lit) {
    int slot = id % NXR_RENDER_INSTANCE_ROW;
    int row = id / NXR_RENDER_INSTANCE_ROW;
    if (instanceBasis[0].x != 0.0) {
        // Same texture unit and program as the full layout. The clip band can be updated alone.
        ivec2 attributes = ivec2(NXR_RENDER_INSTANCE_ROW + slot * 2, row);
        vec4 origin = NxrInstanceColumn(attributes, 0);
        vec4 tint = NxrInstanceColumn(attributes, 1);
        // The W components carry the influence range. Normal[3] holds unchanged facing data.
        vec4 parameters = vec4(origin.w, tint.w, instanceBasis[10].zw);
        return NxrRasterInstance(
            mat4(instanceBasis[1], instanceBasis[2], instanceBasis[3],
                 NxrInstanceColumn(ivec2(slot, row), 0)),
            lit ? mat4(instanceBasis[4], instanceBasis[5], instanceBasis[6], vec4(origin.xyz, 1.0))
                : mat4(1.0),
            lit ? mat4(instanceBasis[7], instanceBasis[8], instanceBasis[9], parameters)
                : mat4(vec4(0.0), vec4(0.0), vec4(0.0), parameters),
            vec4(tint.rgb, 1.0));
    }
    ivec2 clip = ivec2(slot * NXR_RENDER_INSTANCE_CLIP_TEXELS, row);
    // The remaining fields share another contiguous band, which can stay resident on a pan.
    ivec2 attributes = ivec2(NXR_RENDER_INSTANCE_CLIP_WIDTH + slot * NXR_RENDER_INSTANCE_ATTRIBUTE_TEXELS, row);
    vec4 parameters = NxrInstanceColumn(attributes, 7);
    return NxrRasterInstance(NxrInstanceMatrix(clip, 0),
        lit ? NxrInstanceMatrix(attributes, 0) : mat4(1.0),
        lit ? NxrInstanceMatrix(attributes, 4) : mat4(vec4(0.0), vec4(0.0), vec4(0.0), parameters),
        NxrInstanceColumn(attributes, 8));
}
)glsl";
    }
    return source + "#define NXR_RENDER_INSTANCE_CAPACITY " + std::to_string(capacity) + R"glsl(
layout(std140) uniform MeshInstances { NxrRasterInstance instances[NXR_RENDER_INSTANCE_CAPACITY]; };
NxrRasterInstance NxrLoadInstance(int id, bool lit) {
    return instances[id];
}
)glsl";
}

}  // namespace XOS::Nerion::Detail
#endif
