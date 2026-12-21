/**
 * @file rect-area.cc
 * @brief Keep the rectangular light's fitted lobe table resident on the direct queue.
 */

#include "encoder.h"
#include "../../rect-area-tables.h"
#include "../../../scene/ibl/forward-ggx.h"

#include <algorithm>
#include <cstring>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Matrix rows followed by the Fresnel rows, then the forward GGX grids.
 */
constexpr UINT kLtcWidth  = 64;
constexpr UINT kLtcHeight = 124;
constexpr auto kLtcFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;

}  // namespace

/**
 * @brief Stage the shared immutable table when a view first uses lighting.
 * @param frame Current compositor plan and its collected lighting.
 */
void Encoder::PrepareRectArea(const Frame& frame) {
    if (!rect_area_texture_) {
        if (frame.lighting_.empty()) {
            return;
        }

        /*
         * The fit already contains binary16 coefficients in atlas row order.
         * Matrix texels contain four entries. Fresnel texels contain two pairs.
         */
        constexpr UINT kRowBytes = kLtcWidth * 4 * sizeof(std::uint16_t);
        static_assert(kRowBytes % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT == 0);
        static_assert(kRowBytes * kLtcHeight == sizeof(RectAreaTables()) + sizeof(ForwardGgx()));
        const auto&         tables = RectAreaTables();
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width            = kLtcWidth;
        desc.Height           = kLtcHeight;
        desc.DepthOrArraySize = 1;
        desc.MipLevels        = 1;
        desc.Format           = kLtcFormat;
        desc.SampleDesc.Count = 1;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT64                             bytes{};
        device_->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
        const auto upload = slot_->Upload(device_, bytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
        std::memcpy(upload.data_, tables.data(), sizeof(tables));
        std::memcpy(
            reinterpret_cast<std::byte*>(upload.data_) + sizeof(tables),
            ForwardGgx().data(),
            sizeof(ForwardGgx()));

        rect_area_texture_ =
            Allocate(device_, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
        const auto                  destination = TextureMip(rect_area_texture_.Get(), 0);
        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource       = upload.resource_;
        source.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source.PlacedFootprint = footprint;
        source.PlacedFootprint.Offset += upload.offset_;
        auto* const list = slot_->list_.Get();
        list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        Transition(
            list,
            rect_area_texture_.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    slot_->references_.emplace_back(rect_area_texture_);
}

/**
 * @brief Bind the LTC atlas with the same native descriptor type as the other core images.
 * @param descriptor Last reserved CPU slot of the core table.
 */
void Encoder::WriteRectAreaDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE descriptor) const {
    constexpr D3D12_SHADER_RESOURCE_VIEW_DESC view{
        .Format                  = kLtcFormat,
        .ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D,
        .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING,
        .Texture2D               = {.MipLevels = 1}};
    device_->CreateShaderResourceView(rect_area_texture_.Get(), &view, descriptor);
}

}  // namespace XOS::Nerion::Detail::D3D
