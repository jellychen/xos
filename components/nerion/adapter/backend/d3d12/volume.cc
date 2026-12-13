/**
 * @file volume.cc
 * @brief Native D3D12 volume uploads and instanced depth-tested camera dispatch.
 */

#include "encoder.h"
#include "../../clip-shift.h"
#include "../../volume-draw.h"

#include <cstring>

namespace XOS::Nerion::Detail::D3D {

namespace {

/**
 * @brief Copy packed voxels or transfer colors using the hardware's slice and row pitches.
 * @param device Owner of the default heap.
 * @param slot Fenced staging allocator and recording list.
 * @param packet Immutable grid and transfer levels.
 * @param ramp Select the one-dimensional transfer chain.
 * @return Sampleable GPU resource after the recorded barriers execute.
 */
ComPtr<ID3D12Resource>
UploadVolume(ID3D12Device* device, FrameSlot& slot, const VolumeDraw& packet, bool ramp) {
    const auto          bytes = ramp ? std::vector<std::uint8_t>{} : packet.PackSamples();
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = ramp ? D3D12_RESOURCE_DIMENSION_TEXTURE2D : D3D12_RESOURCE_DIMENSION_TEXTURE3D;
    desc.Width  = ramp ? (packet.colors_.empty() ? 1 : packet.colors_[0].size()) : packet.size_.x;
    desc.Height = ramp ? 1 : packet.size_.y;
    desc.DepthOrArraySize = ramp ? 1 : UINT16(packet.size_.z);
    desc.MipLevels        = ramp && !packet.colors_.empty() ? UINT16(packet.colors_.size()) : 1;
    desc.SampleDesc.Count = 1;
    desc.Format           = ramp            ? DXGI_FORMAT_R32G32B32A32_FLOAT
                            : bytes.empty() ? DXGI_FORMAT_R32_FLOAT
                                            : DXGI_FORMAT_R8_UNORM;
    auto  image = Allocate(device, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
    auto* list  = slot.list_.Get();
    /*
     * Place each level at an independent 512-byte aligned offset. The grid uses
     * one level and all z slices have the same number of rows.
     */
    for (UINT i = 0; i < desc.MipLevels; ++i) {
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT64                             size{}, stride{};
        device->GetCopyableFootprints(&desc, i, 1, 0, &footprint, nullptr, &stride, &size);
        const auto  upload = slot.Upload(device, size, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
        const void* source =
            bytes.empty() ? static_cast<const void*>(packet.samples_->data()) : bytes.data();
        const glm::vec4 empty{};
        if (ramp) {
            source = packet.colors_.empty() ? &empty : packet.colors_[i].data();
        }
        for (std::size_t row = 0; row < std::size_t(desc.Height) * desc.DepthOrArraySize; ++row) {
            std::memcpy(
                upload.data_ + row * footprint.Footprint.RowPitch,
                static_cast<const std::byte*>(source) + row * stride,
                stride);
        }
        D3D12_TEXTURE_COPY_LOCATION from{};
        from.pResource       = upload.resource_;
        from.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        from.PlacedFootprint = footprint;
        from.PlacedFootprint.Offset += upload.offset_;
        D3D12_TEXTURE_COPY_LOCATION to{};
        to.pResource        = image.Get();
        to.SubresourceIndex = i;
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    }
    Transition(
        list,
        image.Get(),
        D3D12_RESOURCE_STATE_COPY_DEST,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    return image;
}

}  // namespace

/**
 * @brief Keep one GPU copy per immutable grid and independent placement snapshot.
 * @param packet Source captured by the planner.
 * @param slot Retains resources even when the application destroys the source before completion.
 * @return Density, transfer and placement resources in binding order.
 */
std::array<ID3D12Resource*, 3> Textures::GetVolume(
    const std::shared_ptr<const VolumeDraw>& packet,
    FrameSlot&                               slot) {
    auto& field = fields_[packet->samples_];
    auto& batch = volumes_[packet];
    if (!field) {
        field = UploadVolume(device_, slot, *packet, false);
    }
    if (!batch[0]) {
        batch[0] = UploadVolume(device_, slot, *packet, true);
    }
    if (!batch[1]) {
        const auto bytes  = packet->transforms_.size() * sizeof(Matrix);
        const auto upload = slot.Upload(device_, bytes, 16);
        std::memcpy(upload.data_, packet->transforms_.data(), bytes);
        batch[1] = Allocate(
            device_,
            BufferDescription(bytes),
            D3D12_HEAP_TYPE_DEFAULT,
            D3D12_RESOURCE_STATE_COPY_DEST);
        auto* list = slot.list_.Get();
        list->CopyBufferRegion(batch[1].Get(), 0, upload.resource_, upload.offset_, bytes);
        Transition(
            list,
            batch[1].Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    slot.references_.emplace_back(field);
    slot.references_.emplace_back(batch[0]);
    slot.references_.emplace_back(batch[1]);
    return {field.Get(), batch[0].Get(), batch[1].Get()};
}

/**
 * @brief Supply camera data to one instanced strip dispatch without replacing mesh vertices.
 * @param frame Recorded view and local clipping planes.
 * @param pass Active camera jitter.
 * @param draw Volume packet and node transform.
 * @param target Color and depth attachment dimensions.
 * @param reflectRaster Invert Y when the canvas resolve flips rows.
 */
void Encoder::DrawVolume(
    const Frame&    frame,
    const DrawPass& pass,
    const Draw&     draw,
    const Target&   target,
    bool            reflectRaster) {
    const auto& packet = draw.PointSettings().volume_;
    const auto  clip   = ShiftClip(draw.transform_, pass.clip_shift_);
    if (packet->transforms_.empty() || glm::determinant(glm::dmat4(clip)) == 0) {
        return;
    }
    const auto resources = textures_.GetVolume(packet, *slot_);
    auto*      list      = slot_->list_.Get();
    BindImage(resources[0], kClearcoatImageRoot);
    BindImage(resources[1]);
    list->SetGraphicsRootShaderResourceView(6, resources[2]->GetGPUVirtualAddress());
    BindRasterMaterial(frame, PackTextureUv({}, false), draw.raster_material_);

    /*
     * Keep ray reconstruction in the unreflected camera frame. The signed
     * pixel scale only affects screen coordinates and strip expansion.
     */
    const auto inv = glm::inverse(glm::dmat4(clip));
    Matrix     direction{0};
    for (int i : {0, 1, 3}) {
        direction[i] = inv[2] * inv[i].w - inv[i] * inv[2].w;
    }
    const Matrix controls{
        {2.f / target.size_.width_,
         (reflectRaster ? -2.f : 2.f) / target.size_.height_,
         packet->range_.y,
         packet->range_.z},
        {packet->offset_, packet->range_.x},
        {packet->span_, packet->colors_.empty() ? 0.f : float(packet->colors_[0].size())},
        glm::vec4{0}
    };
    const Matrix constants[] = {clip, Matrix(inv), direction, controls};
    const auto   upload      = slot_->Upload(device_, sizeof(constants), 256);
    std::memcpy(upload.data_, constants, sizeof(constants));
    std::memcpy(
        upload.data_ + sizeof(constants) - sizeof(glm::uvec4),
        &packet->settings_,
        sizeof(glm::uvec4));
    list->SetGraphicsRootConstantBufferView(4, upload.Address());
    BindTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    BindPipeline(
        {.program_     = Program::VOLUME,
         .format_      = target.format_,
         .samples_     = target.samples_,
         .compare_     = DepthFunction::LESS_EQUAL,
         .depth_test_  = true,
         .depth_write_ = true,
         .color_write_ = true});
    list->DrawInstanced(4, UINT(packet->transforms_.size() / 2), 0, 0);
}

}  // namespace XOS::Nerion::Detail::D3D
