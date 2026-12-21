/**
 * @file accessor.h
 * @brief Shared decoding of dense, normalized and sparse glTF float attribute values.
 */

#ifndef NXR_RENDER_ASSET_GLTF_ACCESSOR_H
#define NXR_RENDER_ASSET_GLTF_ACCESSOR_H

#include <cstddef>
#include <vector>

struct cgltf_accessor;

namespace XOS::Nerion::Detail {

/**
 * @brief Unpack accessor data after loading its backing buffers.
 * @param accessor Parsed accessor whose buffer data remains alive throughout the call.
 * @param width Expected component count per element, from one through sixteen.
 * @return Contiguous normalized floats in source index order, after applying sparse replacements.
 * @throws std::runtime_error If the shape or sparse replacement data is malformed.
 */
[[nodiscard]] std::vector<float> UnpackGltfAccessor(
    const cgltf_accessor& accessor,
    std::size_t           width);

}  // namespace XOS::Nerion::Detail
#endif
