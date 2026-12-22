/**
 * @file instances.h
 * @brief Decode native mesh placements from the instance ID in the vertex stage.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_INSTANCES_H
#define NXR_ADAPTER_D3D12_SHADER_INSTANCES_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Match RasterInstance and CompactRasterInstance layouts without more root descriptors.
 */
inline constexpr char kInstanceShader[] = R"hlsl(
ByteAddressBuffer placements : register(t2);

/*
 * The compact stream starts with ten shared vectors. Full records have three
 * matrices and a color, and therefore have no shared header.
 */
uint InstanceOffset(uint id, bool compact) {
    return compact ? 160 + 48 * id : 208 * id;
}

float4 InstanceVector(uint offset) {
    return asfloat(placements.Load4(offset));
}

float4x4 InstanceMatrix(uint basis, float4 origin) {
    return transpose(float4x4(InstanceVector(basis), InstanceVector(basis + 16),
                              InstanceVector(basis + 32), origin));
}

/*
 * Keep the view's jitter independent of cached placement bytes. Shift the
 * matrix rows before multiplication, as the individual mesh path does.
 */
float4 InstanceClip(uint offset, bool compact, float4 local, float3 raster) {
    float4x4 clipMatrix = InstanceMatrix(compact ? 0 : offset,
                                         InstanceVector(compact ? offset : offset + 48));
    if (any(raster.xy != 0.0)) {
        clipMatrix[0] += raster.x * clipMatrix[3];
        clipMatrix[1] += raster.y * clipMatrix[3];
    }
    clipMatrix[1] *= raster.z;
    return mul(clipMatrix, local);
}

float4x4 InstanceModel(uint offset, bool compact) {
    const uint basis = compact ? 48 : offset + 64;
    float4 translation = InstanceVector(offset + (compact ? 16 : 112));
    if (compact) translation.w = 1.0;
    return InstanceMatrix(basis, translation);
}

float4x4 InstanceNormal(uint offset, bool compact) {
    const uint basis = compact ? 96 : offset + 128;
    /*
     * Directions have w=0. The fourth column carries pose metadata and does
     * not participate in the normal transform.
     */
    return InstanceMatrix(basis, float4(0, 0, 0, 1));
}

float3 InstanceTint(uint offset, bool compact) {
    return InstanceVector(offset + (compact ? 32 : 192)).rgb;
}

uint2 InstanceMorph(uint offset, bool compact) {
    // Select the byte offsets before reading the root SRV. Compact placements
    // are only 48 bytes long, including the last placement in the buffer.
    return uint2(placements.Load(offset + (compact ? 28 : 176)),
                 placements.Load(offset + (compact ? 44 : 180)));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
