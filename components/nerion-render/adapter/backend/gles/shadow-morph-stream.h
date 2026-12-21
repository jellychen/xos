/**
 * @file shadow-morph-stream.h
 * @brief Stream independent caster Morph poses through one GLES uniform buffer upload.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_SHADOW_MORPH_STREAM_H
#define NXR_RENDER_ADAPTER_GLES_SHADOW_MORPH_STREAM_H

#include "gl.h"

#include <cstddef>
#include <vector>

namespace XOS::Nerion::Detail {

struct Frame;
struct GlesApi;
struct ShadowPlan;

/**
 * @brief Keep immutable per-atlas Morph weights until the GLES command stream consumes them.
 * @details Prepare once per atlas with the device context current. Use Bind for a morphed caster
 * after Prepare succeeds. Reset with the same current context before destroying it.
 */
class GlesShadowMorphStream final {
public:

    /**
     * @brief Pack and publish a distinct aligned range for each active caster pose.
     * @param api Functions for the current GLES context.
     * @param frame Draw and pose storage consumed by this shadow pass.
     * @param plan Atlas caster list in submission order.
     * @return True when every active pose can use a read-only range for this atlas.
     */
    [[nodiscard]] bool Prepare(const GlesApi& api, const Frame& frame, const ShadowPlan& plan);

    /**
     * @brief Bind the complete shader block at the start of one caster's active data.
     * @param api Functions for the same current GLES context used by Prepare.
     * @param caster Index of a morphed caster in the prepared shadow plan.
     * @param binding Indexed uniform buffer slot used by the bound shadow program.
     */
    void Bind(const GlesApi& api, std::size_t caster, GLuint binding) const noexcept;

    /**
     * @brief Release the buffer from the current context and reset its alignment.
     * @param api Functions for the current context, or null after its loss or destruction.
     */
    void Reset(const GlesApi* api) noexcept;

private:

    /**
     * @brief Buffer containing the current atlas's read-only pose records.
     */
    GLuint buffer_{};

    /**
     * @brief Required byte alignment of indexed block offsets for this context.
     */
    std::size_t alignment_{};

    /**
     * @brief Byte offsets keyed by caster index. Draws with no Morph records skip this lookup.
     */
    std::vector<std::size_t> offsets_;

    /**
     * @brief Reusable host staging bytes, including the tail of the last shader block.
     */
    std::vector<std::byte> bytes_;
};

}  // namespace XOS::Nerion::Detail
#endif
