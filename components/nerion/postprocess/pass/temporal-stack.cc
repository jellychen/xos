/**
 * @file temporal-stack.cc
 * @brief Stage temporal effect images and playback state before accepting a composition.
 */

#include "temporal-stack.h"
#include "../../adapter/frame.h"

#include <algorithm>
#include <functional>

namespace XOS::Nerion::Detail {

/**
 * @brief Find a stage that needs renderer-local state across accepted frames.
 * @param effects Effect stack being evaluated.
 * @return True when at least one effect keeps a history image or playback cursor.
 */
bool TemporalStack::NeedsHistory(std::span<const PostEffect> effects) noexcept {
    return std::ranges::any_of(effects, [](const PostEffect& effect) {
        const auto* ssr = effect.SsrSettings();
        return effect.kind_ == PostEffect::AFTERIMAGE || effect.kind_ == PostEffect::GLITCH ||
               (ssr && ssr->Bounces());
    });
}

/**
 * @brief Compare the stage topology and prepare only the state that might be committed.
 * @param effects Complete stack in execution order.
 * @param srgb Whether the source is display encoded.
 * @param preview Whether this evaluation must leave retained history untouched.
 */
void TemporalStack::Begin(std::span<const PostEffect> effects, bool srgb, bool preview) {
    compatible_ =
        srgb == srgb_ &&
        std::ranges::equal(
            kinds_, effects, std::ranges::equal_to{}, std::identity{}, &PostEffect::kind_);
    if (preview) {
        return;
    }
    next_srgb_ = srgb;
    next_kinds_.clear();
    next_history_.clear();
    // Removed stages release their references when the new composition is accepted.
    if (NeedsHistory(effects)) {
        next_kinds_.reserve(effects.size());
        for (const auto& effect : effects) {
            next_kinds_.push_back(effect.kind_);
        }
        next_history_.resize(effects.size());
    }
}

/**
 * @brief Select committed history only when it can be sampled in the current pixel domain.
 * @param input Current format and dimensions.
 * @param stage Index within the effect list.
 * @return Previously committed stage state, or null for a reset stage.
 */
const ColorHistory* TemporalStack::Previous(const FrameTarget& input, std::size_t stage) const {
    if (!compatible_ || stage >= history_.size()) {
        return nullptr;
    }
    const auto* history = std::get_if<ColorHistory>(&history_[stage]);
    return history && history->previous_.image_ && history->previous_.size_ == input.size_ &&
                   history->input_hdr_ == input.hdr_
               ? history
               : nullptr;
}

/**
 * @brief Reserve the alternate image and stage its ownership change for a successful submission.
 * @param frame Frame holding the source attachment and queued effects.
 * @param input Attachment describing the stage's extent and input format.
 * @param stage Position of the temporal stage.
 * @param hdr Floating-point storage requirement of the new history image.
 * @return Index of the attachment to write.
 */
unsigned
TemporalStack::StageImage(Frame& frame, const FrameTarget& input, std::size_t stage, bool hdr) {
    const auto* previous = Previous(input, stage);
    const auto  output =
        previous && previous->alternate_.image_
             ? previous->alternate_
             : FrameTarget{
                   .size_ = input.size_, .image_ = std::make_shared<const std::byte>(), .hdr_ = hdr};
    auto& next                  = next_history_[stage].emplace<ColorHistory>();
    next.input_hdr_             = input.hdr_;
    next.previous_              = output;
    next.previous_.initialized_ = true;
    if (previous) {
        next.alternate_ = previous->previous_;
    }
    const auto target = static_cast<unsigned>(frame.targets_.size());
    frame.targets_.push_back(output);
    return target;
}

/**
 * @brief Schedule Afterimage using a read-only previous image and one new history write.
 * @param frame Frame holding both sampled and produced attachments.
 * @param source Index of the current image.
 * @param effect Validated Afterimage parameters.
 * @param stage Effect position in the current stack.
 * @return Index of the new history image for downstream sampling.
 */
unsigned
TemporalStack::Append(Frame& frame, unsigned source, const PostEffect& effect, std::size_t stage) {
    const auto* previous = Previous(frame.targets_[source], stage);
    const auto  target   = StageImage(frame, frame.targets_[source], stage, true);
    // Zero damping seeds the recurrence using the current input, without sampling uninitialized
    // storage.
    std::optional<unsigned> overlay;
    if (previous && effect.parameters_[0] != 0) {
        overlay = static_cast<unsigned>(frame.targets_.size());
        frame.targets_.push_back(previous->previous_);
    }
    frame.passes_.emplace_back(
        PostProcessPass{source, target, overlay ? effect : PostEffect::Afterimage(0), overlay});
    return target;
}

/**
 * @brief Compute one glitch sample using a copy of the last accepted cursor.
 * @param options Configuration of the playback sequence for this frame.
 * @param stage Index in the current composition stack.
 * @param preview True for snapshots that must not consume a random draw.
 * @return GPU sample, or empty when this frame forwards its input.
 */
std::optional<GlitchSample>
TemporalStack::AdvanceGlitch(const GlitchOptions& options, std::size_t stage, bool preview) {
    const auto* previous = compatible_ && stage < history_.size()
                               ? std::get_if<GlitchPlayback>(&history_[stage])
                               : nullptr;
    auto        cursor   = previous ? *previous : GlitchPlayback{};
    auto        sample   = cursor.Advance(options);
    if (!preview) {
        next_history_[stage] = std::move(cursor);
    }
    return sample;
}

/**
 * @brief Publish staged history only after its writes have been accepted by the backend.
 * @param submitted Whether the planned frame was submitted successfully.
 */
void TemporalStack::Finish(bool submitted) noexcept {
    if (submitted) {
        kinds_.swap(next_kinds_);
        history_.swap(next_history_);
        srgb_ = next_srgb_;
    }
    next_kinds_.clear();
    next_history_.clear();
}

}  // namespace XOS::Nerion::Detail
