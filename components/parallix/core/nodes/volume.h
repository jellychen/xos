/**
 * @file volume.h
 * @brief Record portable lookup, sampling and coordinate transforms for dense volumes.
 */

#ifndef PARALLIX_CORE_NODES_VOLUME_H
#define PARALLIX_CORE_NODES_VOLUME_H

#include "atomic.h"
#include "index.h"
#include "vector.h"

#include <optional>
#include <utility>

namespace XOS::Parallix {

/**
 * @brief Scalar value followed by the gradient in index-space units.
 */
using VolumeSample = std::pair<Value, Vector3>;

/**
 * @brief Query the size of a dense volume.
 * @param table Packed Volume::Words() table binding.
 * @return Voxel count as u32, zero for an invalid header.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value VolumeVoxelCount(Value table);

/**
 * @brief Look up the linear index at one integer coordinate.
 * @param table Packed Volume::Words() table binding.
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @return Unsigned linear index or UINT32_MAX outside the volume.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value VolumeLookupIndex(Value table, Value i, Value j, Value k);

/**
 * @brief Read a stored scalar at one integer coordinate.
 * @param table Packed Volume::Words() table binding.
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @return Voxel value or the stored background.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value VolumeLookupF(Value table, Value i, Value j, Value k);

/**
 * @brief Read an i32 voxel at one integer coordinate.
 * @param table Packed Volume::Words() table binding.
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @return Signed voxel or background as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value VolumeLookupI(Value table, Value i, Value j, Value k);

/**
 * @brief Read a vec3f voxel at one integer coordinate.
 * @param table Packed Volume::Words() table binding.
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @return Vector voxel value or the stored background.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Vector3 VolumeLookupV(Value table, Value i, Value j, Value k);

/**
 * @brief Sample a signed integer volume at the closest voxel.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @return Signed voxel or background as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value VolumeSampleI(Value table, const Vector3& point);

/**
 * @brief Sample an interleaved vector volume at a fractional location.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest or one for linear.
 * @return Interpolated vector or zero for an unsupported mode.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Vector3 VolumeSampleV(Value table, const Vector3& point, Value mode);

/**
 * @brief Sample the packed f32 field in index space.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest or one for linear. Other modes yield zero.
 * @return Interpolated scalar using the requested sampling mode.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value VolumeSampleF(Value table, const Vector3& point, Value mode);

/**
 * @brief Sample the packed f32 field with its analytic gradient.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest or one for linear. Other modes yield zero.
 * @return Scalar and index-space gradient. Closest sampling yields zero gradient.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] VolumeSample VolumeSampleGradF(Value table, const Vector3& point, Value mode);

/**
 * @brief Sample an external f32 field in index space.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest or one for linear. Other modes yield zero.
 * @param input Read-only f32 array in linear voxel order.
 * @param background Scalar value used outside the lattice or supplied array.
 * @param voxelAdjoint Optional atomic FP32 buffer matching the input length, cleared before
 * accumulation. Each reverse traversal adds to this buffer. Overlapping updates can round
 * differently across devices. Use a read-only table for differentiation.
 * @return Interpolated scalar using the requested sampling mode.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value VolumeSampleIndex(
    Value                table,
    const Vector3&       point,
    Value                mode,
    Value                input,
    Value                background,
    std::optional<Value> voxelAdjoint = std::nullopt);

/**
 * @brief Sample an external f32 field with its analytic gradient.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest or one for linear. Other modes yield zero.
 * @param input Read-only f32 array in linear voxel order.
 * @param background Scalar value used outside the lattice or supplied array.
 * @param voxelAdjoint Optional atomic FP32 buffer matching the input length, cleared before
 * accumulation. Each reverse traversal adds to this buffer. Overlapping updates can round
 * differently across devices. Use a read-only table for differentiation.
 * @return Scalar and index-space gradient. Closest sampling yields zero gradient.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] VolumeSample VolumeSampleGradIndex(
    Value                table,
    const Vector3&       point,
    Value                mode,
    Value                input,
    Value                background,
    std::optional<Value> voxelAdjoint = std::nullopt);

/**
 * @brief Transform a position from index space to world space.
 * @param table Packed Volume::Words() table binding.
 * @param point Index-space position.
 * @return World-space position.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Vector3 VolumeIndexToWorld(Value table, const Vector3& point);

/**
 * @brief Transform a direction from index space to world space.
 * @param table Packed Volume::Words() table binding.
 * @param point Index-space direction.
 * @return World-space direction.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Vector3 VolumeIndexToWorldDir(Value table, const Vector3& point);

/**
 * @brief Transform a position from world space to index space.
 * @param table Packed Volume::Words() table binding.
 * @param point World-space position.
 * @return Index-space position.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Vector3 VolumeWorldToIndex(Value table, const Vector3& point);

/**
 * @brief Transform a direction from world space to index space.
 * @param table Packed Volume::Words() table binding.
 * @param point World-space direction.
 * @return Index-space direction.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Vector3 VolumeWorldToIndexDir(Value table, const Vector3& point);

/**
 * @brief Store one f32 voxel, skipping coordinates outside the lattice.
 * @param table Writable AtomicBuffer bound to Volume::MutableWords().
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @param value Scalar float expression.
 * @throws std::logic_error For an immutable binding or invalid graph operands.
 * @details A mismatched volume format leaves storage unchanged. Use a single
 * writer per voxel. The atomicity guarantee applies to each word separately.
 */
void VolumeStoreF(Value table, Value i, Value j, Value k, Value value);

/**
 * @brief Store one signed i32 voxel, skipping coordinates outside the lattice.
 * @param table Writable AtomicBuffer bound to Volume::MutableWords().
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @param value Signed integer in two's complement u32 representation.
 * @throws std::logic_error For an immutable binding or invalid graph operands.
 * @details A mismatched volume format leaves storage unchanged. Use a single
 * writer per voxel. The atomicity guarantee applies to each word separately.
 */
void VolumeStoreI(Value table, Value i, Value j, Value k, Value value);

/**
 * @brief Store one vec3f voxel, skipping coordinates outside the lattice.
 * @param table Writable AtomicBuffer bound to Volume::MutableWords().
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @param value Three floating components in xyz order.
 * @throws std::logic_error For an immutable binding or invalid graph operands.
 * @details A mismatched volume format leaves storage unchanged. Use a single
 * writer per voxel. The atomicity guarantee applies to each word separately.
 */
void VolumeStoreV(Value table, Value i, Value j, Value k, const Vector3& value);

}  // namespace XOS::Parallix

#endif
