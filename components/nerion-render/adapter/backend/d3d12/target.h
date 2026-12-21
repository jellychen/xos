/**
 * @file target.h
 * @brief Own a retained View attachment and lazily allocate its scene-only depth and MSAA images.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_TARGET_H
#define NXR_RENDER_ADAPTER_D3D12_TARGET_H

#include "graphics.h"
#include "../../../core/pixel-size.h"

#if defined(NXR_RENDER_HAS_D3D12_SKIA)
#include "include/core/SkSurface.h"
#endif

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Keep resolved color between submissions while other attachments are allocated on demand.
 */
struct Target {
    /**
     * @brief Physical extent, resolved format and selected coverage sample count.
     */
    PixelSize   size_{};
    DXGI_FORMAT format_{};
    UINT        samples_{};
    UINT        requested_samples_{};

    /**
     * @brief One level for a normal target, or a complete chain for optical filtering.
     */
    UINT levels_{1};

    /**
     * @brief Allocate single-sample depth with compatible DSV and shader views.
     */
    bool sample_depth_{};

    /**
     * @brief Count the reductions through the final one-texel mip.
     * @param size Nonempty base-level extent.
     * @return Native mip count including the base image.
     */
    [[nodiscard]] static UINT MipCount(PixelSize size) noexcept;

    /**
     * @brief Resolved color, optional multisample color, and depth matching the scene sample count.
     */
    ComPtr<ID3D12Resource>       color_, msaa_, depth_;
    ComPtr<ID3D12DescriptorHeap> colors_, depths_;

#if defined(NXR_RENDER_HAS_D3D12_SKIA)
    /**
     * @brief Ganesh wrapper for the same retained color resource, created only for Skia layers.
     */
    sk_sp<SkSurface> skia_surface_;
#endif

    /**
     * @brief Allocate the resolved View color and persistent render-target descriptors.
     * @param device Owning graphics device.
     * @param size Physical extent.
     * @param format Color format of the frame graph attachment.
     * @param samples Requested scene coverage samples.
     * @param levels Native mip count, including level zero.
     * @param sampleDepth Whether subsequent passes sample the original scene depth.
     */
    Target(
        ID3D12Device* device,
        PixelSize     size,
        DXGI_FORMAT   format,
        UINT          samples,
        UINT          levels      = 1,
        bool          sampleDepth = false);

    /**
     * @brief Prepare reusable attachments for an imported final output.
     * @param device Owner of the native texture and descriptor.
     * @param size Physical extent of the output.
     * @param samples Requested raster coverage samples before resolving into the host texture.
     * @param sampleDepth Whether a following pass samples the raster depth.
     * @param format Linear render-target view of the host's storage format.
     */
    Target(
        ID3D12Device* device,
        PixelSize     size,
        UINT          samples,
        bool          sampleDepth,
        DXGI_FORMAT   format);

    /**
     * @brief Bind the output color for one recording while keeping its cached scene attachments.
     * @param device Native device that writes the color descriptor.
     * @param color Renderable resource whose typed view matches this attachment's color format.
     */
    void BindOutputColor(ID3D12Device* device, ID3D12Resource* color);

    /**
     * @brief Address an individual mip's render-target descriptor.
     * @param device Device that owns the descriptor heap.
     * @param level Resolved image level in [0, levels_).
     * @return CPU descriptor valid for this attachment's lifetime.
     */
    [[nodiscard]] D3D12_CPU_DESCRIPTOR_HANDLE ColorView(ID3D12Device* device, UINT level) const;

    /**
     * @brief Allocate depth and multisample storage when the first 3D pass needs them.
     * @param device Owning graphics device.
     */
    void PrepareScene(ID3D12Device* device);
};

/**
 * @brief Create descriptor storage on the device with optional shader visibility.
 * @param device Native device.
 * @param type Descriptor class.
 * @param count Number of descriptors.
 * @param visible Expose descriptors to shader stages.
 * @return Heap retained by a target or by a fence-protected slot.
 */
ComPtr<ID3D12DescriptorHeap> DescriptorHeap(
    ID3D12Device*              device,
    D3D12_DESCRIPTOR_HEAP_TYPE type,
    UINT                       count,
    bool                       visible = false);

}  // namespace XOS::Nerion::Detail::D3D
#endif
