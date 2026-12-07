/**
 * @file primitive.cc
 * @brief Decode glTF Draco meshes and reconnect them to the core geometry importer.
 */

#include "primitive.h"
#include "vendor/draco/compression/decode.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Map a glTF component representation to the Draco attribute data type.
 * @param type Accessor component enumeration.
 * @return Matching native data type or DT_INVALID for an unsupported representation.
 */
Draco::DataType DracoType(cgltf_component_type type) noexcept {
    switch (type) {
    case cgltf_component_type_r_8:   return Draco::DT_INT8;
    case cgltf_component_type_r_8u:  return Draco::DT_UINT8;
    case cgltf_component_type_r_16:  return Draco::DT_INT16;
    case cgltf_component_type_r_16u: return Draco::DT_UINT16;
    case cgltf_component_type_r_32u: return Draco::DT_UINT32;
    case cgltf_component_type_r_32f: return Draco::DT_FLOAT32;
    default:                         return Draco::DT_INVALID;
    }
}

/**
 * @brief Decode the specified buffer view as a triangular Draco bitstream.
 * @param source glTF primitive with a loaded compression buffer view.
 * @return An owned triangle mesh, including its attribute point mappings.
 * @throws std::runtime_error If the primitive, buffer range or decoder status is invalid.
 */
std::unique_ptr<Draco::Mesh> DecodeMesh(const cgltf_primitive& source) {
    // Only triangle lists and strips are defined by the glTF extension.
    if (source.type != cgltf_primitive_type_triangles &&
        source.type != cgltf_primitive_type_triangle_strip) {
        throw std::runtime_error("Invalid glTF Draco primitive topology");
    }
    const auto* view = source.draco_mesh_compression.buffer_view;
    // Check the entire slice before passing the bounding length to the decoder. Decoded
    // meshopt views have already been range-checked by the buffer loading stage.
    if (!view || !view->size ||
        (!view->data &&
         (!view->buffer || !view->buffer->data || view->offset > view->buffer->size ||
          view->size > view->buffer->size - view->offset))) {
        throw std::runtime_error("Invalid glTF Draco buffer view");
    }
    Draco::DecoderBuffer buffer;
    buffer.Init(reinterpret_cast<const char*>(cgltf_buffer_view_data(view)), view->size);
    auto decoded = Draco::Decoder{}.DecodeMeshFromBuffer(&buffer);
    if (!decoded.ok()) {
        throw std::runtime_error(
            "Could not decode glTF Draco mesh: " + decoded.status().error_msg_string());
    }
    return std::move(decoded).value();
}

/**
 * @brief Copy decoded point values into a tightly packed buffer using accessor component types.
 * @param mesh Decoded mesh whose point order is shared by ordinary and morph streams.
 * @param attribute Decoded attribute referenced by its bitstream ID.
 * @param accessor Original glTF accessor that specifies the stream shape and normalization.
 * @param output Destination bytes owned by the current primitive.
 * @throws std::runtime_error If the accessor or point mapping disagrees with the bitstream.
 */
void CopyAttribute(
    const Draco::Mesh&           mesh,
    const Draco::PointAttribute& attribute,
    const cgltf_accessor&        accessor,
    std::vector<std::uint8_t>&   output) {
    // Preserve the encoded integer bits. The existing accessor reader applies glTF normalization
    // and sparse overrides after decoding, just as it does for an ordinary buffer view.
    const auto components = cgltf_num_components(accessor.type);
    const auto stride     = cgltf_calc_size(accessor.type, accessor.component_type);
    if (accessor.count != mesh.num_points() || components != attribute.num_components() ||
        DracoType(accessor.component_type) != attribute.data_type() || !stride ||
        stride > attribute.byte_stride() || !attribute.IsValid() ||
        accessor.count > output.max_size() / stride ||
        (!attribute.is_mapping_identity() && attribute.indices_map_size() != accessor.count)) {
        throw std::runtime_error("glTF Draco attribute disagrees with its accessor");
    }
    const auto byteLength = attribute.buffer()->data_size();
    output.resize(accessor.count * stride);
    // Identity-mapped streams with matching strides are already in glTF point order.
    if (attribute.is_mapping_identity() && stride == attribute.byte_stride()) {
        const auto offset = attribute.GetBytePos(Draco::AttributeValueIndex{0});
        if (accessor.count > attribute.size() || offset < 0 ||
            static_cast<std::size_t>(offset) > byteLength ||
            output.size() > byteLength - static_cast<std::size_t>(offset)) {
            throw std::runtime_error("Invalid packed byte range in glTF Draco attribute");
        }
        std::memcpy(output.data(), attribute.buffer()->data() + offset, output.size());
        return;
    }
    for (std::size_t point = 0; point < accessor.count; ++point) {
        // Distinct points may share the same attribute value. Respect Draco's point mapping even
        // when other streams at this point use different indices.
        const auto value =
            attribute.mapped_index(Draco::PointIndex{static_cast<std::uint32_t>(point)});
        if (value.value() >= attribute.size()) {
            throw std::runtime_error("Invalid point mapping in glTF Draco attribute");
        }
        const auto offset = attribute.GetBytePos(value);
        if (offset < 0 || static_cast<std::size_t>(offset) > byteLength ||
            stride > byteLength - static_cast<std::size_t>(offset)) {
            throw std::runtime_error("Invalid byte range in glTF Draco attribute");
        }
        std::memcpy(output.data() + point * stride, attribute.GetAddress(value), stride);
    }
}

