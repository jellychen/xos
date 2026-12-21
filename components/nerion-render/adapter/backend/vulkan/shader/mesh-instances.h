/**
 * @file mesh-instances.h
 * @brief Read placement transforms and sparse morphs from Vulkan frame storage.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_MESH_INSTANCES_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_MESH_INSTANCES_H

namespace XOS::Nerion::Detail {

/**
 * @brief Decode full or shared-basis instance storage and apply the current sample offset.
 */
inline constexpr auto vulkanMeshInstances = R"glsl(
layout(std430,set=0,binding=0) readonly buffer InstanceGeometry { vec4 instanceDeltas[]; };
layout(std430,set=0,binding=1) readonly buffer MeshInstances { vec4 instanceWords[]; };

// The command shares these flags. Bit 0 enables Morph and bit 1 selects three-vector records.
bool NxrCompactInstance(uint flags) {
    return (flags & 2u) != 0u;
}

uint NxrInstanceBasis(uint flags) {
    // Bits 2 through 29 hold the shared basis address. Bit 31 disables fog for basic materials.
    return (flags & 0x3ffffffcu) >> 2;
}

uint NxrInstanceStart(uvec4 offsets, uint index) {
    return offsets.x + index * (NxrCompactInstance(offsets.w) ? 3u : 13u);
}

mat4 NxrInstanceMatrix(uint start) {
    return mat4(instanceWords[start], instanceWords[start + 1u],
                instanceWords[start + 2u], instanceWords[start + 3u]);
}

mat4 NxrInstanceAffine(uint basis, uint origin) {
    return mat4(instanceWords[basis], instanceWords[basis + 1u],
                instanceWords[basis + 2u], instanceWords[origin]);
}

mat4 NxrInstanceModel(uint start, uint flags) {
    if (NxrCompactInstance(flags)) {
        uint basis = NxrInstanceBasis(flags) + 3u;
        return mat4(instanceWords[basis], instanceWords[basis + 1u], instanceWords[basis + 2u],
                    vec4(instanceWords[start + 1u].xyz, 1.0));
    }
    return NxrInstanceMatrix(start + 4u);
}

mat4 NxrInstanceNormal(uint start, uint flags) {
    return NxrInstanceMatrix(NxrCompactInstance(flags) ? NxrInstanceBasis(flags) + 6u : start + 8u);
}

vec4 NxrInstanceTint(uint start, uint flags) {
    return NxrCompactInstance(flags) ? vec4(instanceWords[start + 2u].rgb, 1.0)
                                     : instanceWords[start + 12u];
}

mat4 NxrInstanceClip(uint start, uvec4 offsets) {
    mat4 transform = NxrCompactInstance(offsets.w) ? NxrInstanceAffine(NxrInstanceBasis(offsets.w), start)
                                                   : NxrInstanceMatrix(start);
    vec2 shift = uintBitsToFloat(offsets.yz);
    if (shift.x != 0.0 || shift.y != 0.0) {
        // Only temporal and supersampled cameras need to change the stored projection.
        for (int column = 0; column < 4; ++column) {
            transform[column].xy += shift * transform[column].w;
        }
    }
    return transform;
}

void NxrInstanceMorph(uint start, uint vertex, uint flags, inout vec3 position,
                      inout vec3 normal, inout vec3 tangent, inout vec4 color) {
    if ((flags & 1u) == 0u) {
        // The command already knows that no slot in this run has a Morph influence.
        return;
    }
    // Model origin and tint leave their W components available in the compact layout.
    uvec2 morph = NxrCompactInstance(flags)
        ? floatBitsToUint(vec2(instanceWords[start + 1u].w, instanceWords[start + 2u].w))
        : floatBitsToUint(instanceWords[start + 11u].xy);
    if (morph.y != 0u) {
        // Share the same base RGB prefix as the individually deformed draw path.
        uvec4 base = floatBitsToUint(instanceWords[morph.x]);
        if (base.z == 0xfffffffdu) {
            color.rgb *= uintBitsToFloat(base.xyw);
            ++morph.x;
            --morph.y;
        }
    }
    for (uint k = 0u; k < morph.y; ++k) {
        uvec4 entry = floatBitsToUint(instanceWords[morph.x + k]);
        float weight = uintBitsToFloat(entry.w);
        // RGBA records are separate from offsets for position, normal and tangent.
        if (entry.z == 0xfffffffeu) {
            color += instanceDeltas[entry.y + vertex] * weight;
            continue;
        }
        if (entry.x != 0xffffffffu) {
            position += instanceDeltas[entry.x + vertex].xyz * weight;
        }
        if (entry.y != 0xffffffffu) {
            normal += instanceDeltas[entry.y + vertex].xyz * weight;
        }
        if (entry.z != 0xffffffffu) {
            tangent += instanceDeltas[entry.z + vertex].xyz * weight;
        }
    }
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
