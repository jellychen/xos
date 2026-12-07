/**
 * @file primitive.h
 * @brief Present one decoded Draco primitive through the usual glTF accessors.
 */

#ifndef NXR_ASSET_DRACO_PRIMITIVE_H
#define NXR_ASSET_DRACO_PRIMITIVE_H

#include <cgltf.h>

#include <cstdint>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Own decoded vertex and index storage while the glTF importer builds a Geometry.
 * @details Construct from a primitive with loaded buffer views. Keep the source asset and
 *          this object alive until the importer finishes consuming GetPrimitive().
 */
class DracoPrimitive {
public:

    /**
     * @brief Replace the compressed streams with contiguous accessor views.
     * @param source Borrowed glTF primitive with KHR_draco_mesh_compression.
     * @throws std::runtime_error If the bitstream, topology or mapped accessors are invalid.
     * @throws std::length_error If the decoded mesh exceeds the backend index count.
     */
    explicit DracoPrimitive(const cgltf_primitive& source);

    /**
     * @brief Disallow copying a collection whose views point into its own storage.
     * @param source Primitive whose referenced views cannot be copied directly.
     */
    DracoPrimitive(const DracoPrimitive& source) = delete;

    /**
     * @brief Disallow copy assignment for the same ownership constraint.
     * @param source Primitive whose referenced views cannot be copied directly.
     * @return The destination primitive if assignment were available.
     */
    DracoPrimitive& operator=(const DracoPrimitive& source) = delete;

    /**
     * @brief Borrow a triangle list with original materials, morph targets and ordinary streams.
     * @return Primitive backed by this object and the original glTF asset.
     */
    [[nodiscard]] const cgltf_primitive& GetPrimitive() const noexcept;

private:

    /**
     * @brief Copy of the source primitive and its vertex bindings with decoded streams attached.
     */
    cgltf_primitive              primitive_;
    std::vector<cgltf_attribute> attributes_;

    /**
     * @brief Indexed triangle list decoded from Draco mesh faces, even for authored strips.
     */
    std::vector<std::uint32_t> indices_;

    /**
     * @brief Accessors, buffer views and attribute bytes indexed by primitive attribute slot.
     * @details The final accessor and view refer to indices_. Slots for ordinary vertex
     *          streams remain empty because their original buffers are still valid.
     */
    std::vector<cgltf_accessor>            accessors_;
    std::vector<cgltf_buffer_view>         views_;
    std::vector<std::vector<std::uint8_t>> streams_;
};

}  // namespace XOS::Nerion::Detail

#endif