/**
 * @brief Expand decoded Draco faces to the renderer's indexed triangle list.
 * @param source Original glTF primitive and optional authored index component type.
 * @param mesh Decoded Draco mesh with explicit triangle faces.
 * @param output Destination triangle indices in Draco point order.
 * @throws std::runtime_error If an index or accessor is incompatible with the mesh.
 * @throws std::length_error If the triangle list would overflow a GLES draw count.
 */
void CopyFaces(
    const cgltf_primitive&      source,
    const Draco::Mesh&          mesh,
    std::vector<std::uint32_t>& output) {
    // The Draco bitstream stores connectivity as triangles. Use the decoded faces directly,
    // including when the optional uncompressed fallback would be drawn as a strip.
    if (mesh.num_faces() > std::numeric_limits<std::int32_t>::max() / 3) {
        throw std::length_error("glTF Draco triangle list exceeds the backend draw count");
    }
    const std::size_t count = mesh.num_faces() * 3;
    if (!count || !mesh.num_points()) {
        throw std::runtime_error("glTF Draco mesh has no triangles");
    }
    std::uint32_t restart = std::numeric_limits<std::uint32_t>::max();
    if (const auto* indices = source.indices) {
        if (indices->type != cgltf_type_scalar || indices->normalized ||
            (source.type == cgltf_primitive_type_triangles && indices->count != count)) {
            throw std::runtime_error("glTF Draco index accessor disagrees with its triangle list");
        }
        // glTF reserves the maximum value of the authored unsigned index type.
        switch (indices->component_type) {
        case cgltf_component_type_r_8u:  restart = std::numeric_limits<std::uint8_t>::max(); break;
        case cgltf_component_type_r_16u: restart = std::numeric_limits<std::uint16_t>::max(); break;
        case cgltf_component_type_r_32u: break;
        default:                         throw std::runtime_error("Invalid glTF Draco index component type");
        }
    }
    output.reserve(count);
    for (Draco::FaceIndex face{0}; face < mesh.num_faces(); ++face) {
        // Keep the decompressed topology and winding. Check limits before handing faces to
        // an indexed mesh draw that may use 16- or 32-bit GPU storage.
        for (const auto point : mesh.face(face)) {
            if (point.value() >= mesh.num_points() || point.value() >= restart) {
                throw std::runtime_error("glTF Draco mesh contains an out-of-range index");
            }
            output.push_back(point.value());
        }
    }
}

}  // namespace

/**
 * @brief Bind decoded faces and named vertex streams to transient glTF accessors.
 * @param source Original primitive whose independent streams stay referenced.
 */
DracoPrimitive::DracoPrimitive(const cgltf_primitive& source)
    : primitive_(source),
      attributes_(source.attributes, source.attributes + source.attributes_count),
      accessors_(source.attributes_count + 1),
      views_(source.attributes_count + 1),
      streams_(source.attributes_count) {
    const auto mesh = DecodeMesh(source);
    CopyFaces(source, *mesh, indices_);
    // The synthetic index accessor always describes a triangle list, whatever the fallback mode.
    views_.back().data = indices_.data();
    views_.back().size = indices_.size() * sizeof(std::uint32_t);
    accessors_.back()  = {
         .component_type = cgltf_component_type_r_32u,
         .type           = cgltf_type_scalar,
         .count          = indices_.size(),
         .stride         = sizeof(std::uint32_t),
         .buffer_view    = &views_.back()};
    primitive_.type                       = cgltf_primitive_type_triangles;
    primitive_.indices                    = &accessors_.back();
    primitive_.attributes                 = attributes_.data();
    primitive_.has_draco_mesh_compression = false;

    const auto& extension = source.draco_mesh_compression;
    for (const auto& binding : std::span{extension.attributes, extension.attributes_count}) {
        // The mapping is by exact semantic name and Draco unique ID, never by accessor ordinal.
        const auto  slot = std::ranges::find_if(attributes_, [&](const cgltf_attribute& entry) {
            return std::string_view{entry.name} == binding.name;
        });
        const auto* attribute = mesh->GetAttributeByUniqueId(binding.unique_id);
        if (slot == attributes_.end() || !attribute) {
            throw std::runtime_error("glTF Draco attribute mapping does not resolve");
        }
        // Geometry consumes the standard glTF vertex streams. Other channels retain their
        // original bindings because the existing geometry importer does not use them.
        if (slot->type == cgltf_attribute_type_custom) {
            continue;
        }
        const auto index = static_cast<std::size_t>(slot - attributes_.begin());
        auto&      view  = views_[index];
        if (view.data) {
            throw std::runtime_error("Duplicate glTF Draco attribute mapping");
        }
        auto& accessor = accessors_[index];
        auto& stream   = streams_[index];
        CopyAttribute(*mesh, *attribute, *slot->data, stream);
        view.data = stream.data();
        view.size = stream.size();

        // A mapped accessor's original byte offset belongs to its uncompressed fallback.
        accessor             = *slot->data;
        accessor.offset      = 0;
        accessor.stride      = cgltf_calc_size(accessor.type, accessor.component_type);
        accessor.buffer_view = &view;
        slot->data           = &accessor;
    }
}

/**
 * @brief Borrow the decoded representation during ordinary mesh construction.
 * @return Primitive referencing the storage kept by this object and its source asset.
 */
const cgltf_primitive& DracoPrimitive::GetPrimitive() const noexcept {
    return primitive_;
}

}  // namespace XOS::Nerion::Detail
