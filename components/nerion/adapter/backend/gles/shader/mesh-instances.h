/**
 * @file mesh-instances.h
 * @brief Vertex stage interface for the GLES 3.0 native instance uniform block.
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
 * @brief Declare the optional native instance stream for either mesh vertex program.
 * @param capacity Driver-supported record count, or zero for a non-instanced program.
 * @return Source inserted before the vertex entry point.
 */
[[nodiscard]] inline std::string GlesMeshInstances(unsigned capacity) {
    if (!capacity) {
        return {};
    }
    return "#define NXR_MESH_INSTANCES\n#define NXR_INSTANCE_CAPACITY " +
           std::to_string(capacity) + R"glsl(

struct NxrRasterInstance { mat4 transform; mat4 model; mat4 normal; vec4 tint; };
layout(std140) uniform MeshInstances { NxrRasterInstance instances[NXR_INSTANCE_CAPACITY]; };
)glsl";
}

}  // namespace XOS::Nerion::Detail
#endif
