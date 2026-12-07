/**
 * @file accessor.cc
 * @brief Decode dense, interleaved and sparse glTF accessors.
 */

#include "accessor.h"

#include <cgltf.h>

#include <cstdint>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Decode normalized and sparse floating-point attributes with a known element width.
 * @param accessor Asset accessor describing the source data view.
 * @param width Width of the affected image or rendering region.
 * @return The sampled floating-point values in processing order.
 */
std::vector<float> UnpackGltfAccessor(const cgltf_accessor& accessor, std::size_t width) {
    if (!width || cgltf_num_components(accessor.type) != width ||
        accessor.count > std::vector<float>().max_size() / width) {
        throw std::runtime_error("Invalid glTF accessor shape");
    }
    // Decode the dense base separately. Sparse values are tightly packed even when the
    // base view is interleaved, including when compression was applied to either stream.
    auto dense      = accessor;
    dense.is_sparse = false;
    std::vector<float> values(accessor.count * width);
    if (cgltf_accessor_unpack_floats(&dense, values.data(), values.size()) != values.size()) {
        throw std::runtime_error("Could not unpack glTF accessor");
    }
    if (accessor.is_sparse) {
        const auto&          sparse = accessor.sparse;
        const cgltf_accessor offsets{
            .component_type = sparse.indices_component_type,
            .type           = cgltf_type_scalar,
            .offset         = sparse.indices_byte_offset,
            .count          = sparse.count,
            .stride         = cgltf_component_size(sparse.indices_component_type),
            .buffer_view    = sparse.indices_buffer_view};
        std::vector<std::uint32_t> indices(sparse.count);
        if (cgltf_accessor_unpack_indices(
                &offsets, indices.data(), sizeof(std::uint32_t), indices.size()) !=
            indices.size()) {
            throw std::runtime_error("Could not unpack glTF sparse accessor indices");
        }
        // Reuse cgltf's component normalization but follow the sparse stream's own stride.
        auto replacements        = dense;
        replacements.buffer_view = sparse.values_buffer_view;
        replacements.offset      = sparse.values_byte_offset;
        replacements.count       = sparse.count;
        replacements.stride      = cgltf_calc_size(accessor.type, accessor.component_type);
        for (std::size_t i = 0; i < indices.size(); ++i) {
            const auto slot = indices[i];
            if (slot >= accessor.count || (i > 0 && slot <= indices[i - 1]) ||
                !cgltf_accessor_read_float(&replacements, i, values.data() + slot * width, width)) {
                throw std::runtime_error("Invalid glTF sparse accessor replacement");
            }
        }
    }
    return values;
}

}  // namespace XOS::Nerion::Detail
