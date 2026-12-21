/**
 * @file textures.h
 * @brief Share native material image uploads and sampler state by immutable source.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_TEXTURES_H
#define NXR_RENDER_ADAPTER_D3D12_TEXTURES_H

#include "frame-slot.h"
#include "../../volume-draw.h"
#include "../../../scene/texture.h"
#include "../../../postprocess/color-lut.h"

#include <array>
#include <map>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Keep immutable material images readable by both shading stages after their upload.
 */
inline constexpr auto kMaterialImageState = static_cast<D3D12_RESOURCE_STATES>(
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

/**
 * @brief Cache sampled textures independently of coordinate transforms and material instances.
 */
class Textures final {
public:

    /**
     * @brief Reserve descriptor storage for the finite combinations of texture sampling.
     * @param device Native graphics device.
     */
    explicit Textures(ID3D12Device* device);

    /**
     * @brief Resolve an existing native image or upload its authored mip levels.
     * @param texture Binding whose source owns the pixels.
     * @param slot Fence-protected storage for upload and destination references.
     * @return Sampled image valid through the active submission.
     */
    [[nodiscard]] ID3D12Resource* Get(
        const std::shared_ptr<const Texture>& texture,
        FrameSlot&                            slot);

    /**
     * @brief Resolve or upload an immutable native 3D color volume.
     * @param lookup Authored byte or half-float lattice.
     * @param slot Submission retaining both staging and sampled resources.
     * @return Volume kept alive through the submission fence.
     */
    [[nodiscard]] ID3D12Resource* GetLookup(
        const std::shared_ptr<const ColorLut>& lookup,
        FrameSlot&                             slot);

    /**
     * @brief Find or write the immutable sampler descriptor for this filtering and wrap policy.
     * @param sampling Texture sampling configuration.
     * @return GPU descriptor handle valid until device destruction.
     */
    [[nodiscard]] D3D12_GPU_DESCRIPTOR_HANDLE Sampler(const TextureSampling& sampling);

    /**
     * @brief Release dead image sources or discard uploads from a canceled command list.
     * @param canceled True when some cached images may not have been submitted.
     */
    void Collect(bool canceled = false);

    /**
     * @brief Upload immutable volume resources once and retain them through the slot fence.
     * @param packet Frozen grid and placements.
     * @param slot Current recording slot.
     * @return Density texture, transfer texture and instance buffer.
     */
    std::array<ID3D12Resource*, 3> GetVolume(
        const std::shared_ptr<const VolumeDraw>& packet,
        FrameSlot&                               slot);

    /**
     * @brief Native sampler heap bound alongside the current CBV/SRV heap.
     */
    ComPtr<ID3D12DescriptorHeap> samplers_;

private:

    /**
     * @brief Eight native filter combinations and three independent wrap modes on each axis.
     */
    static constexpr unsigned sampler_count_ = 8 * 3 * 3;

    /**
     * @brief Share scalar grids across sampling edits. Each packet owns a ramp and transforms.
     */
    std::map<std::weak_ptr<const std::vector<float>>, ComPtr<ID3D12Resource>, std::owner_less<>>
        fields_;
    std::map<
        std::weak_ptr<const VolumeDraw>,
        std::array<ComPtr<ID3D12Resource>, 2>,
        std::owner_less<>>
        volumes_;

    /**
     * @brief Device and permanent descriptor increment and base addresses for the sampler heap.
     */
    ID3D12Device*               device_;
    UINT                        sampler_step_{};
    D3D12_CPU_DESCRIPTOR_HANDLE sampler_cpu_{};
    D3D12_GPU_DESCRIPTOR_HANDLE sampler_gpu_{};

    /**
     * @brief Descriptors initialized lazily at the index assigned by the native sampler state.
     */
    std::array<bool, sampler_count_> sampler_slots_{};

    /**
     * @brief Reuse native images by their immutable source owner and retire expired entries.
     */
    std::map<std::weak_ptr<const Texture>, ComPtr<ID3D12Resource>, std::owner_less<>>  images_;
    std::map<std::weak_ptr<const ColorLut>, ComPtr<ID3D12Resource>, std::owner_less<>> lookups_;
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
