/**
 * @file shadow-morph-stream.cc
 * @brief Give per-caster Morph updates disjoint storage so prior draws can stay queued.
 */

#include "shadow-morph-stream.h"
#include "api.h"
#include "../../frame.h"
#include "../../../scene/morph-deltas.h"
#include "../../shadow-plan.h"

#include <cstring>
#include <limits>
#include <new>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Full GLSL std140 block size required by glBindBufferRange.
 */
constexpr auto kBlockBytes = morphRecordCapacity * sizeof(glm::uvec4);

/**
 * @brief Bound the per-atlas staging and avoid setup for a few distinct poses.
 */
constexpr std::size_t kStagingBudget = 8 * 1024 * 1024;
constexpr std::size_t kMinimumPoses  = 16;

/**
 * @brief Offset sentinel for casters that do not read a Morph block.
 */
constexpr auto kNoPose = std::numeric_limits<std::size_t>::max();

}  // namespace

/**
 * @brief Reuse one upload for an atlas without changing any referenced bytes between draws.
 * @param api Functions for the device's current context.
 * @param frame Recorded source draws owning the resolved Morph values.
 * @param plan Light-space caster order associated with the upload.
 * @return True on a complete upload, false when the per-caster binding should be used.
 */
bool GlesShadowMorphStream::Prepare(
    const GlesApi&    api,
    const Frame&      frame,
    const ShadowPlan& plan) {
    // Bound the caster lookup as well as the aligned GPU payload in very large scenes.
    if (plan.casters_.size() < kMinimumPoses ||
        plan.casters_.size() > kStagingBudget / sizeof(std::size_t)) {
        return false;
    }
    if (!alignment_) {
        GLint alignment = 0;
        api.gl_get_integerv_(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &alignment);
        if (alignment <= 0) {
            return false;
        }
        alignment_ = static_cast<std::size_t>(alignment);
    }

    try {
        offsets_.assign(plan.casters_.size(), kNoPose);
        const DrawPose* previous   = nullptr;
        std::size_t     lastOffset = 0;
        std::size_t     next       = 0;
        std::size_t     poseCount  = 0;
        for (std::size_t caster = 0; caster < offsets_.size(); ++caster) {
            const auto& draw  = frame.draws_[plan.casters_[caster]];
            const auto  morph = draw.Morph();
            if (morph.empty()) {
                continue;
            }
            if (draw.pose_.get() != previous) {
                // Shader reads are limited to the active count. Only the bound range, including
                // the last range in the buffer, needs to cover the declared block size.
                lastOffset = (next + alignment_ - 1) / alignment_ * alignment_;
                if (lastOffset > kStagingBudget - kBlockBytes) {
                    return false;
                }
                next     = lastOffset + morph.size_bytes();
                previous = draw.pose_.get();
                ++poseCount;
            }
            offsets_[caster] = lastOffset;
        }
        if (poseCount < kMinimumPoses) {
            return false;
        }

        bytes_.resize(lastOffset + kBlockBytes);
        auto copied = kNoPose;
        // Consecutive users of one pose share the same offset and staging copy.
        for (std::size_t caster = 0; caster < offsets_.size(); ++caster) {
            const auto offset = offsets_[caster];
            if (offset != kNoPose && offset != copied) {
                const auto morph = frame.draws_[plan.casters_[caster]].Morph();
                std::memcpy(bytes_.data() + offset, morph.data(), morph.size_bytes());
                copied = offset;
            }
        }
    } catch (const std::bad_alloc&) {
        // Frames can still use the immediate buffer when staging cannot grow.
        return false;
    }

    if (!buffer_) {
        api.gl_gen_buffers_(1, &buffer_);
        if (!buffer_) {
            return false;
        }
    }
    // Replace storage once. In-flight atlases keep the buffers captured by their draws.
    api.gl_bind_buffer_(GL_UNIFORM_BUFFER, buffer_);
    api.gl_buffer_data_(GL_UNIFORM_BUFFER, bytes_.size(), bytes_.data(), GL_STREAM_DRAW);
    return api.gl_get_error_() == GL_NO_ERROR;
}

/**
 * @brief Point the shader at the immutable range selected for the current caster.
 * @param api Functions for the device's current context.
 * @param caster Index of the caster in the prepared atlas.
 * @param binding Uniform buffer slot assigned to the shadow program.
 */
void GlesShadowMorphStream::Bind(const GlesApi& api, std::size_t caster, GLuint binding)
    const noexcept {
    api.gl_bind_buffer_range_(GL_UNIFORM_BUFFER, binding, buffer_, offsets_[caster], kBlockBytes);
}

/**
 * @brief Discard storage and forget the current context's alignment.
 * @param api Functions for the current context, or null after context loss.
 */
void GlesShadowMorphStream::Reset(const GlesApi* api) noexcept {
    if (api && buffer_) {
        api->gl_delete_buffers_(1, &buffer_);
    }
    buffer_    = 0;
    alignment_ = 0;
    offsets_.clear();
    bytes_.clear();
}

}  // namespace XOS::Nerion::Detail
