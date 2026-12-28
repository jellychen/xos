/**
 * @file v.h
 * @brief A compact axis control with pointer capture and native text editing.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_TRANSFORM_FIELD_V_H
#define APP_SR3D_COMPONENTS_MODULE_TRANSFORM_FIELD_V_H

#include <span>
#include <vector>
#include "../base/base.h"
#include "app/sr3d/event/transform.h"
#include "app/sr3d/event/window.h"
#include "components/ui/view/controller/basic/text-field.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep the readout centered while scrubbing. Enter a native editing session on click.
 */
class TransformField final : public UI::ElementGroup {
public:

    /**
     * @brief Configure an axis slot once during assembly.
     * @param id Stable property and axis key.
     * @param name Localized accessible label.
     */
    TransformField(Key id, Key name);

    /**
     * @brief Attach the owning window without retaining it.
     * @param events Document event bus.
     * @param property Transform row.
     * @param axis Zero-based coordinate or parameter slot.
     * @param generator Object index for a primitive field, negative for a transform.
     */
    void Bind(
        const std::shared_ptr<WindowEvents>& events,
        TransformEdit::Property              property,
        int                                  axis,
        int                                  generator = -1);

    /**
     * @brief Update the passive readout without replacing an active text draft.
     * @param value Scalar in display units.
     * @param selected Whether to present an actual value.
     * @param locked Whether the user may only inspect it.
     */
    void Present(float value, bool selected, bool locked);

    /**
     * @brief Reuse text editing and scrubbing for a signed scalar property.
     * @param value Initial value in millimeters.
     * @param commit Single notification when editing ends successfully.
     */
    void BindScalar(float value, std::function<void(float)> commit);
    /** @brief Accept unsigned keyboard input for a negative-only distance scale. */
    void AllowUnsignedMagnitude() { unsigned_magnitude_ = true; }

    /** @brief Override the pointer scale for a bounded scalar. The last sample ends capture. */
    void SetScalarScrub(
        float low, float high, float step, std::function<void(float, bool)> scrub) {
        minimum_ = low;
        maximum_ = high;
        scalar_step_ = step;
        scrub_ = std::move(scrub);
    }

    /** Keep the original rollback value while rebasing a constrained live scrub. */
    void PresentScrub(float value, int bound) {
        if (dragging_ && scrub_ && bound) {
            drag_value_ = value;
            scrub_bound_ = bound;
        }
        Present(value, true, false);
    }

    /** @brief Preview integer drags and drafts. An empty value restores the committed state. */
    void SetScalarPreview(std::function<void(std::optional<int>)> preview) {
        preview_ = std::move(preview);
    }

    /** @brief Accept an externally synchronized value without notifying its owner again. */
    void SyncInteger(int value) {
        committed_ = value;
        Present(value, true, false);
    }

    /**
     * @brief Update a passive derived measurement when its valid range changes with layout.
     * @param value Readout in integer ticks.
     * @param minimum Inclusive lower bound in ticks.
     * @param maximum Inclusive upper bound in ticks.
     */
    void SyncInteger(int value, int minimum, int maximum) {
        minimum_ = minimum;
        maximum_ = maximum;
        if (!editing_ && !pressed_) {
            committed_ = value;
            Present(value, true, !IsEnabled());
        }
        Invalidate();
    }

    /** @brief Return the starting integer for preview rollback. */
    [[nodiscard]] int CommittedInteger() const noexcept {
        return static_cast<int>(committed_);
    }

    /** @brief Scrub quantized values, keeping units and decimal formatting outside the editor. */
    void BindInteger(
        int                        value,
        int                        minimum,
        int                        maximum,
        std::string                unit,
        std::function<void(float)> commit,
        int                        divisor = 1);

    /** @brief Scrub by index and enter values in the displayed, nonuniform units. */
    void BindStops(
        int value, std::span<const float> stops, std::string unit, std::function<void(float)> commit);

private:

    /** @brief Translate internal slider ticks to the editable physical value. */
    [[nodiscard]] float DisplayValue(float value) const;

    /**
     * @brief Distinguish clicks from captured horizontal adjustment.
     * @param event Local pointer sample.
     * @return Whether this field owns the gesture.
     */
    bool OnPointer(const UI::PointerEvent& event) override;
    /** @brief Paint the proportional track behind the native caption for bounded inputs. */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;
    /**
     * @brief Handle keyboard focus traversal independently of pointer activation.
     * @param focused Whether the readout received keyboard focus.
     */
    void OnFocusChanged(bool focused) override;
    /**
     * @brief Stop the transient guide independently of an active drag or draft.
     */
    void OnPointerLeave() noexcept override;
    /**
     * @brief Update the measurement guide only on intent transitions.
     * @param editing True for a keyboard draft or a captured drag.
     * @param active Whether the guide should be shown.
     */
    void Highlight(bool editing, bool active);
    /**
     * @brief Handle native Escape while dragging even without an active IME session.
     * @param key Physical shortcut before text processing.
     * @return Whether the drag consumed the shortcut.
     */
    bool OnKeyInput(const UI::KeyEvent& key) override;
    /**
     * @brief Support stepping and editing when focus returns from the editor.
     * @param event Keyboard action.
     * @return Whether the field accepted the command.
     */
    bool OnTextInput(const UI::TextInputEvent& event) override;

    /**
     * @brief Select the current number for replacement.
     */
    void BeginText();
    /**
     * @brief Publish a valid draft or leave the last valid preview visible.
     */
    void PreviewText();
    /**
     * @brief Submit a typed value, or restore the original on cancellation.
     * @param commit Whether to keep the last valid value.
     * @param restore Whether Return or Escape should put focus back on the readout.
     */
    void EndText(bool commit, bool restore);
    /**
     * @brief Route a single component change through the document channel.
     * @param phase Preview, commit or cancellation.
     * @param value Display-unit value for previews.
     */
    void Send(TransformChanged::Phase phase, float value = 0);
    /**
     * @brief Finish a captured gesture and release the active tint.
     * @param commit False when the capture was cancelled.
     */
    void EndDrag(bool commit);

    /**
     * @brief The two presentations share one hit area.
     */
    std::shared_ptr<UI::Element>   caption_;
    std::shared_ptr<UI::TextField> editor_;
    std::weak_ptr<WindowEvents>    events_;
    TransformEdit::Property        property_ = TransformEdit::Property::POSITION;
    /** @brief Optional scalar sink with the last committed value for Escape. */
    std::function<void(float)>              scalar_;
    std::function<void(float, bool)>        scrub_;
    bool                                    unsigned_magnitude_{};
    float                                   scalar_step_{};
    int                                     scrub_bound_{};
    std::function<void(std::optional<int>)> preview_;
    float                                   committed_{};
    bool                                    integer_ = false;
    std::vector<float>                      stops_;
    int                                     divisor_ = 1;
    float                                   minimum_ = -1000.f, maximum_ = 1000.f;
    std::string                             unit_;
    int                                     axis_ = 0;
    /**
     * @brief Route generator edits separately from scale and dimensions.
     */
    int  generator_ = -1;
    bool hovering_  = false;

    /**
     * @brief Value comes from the renderer. Accumulate drag deltas at higher precision.
     */
    float  value_      = 0;
    double drag_value_ = 0;
    float  last_x_     = 0;
    bool   selected_   = false;
    bool   pressed_    = false;
    bool   dragging_   = false;
    bool   editing_    = false;
    bool   valid_      = true;
    bool   restoring_  = false;
};
}
#endif
