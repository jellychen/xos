/**
 * @file textures.cc
 * @brief Upload authored RGBA material images to GPU-local memory and reuse sampler descriptors.
 */

#include "textures.h"
#include "mip-chain.h"
#include "target.h"

#include <cstring>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Convert the public texture addressing mode to its native equivalent.
 * @param wrap Requested policy outside the unit square.
 * @return D3D12 hardware addressing mode.
 */
D3D12_TEXTURE_ADDRESS_MODE AddressMode(TextureSampling::Wrap wrap) noexcept {
    switch (wrap) {
    case TextureSampling::Wrap::REPEAT:          return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    case TextureSampling::Wrap::MIRRORED_REPEAT: return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
    default:                                     return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    }
}

}  // namespace

/**
 * @brief Allocate a fixed shader-visible sampler heap.
 * @param device Graphics device owning material images.
 */
Textures::Textures(ID3D12Device* device)
    : samplers_(DescriptorHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, sampler_count_, true)),
      device_(device),
      sampler_step_(device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)),
      sampler_cpu_(samplers_->GetCPUDescriptorHandleForHeapStart()),
      sampler_gpu_(samplers_->GetGPUDescriptorHandleForHeapStart()) {
}

/**
 * @brief Stage tightly packed authored rows using Direct3D's native pitch and placement.
 * @param texture Material binding sharing an immutable image.
 * @param slot Active graphics recording and referenced staging ranges.
 * @return GPU-local image in a shader-readable state.
 */
