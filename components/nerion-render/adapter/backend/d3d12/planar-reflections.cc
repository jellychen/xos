/**
 * @file planar-reflections.cc
 * @brief Bind reflected color and depth without copying the capture attachments.
 */

#include "encoder.h"
#include "root-bindings.h"

#include <array>
#include <cstring>
#include <stdexcept>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Transition a planar capture for reading or later reuse as a raster target.
 * @param capture Completed attachments leased by the frame.
 * @param readable True when starting a run of draws that reference the same mirror image.
 */
void Encoder::SetPlanarCaptureReadable(Target& capture, bool readable) {
    constexpr auto kRead       = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    auto* const    color       = capture.color_.Get();
    auto* const    depth       = capture.depth_.Get();
    const bool     sampleDepth = capture.sample_depth_;
    if (!color || (sampleDepth && !depth)) {
        throw std::logic_error("D3D12 planar mirror capture has no rendered attachment");
    }

    /*
     * Resolve completes in COMMON for color. Sampleable depth remains in
     * DEPTH_WRITE until this run, then returns there for subsequent Views.
     */
    const auto transition = [readable](
                                ID3D12Resource* resource, D3D12_RESOURCE_STATES rasterState) {
        return D3D12_RESOURCE_BARRIER{
            .Type       = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition = {
                           resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                           readable ? rasterState : kRead,
                           readable ? kRead : rasterState}
        };
    };
    const std::array barriers{
        transition(color, D3D12_RESOURCE_STATE_COMMON),
        transition(depth, D3D12_RESOURCE_STATE_DEPTH_WRITE)};
    slot_->list_->ResourceBarrier(sampleDepth ? 2u : 1u, barriers.data());
}

/**
 * @brief Bind the current mirror's color and optional depth descriptors.
 * @param capture Shader-readable attachments retained by the current frame.
 */
void Encoder::BindPlanarCaptureImages(const Target& capture) {
    BindImage(capture.color_.Get());
    if (capture.sample_depth_) {
        /*
         * The mirror uses the optional material data slot. Keep the View's
         * lighting lookup and glass backdrop bindings available.
         */
        BindImage(capture.depth_.Get(), kSubstrateImageRoot, DXGI_FORMAT_R32_FLOAT);
    }
}

/**
 * @brief Pack a reflected image projection and, if present, the depth fade.
 * @param frame Shared metadata from the reflected camera.
 * @param pass Main scene pass with clip-space sample displacement.
 * @param draw Receiver carrying its own optional depth fade.
 * @param target Main scene color attachment for the receiving View.
 */
void Encoder::BindPlanarParameters(
    const Frame&    frame,
    const DrawPass& pass,
    const Draw&     draw,
    const Target&   target) {
    std::array<glm::vec4, 4> parameters{
        glm::vec4{
                  1.0f / target.size_.width_,
                  1.0f / target.size_.height_,
                  pass.clip_shift_.x * 0.5f,
                  -pass.clip_shift_.y * 0.5f}
    };
    auto bytes = sizeof(parameters.front());
    if (draw.reflection_depth_) {
        const auto& fade = frame.planar_depth_[*draw.reflection_depth_];
        parameters[1]    = fade.height_;
        parameters[2]    = fade.divisor_;
        parameters[3]    = {fade.range_, fade.opacity_, fade.inverse_far_, 0};
        bytes            = sizeof(parameters);
    }
    const auto upload =
        slot_->Upload(device_, bytes, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    std::memcpy(upload.data_, parameters.data(), bytes);
    slot_->list_->SetGraphicsRootConstantBufferView(4, upload.Address());
}

}  // namespace XOS::Nerion::Detail::D3D
