/**
 * @file pipeline-id.h
 * @brief Fixed-state identity shared by the encoder and native pipeline cache.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_PIPELINE_ID_H
#define NXR_RENDER_ADAPTER_D3D12_PIPELINE_ID_H

#include <bit>
#include <cstddef>
#include <cstdint>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Keep the complete raster and bias inputs available for exact equality checks.
 */
struct PipelineId {
    /**
     * @brief Shader, depth, blend and topology bits independent of dynamic constants.
     */
    std::uint64_t raster_{};

    /**
     * @brief Packed integer units and float slope on drivers using static depth bias.
     */
    std::uint64_t bias_{};

    /**
     * @brief Compare all observable fixed-function inputs.
     * @param other ID from an already bound pipeline or the LRU.
     * @return True when both PSOs can use the same native description.
     */
    [[nodiscard]] bool operator==(const PipelineId& other) const noexcept = default;
};

/**
 * @brief Index complete identities while leaving equality to the two original words.
 */
class PipelineIdHash final {
public:

    /**
     * @brief Combine depth bias and raster state, preserving the ordinary fast path.
     * @param key Exact native pipeline identity.
     * @return Hash value for the pipeline LRU index.
     */
    [[nodiscard]] std::size_t operator()(const PipelineId& key) const noexcept {
        return static_cast<std::size_t>(key.raster_ ^ std::rotl(key.bias_, 17));
    }
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
