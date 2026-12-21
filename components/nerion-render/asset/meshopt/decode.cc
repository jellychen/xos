/**
 * @file decode.cc
 * @brief Dispatches meshopt streams to the statically linked SIMD codec.
 */

#include "decode.h"
#include "meshoptimizer.h"

#include <bit>
#include <cstdint>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Validate that a filtered color can be reconstructed without overflow or division by zero.
 * @param output Decoded bytes containing four unsigned or packed signed component words per color.
 * @param count Number of colors in the buffer.
 */
template <class T>
void ValidateColors(const void* output, std::size_t count) {
    using Signed = std::make_signed_t<T>;
    const std::span values{static_cast<const T*>(output), count * 4};
    for (std::size_t i = 0; i < values.size(); i += 4) {
        // Alpha's highest set bit defines the precision. Co and Cg are signed at word width.
        const auto marker = std::bit_floor(values[i + 3]);
        const int  limit  = int(marker) * 2 - 1;
        const int  y      = values[i];
        const int  co     = static_cast<Signed>(values[i + 1]);
        const int  cg     = static_cast<Signed>(values[i + 2]);
        const int  red    = y + co - cg;
        const int  green  = y + cg;
        const int  blue   = y - co - cg;
        if (marker < 2 || red < 0 || red > limit || green < 0 || green > limit || blue < 0 ||
            blue > limit) {
            throw std::runtime_error("Invalid meshopt COLOR filter data");
        }
    }
}

/**
 * @brief Check that the octahedral scale lane represents a positive quantization range.
 * @param output Decoded normal/tangent words.
 * @param count Number of four-word elements.
 */
template <class T>
void ValidateOctahedral(const void* output, std::size_t count) {
    const std::span values{static_cast<const T*>(output), count * 4};
    for (std::size_t i = 2; i < values.size(); i += 4) {
        if (values[i] <= 0) {
            throw std::runtime_error("Invalid meshopt OCTAHEDRAL filter scale");
        }
    }
}

}  // namespace

/**
 * @brief Decode an attribute stream, triangle list, or generic integer index sequence.
 * @param file Asset owning output storage even if decoding fails.
 * @param job Validated input byte range and destination layout.
 * @throws std::runtime_error On an invalid bitstream or unsupported filter input.
 */
void DecodeMeshoptView(cgltf_data& file, const MeshoptView& job) {
    using Filter       = MeshoptView::Filter;
    const auto* source = static_cast<const unsigned char*>(job.source_->data);
    if (!source) {
        throw std::runtime_error("Missing meshopt compressed buffer data");
    }
    source += job.source_offset_;
    if (!job.khr_ && job.mode_ == cgltf_meshopt_compression_mode_attributes &&
        Meshopt::nxr_meshopt_decodeVertexVersion(source, job.source_length_) != 0) {
        throw std::runtime_error("EXT_meshopt_compression requires vertex codec version 0");
    }
    // Publish the allocation to cgltf before decoding so failure paths free it with the asset.
    void* const output = file.memory.alloc_func(file.memory.user_data, job.view_->size);
    if (!output) {
        throw std::bad_alloc{};
    }
    job.view_->data = output;
    int result;
    switch (job.mode_) {
    case cgltf_meshopt_compression_mode_attributes:
        result = Meshopt::nxr_meshopt_decodeVertexBuffer(
            output, job.count_, job.stride_, source, job.source_length_);
        break;
    case cgltf_meshopt_compression_mode_triangles:
        result = Meshopt::nxr_meshopt_decodeIndexBuffer(
            output, job.count_, job.stride_, source, job.source_length_);
        break;
    default:
        result = Meshopt::nxr_meshopt_decodeIndexSequence(
            output, job.count_, job.stride_, source, job.source_length_);
        break;
    }
    if (result != 0) {
        throw std::runtime_error("Invalid meshopt bitstream (" + std::to_string(result) + ")");
    }
    switch (job.filter_) {
    case Filter::NONE: break;
    case Filter::OCTAHEDRAL:
        // Zero scale would make a valid normal impossible and can divide by zero in the codec.
        if (job.stride_ == 4) {
            ValidateOctahedral<std::int8_t>(output, job.count_);
        } else {
            ValidateOctahedral<std::int16_t>(output, job.count_);
        }
        Meshopt::nxr_meshopt_decodeFilterOct(output, job.count_, job.stride_);
        break;
    case Filter::QUATERNION: {
        const std::span components{static_cast<const std::int16_t*>(output), job.count_ * 4};
        for (std::size_t i = 3; i < components.size(); i += 4) {
            if (components[i] < 4) {
                throw std::runtime_error("Invalid meshopt QUATERNION filter scale");
            }
        }
        Meshopt::nxr_meshopt_decodeFilterQuat(output, job.count_, job.stride_);
        break;
    }
    case Filter::EXPONENTIAL:
        Meshopt::nxr_meshopt_decodeFilterExp(output, job.count_, job.stride_);
        break;
    case Filter::COLOR:
        if (job.stride_ == 4) {
            ValidateColors<std::uint8_t>(output, job.count_);
        } else {
            ValidateColors<std::uint16_t>(output, job.count_);
        }
        Meshopt::nxr_meshopt_decodeFilterColor(output, job.count_, job.stride_);
        break;
    }
}

}  // namespace XOS::Nerion::Detail