ID3D12Resource* Textures::Get(const std::shared_ptr<const Texture>& texture, FrameSlot& slot) {
    const auto& source    = Texture::ImageSource(texture);
    auto [entry, created] = images_.try_emplace(source);
    auto& image           = entry->second;
    if (created) {
        const auto size      = source->GetImage().size_;
        const auto mips      = source->MipImages();
        const auto generated = GenerateMipChain(*source);
        /*
         * A non-mipmapped texture exposes only its base image. Keeping the
         * sampler's LOD range open still lets it select the minification filter.
         */
        const auto          count = source->Sampling().mipmap_ == TextureSampling::Mipmap::NONE
                                        ? 1u
                                        : UINT(std::max(mips.size(), generated.size() + 1));
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width            = size.width_;
        desc.Height           = size.height_;
        desc.DepthOrArraySize = desc.SampleDesc.Count = 1;
        desc.MipLevels                                = UINT16(count);
        desc.Format = source->IsRgba16f() ? DXGI_FORMAT_R16G16B16A16_FLOAT
                      : source->ColorSpace() == TextureColorSpace::SRGB
                          ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
                          : DXGI_FORMAT_R8G8B8A8_UNORM;
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(count);
        UINT64                                          bytes{};
        device_->GetCopyableFootprints(
            &desc, 0, count, 0, layouts.data(), nullptr, nullptr, &bytes);
        const auto upload = slot.Upload(device_, bytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
        image = Allocate(device_, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
        auto* list = slot.AssetUploads(device_);

        /*
         * Subresources share one upload slice. Copy each row without treating pitch padding
         * as authored pixels. The resolved format controls sRGB decoding before filtering.
         */
        for (UINT level = 0; level < count; ++level) {
            const auto data =
                level == 0
                    ? source->PixelBytes()
                    : std::as_bytes(
                          std::span{
                              mips.empty() ? generated[level - 1].pixels_ : mips[level].pixels_});
            const auto& layout = layouts[level];
            const auto  rowBytes =
                std::size_t(layout.Footprint.Width) * (source->IsRgba16f() ? 8 : 4);
            auto* destination = upload.data_ + layout.Offset;
            if (rowBytes == layout.Footprint.RowPitch) {
                std::memcpy(destination, data.data(), rowBytes * layout.Footprint.Height);
            } else {
                for (UINT row = 0; row < layout.Footprint.Height; ++row) {
                    std::memcpy(
                        destination + row * layout.Footprint.RowPitch,
                        data.data() + row * rowBytes,
                        rowBytes);
                }
            }
            D3D12_TEXTURE_COPY_LOCATION from{};
            from.pResource       = upload.resource_;
            from.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            from.PlacedFootprint = layout;
            from.PlacedFootprint.Offset += upload.offset_;
            D3D12_TEXTURE_COPY_LOCATION to{};
            to.pResource        = image.Get();
            to.SubresourceIndex = level;
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        }
        Transition(
            list,
            image.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            kMaterialImageState);
    }
    slot.references_.emplace_back(image);
    return image.Get();
}

/**
 * @brief Upload a tightly packed CPU lattice as one copyable native 3D subresource.
 * @param lookup Immutable source controlling the cache lifetime.
 * @param slot Submission that owns the padded upload and the sampled volume.
 * @return Shader-readable native volume.
 */
ID3D12Resource* Textures::GetLookup(
    const std::shared_ptr<const ColorLut>& lookup,
    FrameSlot&                             slot) {
    auto entry = lookups_.find(lookup);
    if (entry == lookups_.end()) {
        const UINT          size = lookup->Size();
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
        desc.Width = desc.Height = size;
        desc.DepthOrArraySize    = UINT16(size);
        desc.MipLevels           = 1;
        desc.SampleDesc.Count    = 1;
        desc.Format =
            lookup->IsHalfFloat() ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT64                             bytes{};
        device_->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
        const auto upload   = slot.Upload(device_, bytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
        const auto texels   = lookup->Texels();
        const auto rowBytes = size * (lookup->IsHalfFloat() ? 8u : 4u);

        /*
         * Pack slices in ascending blue coordinate; preserve the source's red-major
         * rows while padding each native row for the copy engine.
         */
        for (std::size_t row = 0; row < std::size_t(size) * size; ++row) {
            std::memcpy(
                upload.data_ + row * footprint.Footprint.RowPitch,
                texels.data() + row * rowBytes,
                rowBytes);
        }
        auto volume =
            Allocate(device_, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_TEXTURE_COPY_LOCATION from{};
        from.pResource       = upload.resource_;
        from.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        from.PlacedFootprint = footprint;
        from.PlacedFootprint.Offset += upload.offset_;
        D3D12_TEXTURE_COPY_LOCATION to{};
        to.pResource = volume.Get();
        auto* list   = slot.AssetUploads(device_);
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        Transition(
            list,
            volume.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        entry = lookups_.emplace(lookup, std::move(volume)).first;
    }
    slot.references_.emplace_back(entry->second);
    return entry->second.Get();
}

/**
 * @brief Allocate a stable native sampler slot on first use.
 * @param sampling Authored minification, magnification, mip and wrap settings.
 * @return GPU descriptor handle for the caller's sampler table.
 */
D3D12_GPU_DESCRIPTOR_HANDLE Textures::Sampler(const TextureSampling& sampling) {
    using Filter = TextureSampling::Filter;
    using Mip    = TextureSampling::Mipmap;

    /*
     * Filter bits and the two native wrap modes index an immutable slot directly.
     * NONE and NEAREST use the same mip filter because NONE images have only level zero.
     */
    const bool minLinear = sampling.minification_ == Filter::LINEAR;
    const bool magLinear = sampling.magnification_ == Filter::LINEAR;
    const bool mipLinear = sampling.mipmap_ == Mip::LINEAR;
    const auto wrapU     = AddressMode(sampling.wrap_u_);
    const auto wrapV     = AddressMode(sampling.wrap_v_);
    const auto filter    = 4u * minLinear + 2u * magLinear + mipLinear;
    const auto addressU  = UINT(wrapU) - UINT(D3D12_TEXTURE_ADDRESS_MODE_WRAP);
    const auto addressV  = UINT(wrapV) - UINT(D3D12_TEXTURE_ADDRESS_MODE_WRAP);
    const auto index     = (filter * 3u + addressU) * 3u + addressV;
    const auto offset    = index * sampler_step_;
    if (!sampler_slots_[index]) {
        D3D12_SAMPLER_DESC desc{};
        desc.Filter = D3D12_ENCODE_BASIC_FILTER(
            minLinear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
            magLinear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
            mipLinear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
            D3D12_FILTER_REDUCTION_TYPE_STANDARD);
        desc.AddressU       = wrapU;
        desc.AddressV       = wrapV;
        desc.AddressW       = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        desc.MaxAnisotropy  = 1;
        desc.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        desc.MaxLOD         = D3D12_FLOAT32_MAX;
        device_->CreateSampler(&desc, {sampler_cpu_.ptr + offset});
        sampler_slots_[index] = true;
    }
    return {sampler_gpu_.ptr + offset};
}

/**
 * @brief Remove unowned images while preserving references held by in-flight frames.
 * @param canceled Whether some cached GPU uploads remained unsubmitted.
 */
void Textures::Collect(bool canceled) {
    if (canceled) {
        images_.clear();
        lookups_.clear();
        fields_.clear();
        volumes_.clear();
    } else {
        std::erase_if(fields_, [](const auto& entry) { return entry.first.expired(); });
        std::erase_if(volumes_, [](const auto& entry) { return entry.first.expired(); });
        std::erase_if(images_, [](const auto& entry) { return entry.first.expired(); });
        std::erase_if(lookups_, [](const auto& entry) { return entry.first.expired(); });
    }
}

}  // namespace XOS::Nerion::Detail::D3D
