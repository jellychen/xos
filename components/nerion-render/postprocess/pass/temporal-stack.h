/**
 * @file temporal-stack.h
 * @brief Tracks renderer-local history for the temporal stages of one effect stack.
 */

#ifndef NXR_RENDER_POSTPROCESS_TEMPORAL_STACK_H
#define NXR_RENDER_POSTPROCESS_TEMPORAL_STACK_H

#include "color-history.h"
#include "glitch-playback.h"
#include "../post-effect.h"

#include <span>
#include <variant>
#include <vector>

namespace XOS::Nerion::Detail {

struct Frame;

/**
 * @brief Commit image histories and playback cursors for one scope of composition.
 */
class TemporalStack final {
public:

    /**
     * @brief Determine whether any of the effects advances state after accepted composition.
     * @param effects Effects of one View or final color stack.
     * @return True when this stack needs a temporal scope.
     */
    [[nodiscard]] static bool NeedsHistory(std::span<const PostEffect> effects) noexcept;

    /**
     * @brief Prepare one evaluation, resetting history if the stack structure or encoding changed.
     * @param effects Full ordered list of effects in this scope.
     * @param srgb Whether these effects receive display-encoded sRGB.
     * @param preview Whether the frame is an export that must leave committed history alone.
     */
    void Begin(std::span<const PostEffect> effects, bool srgb, bool preview);

    /**
     * @brief Return whether the stack holds retained history.
     */
    [[nodiscard]] bool HasHistory() const noexcept {
        return !history_.empty();
    }

    /**
     * @brief Read the compatible image while planning a stage.
     * @param input Format and extent of the current image.
     * @param stage Index of the effect in the stack.
     * @return Previously committed history, or null when the stage starts fresh.
     */
    [[nodiscard]] const ColorHistory* Previous(const FrameTarget& input, std::size_t stage) const;

    /**
     * @brief Retain an alternate target that becomes the history on successful submission.
     * @param frame Recorder that receives the native attachment.
     * @param input Image defining the history extent and source format.
     * @param stage Effect position in the current stack.
     * @param hdr Whether the stage history must preserve floating-point color.
     * @return Attachment index the caller must fully replace in this frame.
     */
    [[nodiscard]] unsigned
    StageImage(Frame& frame, const FrameTarget& input, std::size_t stage, bool hdr);

    /**
     * @brief Record a stage into the alternate image and stage a swap on submission.
     * @param frame Frame whose indexed target table receives the images.
     * @param source Current input target.
     * @param effect Validated Afterimage controls.
     * @param stage Index in this stack, including the stateless stages.
     * @return Index of the new history image, ready for downstream passes to sample.
     */
    [[nodiscard]] unsigned
    Append(Frame& frame, unsigned source, const PostEffect& effect, std::size_t stage);

    /**
     * @brief Sample the next glitch frame while staging its cursor transactionally.
     * @param options Playback settings for this effect.
     * @param stage Position in the stack.
     * @param preview Whether to leave the accepted cursor unchanged.
     * @return GPU data for an active burst or tail, or empty during bypass.
     */
    [[nodiscard]] std::optional<GlitchSample>
    AdvanceGlitch(const GlitchOptions& options, std::size_t stage, bool preview);

    /**
     * @brief Commit the new images after successful submission and discard staged state otherwise.
     * @param submitted Whether the graphics backend accepted the completed frame.
     */
    void Finish(bool submitted) noexcept;

private:

    /**
     * @brief Effect order identifying the last successful stack; uniform changes preserve history.
     */
    std::vector<PostEffect::Kind> kinds_;

    /**
     * @brief Effect state at a stack position, including holes for stateless stages.
     */
    using Stage = std::variant<std::monostate, ColorHistory, GlitchPlayback>;

    /**
     * @brief Temporal state published after the last accepted composition.
     */
    std::vector<Stage> history_;

    /**
     * @brief Planned replacement effect order.
     */
    std::vector<PostEffect::Kind> next_kinds_;

    /**
     * @brief Planned image swaps and playback cursors, discarded on failure.
     */
    std::vector<Stage> next_history_;

    /**
     * @brief Encoding of the last accepted stack input.
     */
    bool srgb_{};

    /**
     * @brief Encoding of the current planned stack input.
     */
    bool next_srgb_{};

    /**
     * @brief Whether the last accepted stack has the same stage layout and encoding.
     */
    bool compatible_{};
};

}  // namespace XOS::Nerion::Detail
#endif
