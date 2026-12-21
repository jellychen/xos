/**
 * @file custom-pipelines.h
 * @brief Own the root layout and a bounded cache for authored D3D12 post pipelines.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_CUSTOM_PIPELINES_H
#define NXR_RENDER_ADAPTER_D3D12_CUSTOM_PIPELINES_H

#include "graphics.h"
#include "../../pipeline-lru.h"

#include <array>
#include <cstdint>
#include <memory>

namespace XOS::Nerion {
class FullscreenShader;
}

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Prepare application-authored fullscreen PSOs before issuing their frame commands.
 */
class CustomPipelines final {
public:

    /**
     * @brief Save the device and cache capacity. Create the native root only on first use.
     * @param device Device owning the authored root signature and PSOs.
     * @param capacity Maximum number of authored programs retained across submissions.
     */
    CustomPipelines(ID3D12Device* device, std::size_t capacity);

    /**
     * @brief Resolve a program for one physical target format, compiling only on a cache miss.
     * @param shader Immutable application stages and their lifetime identity.
     * @param format Pass output format, either normalized RGBA8 or linear RGBA16F.
     * @return Native pipeline borrowed until Trim or destruction.
     */
    [[nodiscard]] ID3D12PipelineState* Get(
        const std::shared_ptr<const FullscreenShader>& shader,
        DXGI_FORMAT                                    format);

    /**
     * @brief Limit retained bytecode and PSOs after recording or a failed preparation.
     */
    void Trim() noexcept;

    /**
     * @brief Borrow the root signature initialized by a successful Get call.
     * @return Native signature used by every authored pipeline.
     */
    [[nodiscard]] ID3D12RootSignature* Root() const noexcept {
        return root_.Get();
    }

    /**
     * @brief Root parameters for b0, t0 through t3, and the three auxiliary samplers.
     */
    static constexpr UINT                controls_root_ = 0;
    static constexpr std::array<UINT, 4> image_roots_{1, 2, 3, 4};
    static constexpr std::array<UINT, 3> sampler_roots_{5, 6, 7};

private:

    /**
     * @brief Retain compiled stages once across supported output formats.
     */
    struct Entry {
        /**
         * @brief Check the original application lifetime before reusing a recycled address.
         */
        std::weak_ptr<const FullscreenShader> owner_;

        /**
         * @brief Stage bytecode and lazily created normalized and HDR PSOs.
         */
        ComPtr<ID3DBlob>                                           vertex_;
        ComPtr<ID3DBlob>                                           fragment_;
        std::array<ComPtr<ID3D12PipelineState>, kColorFormatCount> pipelines_;
    };

    /**
     * @brief Create the isolated t0-to-t3 layout without expanding the scene root signature.
     */
    void PrepareRoot();

    /**
     * @brief Combine the prepared stages for the physical destination format.
     * @param entry Previously compiled authored or default stages.
     * @param format Output color format selected by the frame plan.
     * @return Native pipeline owned by the cache entry.
     */
    [[nodiscard]] ComPtr<ID3D12PipelineState> Build(const Entry& entry, DXGI_FORMAT format) const;

    /**
     * @brief Submission-thread ownership of the root, default stage and compiled programs.
     */
    ID3D12Device*                      device_;
    std::size_t                        capacity_;
    ComPtr<ID3D12RootSignature>        root_;
    ComPtr<ID3DBlob>                   default_vertex_;
    PipelineLru<std::uintptr_t, Entry> entries_;
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
