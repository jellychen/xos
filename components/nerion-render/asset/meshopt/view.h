/**
 * @file view.h
 * @brief Describes one resolved meshopt-compressed glTF buffer view.
 */

#ifndef NXR_RENDER_ASSET_MESHOPT_VIEW_H
#define NXR_RENDER_ASSET_MESHOPT_VIEW_H

#include <cgltf.h>

#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Hold authored compressed and decoded ranges until a view has been materialized.
 */
struct MeshoptView {
    /**
     * @brief Attribute decoding filters, including COLOR from the KHR version.
     */
    enum class Filter {
        /**
         * @brief Preserve all decoded bytes.
         */
        NONE,
        /**
         * @brief Reconstruct an octahedrally encoded normal or tangent.
         */
        OCTAHEDRAL,
        /**
         * @brief Reconstruct a rotation quaternion.
         */
        QUATERNION,
        /**
         * @brief Unpack mantissa and exponent into a floating-point attribute.
         */
        EXPONENTIAL,
        /**
         * @brief Convert YCoCg and an alpha bit marker to RGBA.
         */
        COLOR,
    };

    /**
     * @brief Owning cgltf view and borrowed source buffer for the compressed stream.
     */
    cgltf_buffer_view*  view_;
    const cgltf_buffer* source_;

    /**
     * @brief Offset and size of the compressed stream in its source buffer.
     */
    std::size_t source_offset_;
    std::size_t source_length_;

    /**
     * @brief Count and stride of the decoded elements.
     */
    std::size_t count_;
    std::size_t stride_;

    /**
     * @brief Codec mode, post-decode attribute filter and accepted vertex bitstream version.
     */
    cgltf_meshopt_compression_mode mode_;
    Filter                         filter_;
    bool                           khr_;
};

}  // namespace XOS::Nerion::Detail
#endif
