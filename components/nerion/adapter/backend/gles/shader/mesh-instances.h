/**
 * @file mesh-instances.h
 * @brief Vertex stage interfaces for GLES 3.0 instance uniform blocks and integer textures.
 */

#ifndef NXR_ADAPTER_BACKEND_GLES_SHADER_MESH_INSTANCES_H
#define NXR_ADAPTER_BACKEND_GLES_SHADER_MESH_INSTANCES_H

#include "../../../raster-instance.h"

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
inline constexpr unsigned kGlesInstanceRow = 64;
inline constexpr unsigned kGlesInstanceTexels = sizeof(RasterInstance) / 16;
inline constexpr unsigned kGlesInstanceWidth = kGlesInstanceRow * kGlesInstanceTexels;
inline constexpr unsigned kGlesLargeMeshInstances = 16'384;
static_assert(kGlesInstanceWidth <= 2048 && kGlesLargeMeshInstances / kGlesInstanceRow <= 2048);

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
    std::string source = R"glsl(#define NXR_MESH_INSTANCES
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
        return source + "#define NXR_INSTANCE_ROW " + std::to_string(kGlesInstanceRow) +
            "\n#define NXR_INSTANCE_TEXELS " + std::to_string(kGlesInstanceTexels) + R"glsl(

uniform highp usampler2D instanceTexture;
vec4 NxrInstanceColumn(ivec2 first, int column) {
    return uintBitsToFloat(texelFetch(instanceTexture, first + ivec2(column, 0), 0));
}
mat4 NxrInstanceMatrix(ivec2 first, int column) {
    return mat4(NxrInstanceColumn(first, column), NxrInstanceColumn(first, column + 1),
                NxrInstanceColumn(first, column + 2), NxrInstanceColumn(first, column + 3));
}
NxrRasterInstance NxrLoadInstance(int id, bool lit) {
    ivec2 first = ivec2((id % NXR_INSTANCE_ROW) * NXR_INSTANCE_TEXELS, id / NXR_INSTANCE_ROW);
    vec4 parameters = NxrInstanceColumn(first, 11);
    return NxrRasterInstance(NxrInstanceMatrix(first, 0),
        lit ? NxrInstanceMatrix(first, 4) : mat4(1.0),
        lit ? NxrInstanceMatrix(first, 8) : mat4(vec4(0.0), vec4(0.0), vec4(0.0), parameters),
        NxrInstanceColumn(first, 12));
}
)glsl";
    }
    return source + "#define NXR_INSTANCE_CAPACITY " + std::to_string(capacity) + R"glsl(
layout(std140) uniform MeshInstances { NxrRasterInstance instances[NXR_INSTANCE_CAPACITY]; };
NxrRasterInstance NxrLoadInstance(int id, bool lit) {
    return instances[id];
}
)glsl";
}

}  // namespace XOS::Nerion::Detail
#endif
