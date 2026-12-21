/**
 * @file pipelines.h
 * @brief Compile HLSL once per entry point and bound native PSO residency.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_PIPELINES_H
#define NXR_RENDER_ADAPTER_D3D12_PIPELINES_H

#include "pipeline-key.h"
#include "../../pipeline-lru.h"

#include <array>
#include <unordered_map>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Device-local pipeline library for all views sharing a submission stream.
 */
class Pipelines final {
public:

    /**
     * @brief Create a common binding layout for mesh, canvas and fullscreen shaders.
     * @param device Owning graphics device.
     * @param capacity Maximum mesh PSOs retained after each frame.
     */
    Pipelines(ID3D12Device* device, std::size_t capacity);

    /**
     * @brief Resolve a shader and fixed-state combination, compiling only on a cache miss.
     * @param key Canonical native raster descriptor.
     * @return Pipeline owned by the cache until Trim.
     */
    ID3D12PipelineState* Get(const PipelineKey& key);

    /**
     * @brief Evict old PSOs after frame encoding. Submitted references live in frame slots.
     */
    void Trim();

    /**
     * @brief Retire only forward mesh PSOs, retaining reusable bytecode and shadow state.
     * @param keep Maximum number of recent mesh PSOs retained by the library.
     */
    void TrimMesh(std::size_t keep) noexcept {
        mesh_cache_.Trim(keep, [](auto&) noexcept {});
    }

    /**
     * @brief Root constants and a texture table shared by all entry points.
     */
    ComPtr<ID3D12RootSignature> root_;

    /**
     * @brief Published native mesh pipeline build count and current mesh entry count.
     */
    UINT64 mesh_builds_{};

    /**
     * @brief Return the number of currently resident mesh variants.
     */
    [[nodiscard]] std::size_t MeshCount() const noexcept {
        return mesh_cache_.Size();
    }

    /**
     * @brief Count resident shader stages independently of the number of PSOs using them.
     * @return Number of compiled vertex and pixel bytecode blobs in the library.
     */
    [[nodiscard]] std::size_t CachedShaderCount() const noexcept;

private:

    /**
     * @brief Compile cached shader bytecode into the current native PSO.
     * @param key Canonical raster descriptor.
     * @return Native pipeline owned by the caller.
     */
    ComPtr<ID3D12PipelineState> Build(const PipelineKey& key);

    /**
     * @brief Device-owned state and bounded forward mesh LRU.
     */
    ID3D12Device*                                                        device_;
    std::size_t                                                          capacity_;
    PipelineLru<PipelineId, ComPtr<ID3D12PipelineState>, PipelineIdHash> mesh_cache_;

    /**
     * @brief Shadow casters have a separate bounded cache and cannot evict forward meshes.
     */
    PipelineLru<PipelineId, ComPtr<ID3D12PipelineState>, PipelineIdHash> shadow_cache_;

    /**
     * @brief Fixed pass variants indexed by program, color format and accumulation mode.
     */
    std::array<
        ComPtr<ID3D12PipelineState>,
        3 * kColorFormatCount*(unsigned(Program::OUTPUT_COPY) + 1)>
        utility_;

    /**
     * @brief Bytecode shared by fixed-state variants, indexed by entry, coverage and height layout.
     */
    std::array<std::array<ComPtr<ID3DBlob>, 48>, 127> shaders_;

    /**
     * @brief Compile MRT pixel variants only for materials drawn into the requested guides.
     */
    std::unordered_map<unsigned, ComPtr<ID3DBlob>> guide_shaders_;
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
