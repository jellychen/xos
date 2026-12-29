/**
 * @file element.h
 * @brief Defines the shared Yoga, Skia and event contract for UI components.
 */

#ifndef NXR_UI_VIEW_BASE_ELEMENT_H
#define NXR_UI_VIEW_BASE_ELEMENT_H

#include "element-state-styles.h"
#include "../animation/animation-builder.h"
#include "../attr/element-state-style.h"
#include "element-state.h"
#include "event.h"
#include "../../intl/localization-manager.h"
#include "../../backend/pointer-event.h"
#include "../../backend/text-input-event.h"
#include "../../backend/text-input-state.h"
#include "../../backend/window.h"
#include "../../renderer/box-shadow.h"
#include "../../renderer/background-fill.h"

#include "include/core/SkColor.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSize.h"

#include <yoga/Yoga.h>

#include <functional>
#include <initializer_list>
#include <array>
#include <memory>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

class SkCanvas;
class SkPath;
class SkShader;
class SkRRect;

namespace XOS::UI {

class ViewFactory;
class ElementGroup;
class ElementHost;
class Popup;
class ThemeSession;
class Timeline;
class AnimationHandle;
struct AnimationValues;

namespace Detail {
class TileCache;
enum class AnimationProperty;
struct AnimationPose;
struct AnimationTrack;
struct TimelineEntry;
struct AnimationTracks;
struct ElementAnimationLoop;
struct ChildSpatialIndex;
struct ElementChildren;
struct ElementTransform;
struct PaintBorderStyle;
struct StateTransition;
struct ViewDecoration;
}

/**
 * @brief One element in a single-parent desktop view tree.
 * @details An element owns a Yoga node. Containers manage descendants and the host schedules draws.
 *          Use from the UI thread. Measurement callbacks must leave the tree unchanged.
 */
class Element : public std::enable_shared_from_this<Element> {
public:

    /**
     * @brief Callback which consumes an event in the receiving view's coordinates.
     */
    using PointerHandler = std::function<bool(const PointerEvent&)>;

    /**
     * @brief Retains one external listener for capture, target or bubble dispatch.
     */
    using EventHandler = std::function<void(ViewEvent&)>;

    /**
     * @brief Listener identity for explicit removal.
     */
    using ListenerId = std::uint64_t;

    /**
     * @brief Per-view animation ID, with zero representing rejection.
     */
    using AnimationId = std::uint64_t;

    /**
     * @brief Apply eased progress to this view's properties during a native frame.
     */
    using AnimationStep = std::function<void(Element&, double)>;

    /**
     * @brief Create a leaf whose intrinsic content is measured by Yoga.
     */
    Element();

    /**
     * @brief Dispose of the node and detach its owned descendants from Yoga.
     */
    virtual ~Element();

    /**
     * @brief Prevent one object from copying its Yoga identity.
     * @param other Source view.
     */
    Element(const Element& other) = delete;

    /**
     * @brief Prevent changes to the ownership of a view already in the tree.
     * @param other Source view.
     * @return This view.
     */
    Element& operator=(const Element& other) = delete;

    /**
     * @brief Set one case-sensitive declarative attribute.
     * @param name Attribute name accepted by the component or common layout contract.
     * @param value UTF-8 attribute value. Invalid values leave the previous value in place.
     * @return True on success, false if the name or value is unsupported.
     */
    virtual bool SetAttribute(std::string_view name, std::string_view value);

    /**
     * @brief Optional plain text shown on hover and keyboard focus. Empty clears the hint.
     * @param text Text supplied by the caller.
     */
    void SetTooltip(std::string_view text);

    /**
     * @brief Read the tooltip.
     * @return The current tooltip.
     */
    [[nodiscard]] std::string_view GetTooltip() const noexcept {
        return tooltip_ ? std::string_view(*tooltip_) : std::string_view{};
    }

    /**
     * @brief Apply any component attribute and report its name, view ID and expected format on
     * failure.
     * @param name Attribute name from the layout declaration.
     * @param value New property value.
     * @param error Receives diagnostic text on failure.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool
    TrySetAttribute(std::string_view name, std::string_view value, std::string& error);

    /**
     * @brief Reapply an inherited theme binding to an existing element.
     * @param name Declarative appearance property.
     * @param value Resolved theme value.
     * @return True when accepted, including an inherited role shadowed by local styling.
     */
    virtual bool ApplyThemeBinding(std::string_view name, std::string_view value) {
        return SetAttribute(name, value);
    }

    /**
     * @brief Set both requested layout dimensions and invalidate the owning view tree.
     * @param size Finite nonnegative width and height in logical pixels.
     * @return True when both dimensions were accepted. Yoga applies the parent constraints.
     */
    bool SetSize(SkSize size);

    /**
     * @brief Assign a finite nonnegative point extent without parsing a string.
     * @param width Horizontal extent in the target coordinate space.
     * @return True if the change to width was accepted.
     */
    bool SetWidth(float width) noexcept;

    /**
     * @brief Update the height.
     * @param height Vertical extent in the target coordinate space.
     * @return True if the change to height was accepted.
     */
    bool SetHeight(float height) noexcept;

    /**
     * @brief Apply a list of layout properties together. Invalid input leaves all axes unchanged.
     */
    using LayoutAttribute = std::pair<std::string_view, std::string_view>;

    /**
     * @brief Update the layout.
     * @param attributes Attributes for layout.
     * @return True if the change to layout was accepted.
     */
    bool SetLayout(std::span<const LayoutAttribute> attributes);

    /**
     * @brief Update the layout.
     * @param attributes Attributes for layout.
     * @return True if the change to layout was accepted.
     */
    bool SetLayout(std::initializer_list<LayoutAttribute> attributes) {
        return SetLayout(std::span(attributes.begin(), attributes.size()));
    }

    /**
     * @brief Report the first rejected property and its one-based index. Clear error on success.
     * @param attributes Attributes for layout.
     * @param error Receives diagnostic text on failure.
     * @return True if the change to layout was accepted.
     */
    [[nodiscard]] bool SetLayout(std::span<const LayoutAttribute> attributes, std::string& error);

    /**
     * @brief Report the first rejected property and its one-based index. Clear error on success.
     * @param attributes Attributes for layout.
     * @param error Receives diagnostic text on failure.
     * @return True if the change to layout was accepted.
     */
    [[nodiscard]] bool SetLayout(
        std::initializer_list<LayoutAttribute> attributes,
        std::string&                           error) {
        return SetLayout(std::span(attributes.begin(), attributes.size()), error);
    }

    /**
     * @brief Set a responsive extent using the same units as XML.
     * @param width Width in logical pixels, a percentage of the parent width, or auto.
     * @param height Height in logical pixels, a percentage of the parent height, or auto.
     * @return True when both dimensions were accepted. An invalid token leaves both unchanged.
     */
    bool SetSize(std::string_view width, std::string_view height);

    /**
     * @brief Set a text property using the active language resources.
     * @param name Text property accepted by the component, such as text, placeholder or title.
     * @param id Resource identifier without the @string/ prefix.
     * @param arguments Optional named template values.
     * @return True when the translated value was applied.
     */
    [[nodiscard]] bool SetLocalizedAttribute(
        std::string_view                      name,
        std::string_view                      id,
        const LocalizationManager::Arguments& arguments = {});

    /**
     * @brief Edit Yoga styles that do not have a typed or declarative view setter.
     * @param edit Applies only YGNodeStyle setters to the borrowed node during the call.
     */
    void EditLayout(const std::function<void(YGNodeRef)>& edit);

    /**
     * @brief Determine whether the root requires layout before it paints.
     * @param available Available logical viewport size.
     * @param direction Root writing direction.
     * @return True when constraints or the Yoga tree have changed.
     */
    [[nodiscard]] bool NeedsLayout(SkSize available, YGDirection direction = YGDirectionLTR)
        const noexcept;

    /**
     * @brief Compute Yoga layout for a detached root or the root owned by a ElementHost.
     * @param available Available logical dimensions, both nonnegative.
     * @param direction Root writing direction passed to Yoga.
     */
    void Layout(SkSize available, YGDirection direction = YGDirectionLTR);

    /**
     * @brief Mark this element dirty and request a native paint on the UI thread.
     * @details Multiple requests before a frame coalesce. Drawing runs in the system paint
     *          callback. Detached elements keep their dirty state until painted or attached.
     */
    void Invalidate() noexcept;

    /**
     * @brief Update this element on the native display clock and repaint the resulting content.
     * @param update Receives elapsed seconds since its first delivered tick, or {} to stop.
     * @details All active elements in one window sample the same tick. Install on the UI thread.
     *          A system exposure can repaint the last state between ticks. With no native clock,
     *          application-driven Invalidate calls still work.
     */
    void SetAnimationLoop(std::function<void(double)> update);

    /**
     * @brief Query the latest rectangle relative to this view's parent's content origin.
     * @return Logical layout rectangle, or an empty rectangle before layout.
     */
    [[nodiscard]] SkRect GetBounds() const noexcept;

    /**
     * @brief Diagnostic invalidation counter for this subtree. It does not count presented frames.
     * @return The current paint revision.
     */
    [[nodiscard]] std::uint64_t GetPaintRevision() const noexcept {
        return paint_revision_;
    }

    /**
     * @brief Root declaration for ElementHost::OpenWindow. See Window for the installed material.
     * @return The current window backdrop.
     */
    [[nodiscard]] WindowBackdrop GetWindowBackdrop() const noexcept;

    /**
     * @brief Set the material before attaching the root. The native surface owns it thereafter.
     * @param role Semantic role exposed to the platform.
     * @return True if the change to window backdrop was accepted.
     */
    [[nodiscard]] bool SetWindowBackdrop(WindowBackdrop role);

    /**
     * @brief Query the declarative identifier of this view.
     * @return Borrowed identifier, valid until its next assignment.
     */
    [[nodiscard]] std::string_view GetId() const noexcept;

    /**
     * @brief Check whether this element can host children from a layout.
     * @return True if the builder may attach child views.
     */
    [[nodiscard]] bool AcceptsLayoutChildren() const noexcept {
        return accepts_layout_children_;
    }

    /**
     * @brief Detach this element from its parent. An externally retained element remains usable.
     * @return True if the operation succeeds.
     */
    bool Remove();

    /**
     * @brief Set the text property on a supporting component, without replacing child views.
     * @param text Text supplied by the caller.
     * @return True if the change to text content was accepted.
     */
    bool SetTextContent(std::string_view text) {
        return SetAttribute("text", text);
    }

    /**
     * @brief Borrow the immediate parent in the current element tree.
     * @return Parent or null for root and detached views. Requery after tree mutations.
     */
    [[nodiscard]] Element* GetParent() const noexcept;

    /**
     * @brief Get the live scene that contains this element.
     * @return Shared host, or null when the element is detached or the window is closed.
     */
    [[nodiscard]] std::shared_ptr<ElementHost> GetElementHost() const noexcept;

    /**
     * @brief Set an opaque or translucent background color.
     * @param color Skia premultiplication-independent sRGB color.
     */
    void SetBackground(SkColor color) noexcept;

    /**
     * @brief Set a two-stop gradient that scales to the view's current bounds.
     * @param degrees Finite angle where zero points right and 90 points down.
     * @param start Color at the first end of the gradient.
     * @param end Color at the last end of the gradient.
     * @return True when the gradient was installed.
     */
    bool SetBackgroundGradient(float degrees, SkColor start, SkColor end);

    /**
     * @brief Replace fills, back to front. An invalid layer leaves the old background intact.
     * @param fills Fills for background fills.
     * @return True if the change to background fills was accepted.
     */
    bool SetBackgroundFills(std::span<const BackgroundFill> fills);

    /**
     * @brief Replace fills, back to front. An invalid layer leaves the old background intact.
     * @param fills Fills for background fills.
     * @return True if the change to background fills was accepted.
     */
    bool SetBackgroundFills(std::initializer_list<BackgroundFill> fills) {
        return SetBackgroundFills(std::span(fills.begin(), fills.size()));
    }

    /**
     * @brief Remove the gradient so the configured solid background becomes visible.
     */
    void ClearBackgroundGradient() noexcept;

    /**
     * @brief Set the inside border without changing Yoga layout or content padding.
     * @param width Nonnegative logical thickness.
     * @param color sRGB border color.
     * @return True when the thickness is valid.
     */
    bool SetBorder(float width, SkColor color);

    /**
     * @brief Set an inside border with constant device thickness across DPI and view zoom.
     * @param pixels Nonnegative physical pixels. Use one for a hairline.
     * @param color sRGB border color.
     * @return True when the thickness is valid.
     */
    bool SetPhysicalBorder(float pixels, SkColor color);

    /**
     * @brief Round the background and border at every corner.
     * @param radius Nonnegative logical radius, scaled down for smaller bounds.
     * @return True when the radius is valid.
     */
    bool SetCornerRadius(float radius) noexcept;

    /**
     * @brief Set independent radii in clockwise order from the top-left corner.
     * @param radii Four nonnegative logical radii.
     * @return True when all four radii are valid.
     */
    bool SetCornerRadii(const std::array<float, 4>& radii);

    /**
     * @brief Apply the rounded outline to content, descendants and pointer hit tests.
     * @param clip True to clip to the outline. False keeps rectangular content bounds.
     */
    void SetClipToOutline(bool clip) noexcept;

    /**
     * @brief Clip content and pointer hits to a path in local logical coordinates.
     * @param path File path or resource identifier.
     * @return True if the change to clip path was accepted.
     */
    bool SetClipPath(const SkPath& path);

    /**
     * @brief Remove the custom clipping geometry from subsequent paints.
     */
    void ClearClipPath() noexcept;

    /**
     * @brief Mask the composed subtree with local shader alpha. Null clears the visual mask.
     * @param mask Mask for alpha mask.
     */
    void SetAlphaMask(sk_sp<SkShader> mask);

    /**
     * @brief Fit a declarative alpha mask to the element on each size change.
     * @param fill Fill for alpha mask fill.
     * @return True if the change to alpha mask fill was accepted.
     */
    bool SetAlphaMaskFill(const BackgroundFill& fill);

    /**
     * @brief Apply a bounded Gaussian blur to the content group, including its children.
     * @param sigma Sigma for layer blur.
     * @return True if the change to layer blur was accepted.
     */
    bool SetLayerBlur(float sigma);

    /**
     * @brief Read the layer blur.
     * @return The current layer blur.
     */
    [[nodiscard]] float GetLayerBlur() const noexcept;

    /**
     * @brief Apply a row-major 4x5 RGBA matrix to the whole group. Offsets use normalized channels.
     * @param matrix Matrix for layer color matrix.
     * @return True if the change to layer color matrix was accepted.
     */
    bool SetLayerColorMatrix(const std::array<float, 20>& matrix);

    /**
     * @brief Remove the color transform applied to the composited layer.
     */
    void ClearLayerColorMatrix() noexcept;

    /**
     * @brief Composite the content group over its parent. Defaults to source-over.
     * @param mode Mode for layer blend mode.
     * @return True if the change to layer blend mode was accepted.
     */
    bool SetLayerBlendMode(SkBlendMode mode);

    /**
     * @brief Set additional strokes, back to front. Pass an empty list to clear.
     * @param strokes Strokes for outline strokes.
     * @return True if the change to outline strokes was accepted.
     */
    bool SetOutlineStrokes(std::span<const OutlineStroke> strokes);

    /**
     * @brief Set additional strokes, back to front. Pass an empty list to clear.
     * @param strokes Strokes for outline strokes.
     * @return True if the change to outline strokes was accepted.
     */
    bool SetOutlineStrokes(std::initializer_list<OutlineStroke> strokes) {
        return SetOutlineStrokes(std::span(strokes.begin(), strokes.size()));
    }

    /**
     * @brief Set this view's group opacity, applied once to its composited subtree.
     * @param opacity Finite value between zero and one.
     * @return True when applied.
     */
    bool SetOpacity(float opacity) noexcept;

    /**
     * @brief Read this view's local opacity for its current interaction state.
     * @return Fraction from zero to one, defaulting to one.
     */
    [[nodiscard]] float GetOpacity() const noexcept;

    /**
     * @brief Resolve this view's opacity through its live parent chain.
     * @return Product of local and ancestor opacities, from zero to one.
     * @details Use for external layers. Skia applies each group's local opacity when compositing.
     */
    [[nodiscard]] float GetEffectiveOpacity() const noexcept;

    /**
     * @brief Set whether this element and its subtree can receive user input.
     * @param enabled True to allow interaction when ancestors are also enabled.
     */
    virtual void SetEnabled(bool enabled);

    /**
     * @brief Read this element's effective enabled state, including its ancestors.
     * @return True when this branch accepts input.
     */
    [[nodiscard]] bool IsEnabled() const noexcept;

    /**
     * @brief Allow plain elements to participate in keyboard focus navigation.
     * @param focusable True to allow keyboard and programmatic focus.
     */
    void SetFocusable(bool focusable) noexcept;

    /**
     * @brief Determine which interaction style applies to the element.
     * @return Disabled, focus, hover or normal in that order of precedence.
     */
    [[nodiscard]] ElementState GetState() const noexcept;

    /**
     * @brief Read the active interaction and semantic flags.
     * @return The current states.
     */
    [[nodiscard]] ElementStates GetStates() const noexcept;

    /**
     * @brief Additional presentation flags do not change input or accessibility policy.
     * @param state State to apply.
     * @param enabled Visual state to apply.
     * @return True if the change to visual state was accepted.
     */
    bool SetVisualState(ElementState state, bool enabled) noexcept;

    /**
     * @brief Preview a style without dispatching input, moving focus or changing selection.
     * @param state State to apply.
     */
    void SetStatePreview(std::optional<ElementState> state) noexcept;

    /**
     * @brief Replace the paint overrides for one interaction state.
     * @param state State to configure.
     * @param style Optional overrides that fall back to normal styling when absent.
     * @return True if the state and values are valid.
     */
    bool SetStateStyle(ElementState state, const ElementStateStyle& style);

    /**
     * @brief Enable the default 240 ms interaction spring for this element's state styles.
     * @return True after storing the preset.
     */
    bool SetStateTransition();

    /**
     * @brief Configure the standard interaction spring used by the XML shorthand.
     * @return True after storing the preset.
     */
    bool SetDesktopTransition();

    /**
     * @brief Ease interaction style changes on the window's native frame clock.
     * @param duration Positive running time up to 24 hours, or zero to use immediate changes.
     * @param easing Timing curve for changes in either direction.
     * @return True if the duration is valid.
     * @details Color transitions require a solid state override at both ends, including normal
     *          style fallback. Opacity and transform can interpolate to and from base values.
     *          Springs carry transform velocity across interrupted transitions.
     */
    bool SetStateTransition(std::chrono::milliseconds duration, Easing easing = Easing::Ease());

    /**
     * @brief Change this element's paint and pointer order among its direct siblings.
     * @param index Signed order. Higher values paint and receive pointer hits above lower values.
     */
    void SetZIndex(std::int32_t index) noexcept;

    /**
     * @brief Read the configured local stacking order.
     * @return Signed index, zero by default.
     */
    [[nodiscard]] std::int32_t GetZIndex() const noexcept;

    /**
     * @brief Set the affine transform of this element and its descendants after Yoga layout.
     * @param matrix Finite two-dimensional transform in element-local coordinates.
     * @return True when the matrix is valid. The identity removes visual transformation.
     */
    bool SetTransform(const SkMatrix& matrix);

    /**
     * @brief Read the currently displayed element-local matrix before applying its origin.
     * @return Identity when no transform is configured.
     */
    [[nodiscard]] SkMatrix GetTransform() const noexcept;

    /**
     * @brief Change the pivot used for rotation, scaling and other linear operations.
     * @param x Horizontal pivot in logical pixels or percent of the laid-out width.
     * @param y Vertical pivot in logical pixels or percent of the laid-out height.
     * @return True when both coordinates are supported finite lengths.
     */
    bool SetTransformOrigin(YGValue x, YGValue y);

    /**
     * @brief Start a group with Animate().X(60).Opacity(.5f).Play(200).
     * @return Animation builder bound to this element.
     */
    [[nodiscard]] AnimationBuilder Animate() noexcept {
        return AnimationBuilder(weak_from_this());
    }

    /**
     * @brief Parse and play the same declaration accepted by XML's animate attribute.
     * @param declaration Layout declaration to instantiate.
     * @return Handle for observing or controlling playback.
     */
    AnimationHandle Animate(std::string_view declaration);

    /**
     * @brief Convenience animations use milliseconds. Keep the returned handle only for playback
     * control.
     * @param ms Duration in milliseconds.
     * @return Handle for observing or controlling playback.
     */
    AnimationHandle FadeIn(int ms = 200);

    /**
     * @brief Animate opacity toward transparency.
     * @param ms Duration in milliseconds.
     * @return Handle for observing or controlling playback.
     */
    AnimationHandle FadeOut(int ms = 200) {
        return Animate().Opacity(0).Play(ms);
    }

    /**
     * @brief Animate the translation to the requested endpoint.
     * @param x Horizontal coordinate.
     * @param y Vertical coordinate.
     * @param ms Duration in milliseconds.
     * @return Handle for observing or controlling playback.
     */
    AnimationHandle MoveTo(float x, float y, int ms = 200) {
        return Animate().Move(x, y).Play(ms);
    }

    /**
     * @brief Animate the view toward the requested scale.
     * @param factor Factor.
     * @param ms Duration in milliseconds.
     * @return Handle for observing or controlling playback.
     */
    AnimationHandle ScaleTo(float factor, int ms = 200) {
        return Animate().Scale(factor).Play(ms);
    }

    /**
     * @brief Animate view properties with a reusable timing curve.
     * @param duration Positive duration, up to 24 hours.
     * @param easing Timing curve used for interpolation.
     * @param step Callback receiving eased progress on the UI thread.
     * @param complete Optional callback after the final step.
     * @return Animation ID or zero on invalid input.
     */
    AnimationId Animate(
        std::chrono::milliseconds     duration,
        Easing                        easing,
        AnimationStep                 step,
        std::function<void(Element&)> complete = {});

    /**
     * @brief Animate a property callback with detailed playback controls.
     * @param options Duration, delay, easing and repeat direction.
     * @param step Callback receiving the eased position on the UI thread.
     * @param complete Optional callback when the timeline settles or is explicitly finished.
     * @return Animation ID or zero for invalid input.
     */
    AnimationId Animate(
        const AnimationOptions&       options,
        AnimationStep                 step,
        std::function<void(Element&)> complete = {});

    /**
     * @brief Fade the base opacity from its current value, replacing a previous built-in fade.
     * @param opacity Target opacity from zero to one.
     * @param duration Positive transition duration.
     * @param easing Timing curve for the fade.
     * @return Animation ID or zero on invalid input.
     */
    AnimationId AnimateOpacity(
        float                     opacity,
        std::chrono::milliseconds duration,
        Easing                    easing = Easing::Ease());

    /**
     * @brief Fade the base opacity with delay, repeats and optional completion.
     * @param opacity Target opacity, between zero and one.
     * @param options Playback timing and direction.
     * @param complete Callback invoked when this track settles, if supplied.
     * @return Animation ID or zero on invalid input.
     */
    AnimationId AnimateOpacity(
        float                         opacity,
        const AnimationOptions&       options,
        std::function<void(Element&)> complete = {});

    /**
     * @brief Animate the base matrix, replacing a previous built-in transform animation.
     * @param matrix Target finite affine matrix in element-local coordinates.
     * @param duration Positive transition duration, up to 24 hours.
     * @param easing Timing curve for the transform.
     * @return Animation ID or zero if the target or duration is invalid.
     */
    AnimationId AnimateTransform(
        const SkMatrix&           matrix,
        std::chrono::milliseconds duration,
        Easing                    easing = Easing::Ease());

    /**
     * @brief Interpolate the base matrix with delay, repeats and optional completion.
     * @param matrix Target finite affine matrix.
     * @param options Playback timing and direction.
     * @param complete Callback invoked when this track settles, if supplied.
     * @return Animation ID or zero on invalid input.
     * @details An immediate one-shot forward spring carries velocity from a running direct
     *          forward animation of this base transform.
     */
    AnimationId AnimateTransform(
        const SkMatrix&               matrix,
        const AnimationOptions&       options,
        std::function<void(Element&)> complete = {});

    /**
     * @brief Suspend an animation and keep the last displayed property values.
     * @param id Identity returned by this element when scheduling a track.
     * @return True when a pending or running animation became paused.
     */
    bool PauseAnimation(AnimationId id) noexcept;

    /**
     * @brief Resume a paused animation with its prior elapsed time or remaining delay.
     * @param id Identity returned by this element.
     * @return True when playback resumed.
     */
    bool ResumeAnimation(AnimationId id) noexcept;

    /**
     * @brief Reset a registered track to its starting pose and reactivate its frame source.
     * @param id Track identity returned by registration.
     * @return True when the live track was restarted.
     */
    bool RestartAnimation(AnimationId id);

    /**
     * @brief Apply the endpoint immediately and deliver completion once.
     * @param id Identity returned by this element.
     * @return True if a track was removed and its endpoint applied.
     * @details Indefinite playback finishes at the end of its current traversal.
     */
    bool FinishAnimation(AnimationId id);

    /**
     * @brief Query whether the specified animation is still scheduled or paused.
     * @param id Identity returned by this element.
     * @return True when the registry still owns the track.
     */
    [[nodiscard]] bool HasAnimation(AnimationId id) const noexcept;

    /**
     * @brief Read whether a registered animation is paused or waiting for explicit playback.
     * @param id Registered animation identity.
     * @return True for a live paused track.
     */
    [[nodiscard]] bool IsAnimationPaused(AnimationId id) const noexcept;

    /**
     * @brief Cancel a running animation without delivering its completion callback.
     * @param id Identity returned by this view.
     * @return True when a track was removed.
     */
    bool CancelAnimation(AnimationId id) noexcept;

    /**
     * @brief Stop this view's animations and loop at their current pose, including paused tracks.
     */
    void StopAnimations() noexcept;

    /**
     * @brief Set the pointer style for this view, or restore inherited behavior.
     * @param cursor Explicit style, or no value to inherit.
     */
    void SetCursor(std::optional<Cursor> cursor);

    /**
     * @brief Apply a CSS-style cursor attribute with optional local image candidates.
     * @param style CSS cursor value.
     * @param directory Directory for relative image URLs.
     * @return True when accepted.
     */
    bool SetCursorStyle(std::string_view style, const std::filesystem::path& directory = {});

    /**
     * @brief Cache a relatively stable subtree in bounded physical raster tiles.
     * @param enabled True to enable caching inside the view's content bounds.
     */
    void SetTileCaching(bool enabled);

    /**
     * @brief Release idle tile backings in this subtree, returning nominal pixel bytes released.
     * @return Amount of cache storage released.
     */
    std::size_t ReleaseTileCaches() noexcept;

    /**
     * @brief Paint an outside shadow within the parent's content clip.
     * @param offset Finite horizontal and vertical displacement in logical pixels.
     * @param sigma Blur standard deviation in logical pixels from zero to 128.
     * @param color Shadow color. Transparent disables the shadow.
     * @return True when the requested shadow is valid.
     */
    bool SetShadow(SkPoint offset, float sigma, SkColor color);

    /**
     * @brief Replace the shadow stack, with the first entry painted closest to the viewer.
     * @param shadows Borrowed specifications. An empty span clears the stack.
     * @return True if every shadow has finite geometry and a supported blur radius.
     */
    bool SetBoxShadows(std::span<const BoxShadow> shadows);

    /**
     * @brief Blur previously drawn Skia content inside this element's outline.
     * @param sigma Gaussian standard deviation in logical pixels from zero to 64. Zero disables it.
     * @return True for a finite supported blur value.
     */
    bool SetBackdropBlur(float sigma);

    /**
     * @brief Read the configured standard deviation of the backdrop filter.
     * @return Logical pixel value, or zero when disabled.
     */
    [[nodiscard]] float GetBackdropBlur() const noexcept;

    /**
     * @brief Change whether this view participates in layout, painting and hit testing.
     * @param visible True when visible.
     */
    void SetVisible(bool visible) noexcept;

    /**
     * @brief Read effective visibility at this node, including its parent's presentation policy.
     * @return True when this node is visible. Ancestor visibility is evaluated separately.
     */
    [[nodiscard]] bool IsVisible() const noexcept;

    /**
     * @brief Choose whether unhandled presses inside this view move its host window.
     * @param draggable True for a title bar, false to exclude this area from an ancestor's drag
     * region.
     */
    void SetWindowDrag(bool draggable) noexcept;

    /**
     * @brief Register a receiver for pointer events in this view's coordinates.
     * @param handler Callback returning true to handle the event, or empty to clear.
     */
    void SetPointerHandler(PointerHandler handler);

    /**
     * @brief Allow right and middle button presses to use normal pointer capture.
     * @param enabled False retains the platform context menu behavior.
     */
    void SetAuxiliaryDragEnabled(bool enabled) noexcept {
        auxiliary_drag_enabled_ = enabled;
    }

    /**
     * @brief Observe an event during one phase of propagation.
     * @param type Case-sensitive event type, such as pointer-down or click.
     * @param phase Phase used for traversal. At-target delivery includes capture and bubble
     * listeners.
     * @param handler Callback borrowed through dispatch.
     * @return Nonzero identity or zero for an invalid listener.
     */
    ListenerId AddEventListener(std::string type, EventPhase phase, EventHandler handler);

    /**
     * @brief Observe this element directly, matching an XML on-* binding.
     * @param type Case-sensitive event name.
     * @param handler Receiver retained until removal or element destruction.
     * @return Listener identity, or zero for an invalid listener.
     */
    ListenerId AddEventListener(std::string type, EventHandler handler) {
        return AddEventListener(std::move(type), EventPhase::TARGET, std::move(handler));
    }

    /**
     * @brief Remove an event listener, including during dispatch.
     * @param id Identity returned by AddEventListener.
     */
    void RemoveEventListener(ListenerId id) noexcept;

    /**
     * @brief A move-only subscription. Destroying or resetting it removes the listener.
     */
    class Subscription;

    /**
     * @brief Subscribe on a shared view without having to track a listener ID manually.
     * @param type Kind of event or operation.
     * @param handler Callback to register for the requested operation.
     * @param phase Phase.
     * @return Subscription token controlling the callback lifetime.
     */
    [[nodiscard]] Subscription
    Subscribe(std::string type, EventHandler handler, EventPhase phase = EventPhase::TARGET);

    /**
     * @brief Check whether an event would reach a listener on its current propagation path.
     * @param type Case-sensitive event name.
     * @return True when the target or an ancestor subscribes to the event.
     */
    [[nodiscard]] bool HasEventSubscriber(std::string_view type) const noexcept;

    /**
     * @brief Dispatch an application or control event through the current tree.
     * @param type Case-sensitive event name.
     * @param value Owned optional payload.
     * @return True if no receiver prevented the default action.
     */
    bool EmitEvent(std::string_view type, ViewEvent::Value value = {});

    /**
     * @brief Borrow UTF-8 until a listener needs an owned snapshot. Rvalue strings are moved as
     * before.
     * @param type Kind of event or operation.
     * @param text Text supplied by the caller.
     * @return True if the operation succeeds.
     */
    template <class Text>
        requires(
            std::is_convertible_v<Text, std::string_view> &&
            !std::is_same_v<std::remove_cv_t<Text>, std::string> &&
            !std::is_same_v<std::remove_cvref_t<Text>, std::nullptr_t>)
    bool EmitEvent(std::string_view type, Text&& text) {
        if constexpr (std::is_pointer_v<std::remove_reference_t<Text>>) {
            if (!text) {
                return false;
            }
        }
        return EmitSemanticEvent(type, nullptr, std::string_view(text));
    }

    /**
     * @brief Opt this element into native file drops. Disabled by default.
     * @param accepts True to make it eligible for file-drop events.
     */
    void SetAcceptsFileDrop(bool accepts) noexcept {
        accepts_file_drop_ = accepts;
    }

    /**
     * @brief Read the explicit file-drop setting.
     * @return True when this element can be selected as a file destination.
     */
    [[nodiscard]] bool AcceptsFileDrop() const noexcept {
        return accepts_file_drop_;
    }

    /**
     * @brief Request native keyboard focus through the hosted root.
     * @return True if this visible view can receive focus.
     */
    bool RequestFocus();

    /**
     * @brief Render this view and its descendants into a borrowed Skia canvas.
     * @param canvas Canvas in the parent's layout coordinate space.
     */
    void Paint(SkCanvas& canvas);

protected:

    /**
     * @brief Read an override for controls that paint their own fill.
     * @return The current state background, or no value to use the control's default.
     */
    [[nodiscard]] std::optional<SkColor> GetStateBackground() const noexcept;

    /**
     * @brief Preserve theme decoration when a control temporarily paints only its content.
     * @param enabled Content only to apply.
     */
    void SetContentOnly(bool enabled) {
        if (content_only_ == enabled) {
            return;
        }
        content_only_ = enabled;
        InvalidateAppearance();
    }

    /**
     * @brief Check whether the element is content only.
     * @return True when the element is content only.
     */
    [[nodiscard]] bool IsContentOnly() const noexcept {
        return content_only_;
    }

    /**
     * @brief Raised controls animate the same interaction weights as borderless controls,
     * even when the application did not supply a pressed colour or border.
     * @param enabled Relief to apply.
     */
    void SetRelief(bool enabled) {
        if (relief_ == enabled) {
            return;
        }
        relief_ = enabled;
        InvalidateAppearance();
    }

    /**
     * @brief Determine whether the element has relief.
     * @return True if the current style draws relief.
     */
    [[nodiscard]] bool HasRelief() const noexcept {
        return relief_;
    }

    /**
     * @brief A selector that becomes focusable only after a click retains the mouse modality.
     * @return True if the operation succeeds.
     */
    bool RequestPointerFocus();

    /**
     * @brief Determine whether the element has pointer focus.
     * @return True when the element has pointer focus.
     */
    [[nodiscard]] bool HasPointerFocus() const noexcept {
        return pointer_focus_ && !state_preview_;
    }

    /**
     * @brief Continuous contribution of an interaction state to custom control artwork.
     * @param state State to apply.
     * @return The current state weight.
     */
    [[nodiscard]] float GetStateWeight(ElementState state) const noexcept;

    /**
     * @brief Sample the active fill transition for the current frame.
     * @param state State to apply.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] virtual std::optional<SkColor> ResolveTransitionFill(
        ElementStates state) const noexcept;

    /**
     * @brief Create a Yoga-backed view as a leaf or container.
     * @param measure True to register intrinsic measurement. Containers pass false.
     */
    explicit Element(bool measure);

    /**
     * @brief Create an element with a known need for automatic frame callbacks.
     * @param measure True when Yoga should ask the element for intrinsic sizes.
     * @param automaticFrame True when the component's OnFrame hook needs native frames.
     */
    Element(bool measure, bool automaticFrame);

    /**
     * @brief Flag any private retained content when the application requests a redraw.
     */
    virtual void OnContentInvalidated() noexcept {
    }

    /**
     * @brief Schedule a frame for UI layout or styling without changing retained content.
     */
    void InvalidateAppearance() noexcept;

    /**
     * @brief Request a paint for a known change within the element's clipped content.
     * @param damage Conservative changed rectangle in element-local logical pixels.
     */
    void InvalidatePaint(const SkRect& damage) noexcept;

    /**
     * @brief Invalidate this view and enclosing raster caches during an existing frame.
     */
    void MarkPaintDirty() noexcept;

    /**
     * @brief Mark a local paint change while a frame is already in progress.
     * @param damage Conservative changed rectangle in element-local logical pixels.
     */
    void MarkPaintDirty(const SkRect& damage) noexcept;

    /**
     * @brief Request a future paint while advancing a time-dependent view.
     * @param due Earliest monotonic time for the update. Reissue on each frame as needed.
     */
    void InvalidateAt(Window::Clock::time_point due) noexcept;

    /**
     * @brief Check whether this view is the keyboard recipient of the active native window.
     * @return True while this hosted view can receive keyboard input.
     */
    [[nodiscard]] bool HasActiveKeyboardFocus() const noexcept;

    /**
     * @brief Check activation of the native window containing this element.
     * @return True when the window can receive keyboard input, or when drawing detached content.
     */
    [[nodiscard]] bool HasActiveWindow() const noexcept;

    /**
     * @brief Read system styling preferences from the host window.
     * @return Current system appearance, or the default for a detached tree.
     */
    [[nodiscard]] WindowAppearance GetWindowAppearance() const noexcept;

    /**
     * @brief Resolve the layout transform including the live window pixel ratio.
     * @return Local-to-physical transform, or the local transform when detached.
     */
    [[nodiscard]] SkMatrix GetLocalToDeviceTransform() const noexcept;

    /**
     * @brief Physical pixels per logical layout unit, independent of paint transforms.
     * @return The current layout scale.
     */
    [[nodiscard]] SkSize GetLayoutScale() const noexcept;

    /**
     * @brief Borrow the application during a hosted interaction.
     * @return Live UI-thread scheduler, or null for a detached or in-memory tree.
     */
    [[nodiscard]] Application* GetApplication() const noexcept;

    /**
     * @brief Check whether the hosting window can advance motion on native display ticks.
     * @return True when a display clock is available for this view.
     */
    [[nodiscard]] bool HasDisplayClock() const noexcept;

    /**
     * @brief Resolve writing direction from this view and its enclosing layout.
     * @return Yoga's left-to-right or right-to-left direction.
     */
    [[nodiscard]] YGDirection GetWritingDirection() const noexcept;

    /**
     * @brief Invalidate the Yoga measurement cache and request a repaint.
     */
    void InvalidateMeasurement() noexcept;

    /**
     * @brief Both axes are explicit point lengths and the current layout is settled.
     * @return True when the element has fixed layout size.
     */
    [[nodiscard]] bool HasFixedLayoutSize() const noexcept;

    /**
     * @brief Check whether reusing a subtree would move in-flight input to different content.
     * @param subtree Root of the reusable content.
     * @return True while the subtree contains focus, pointer capture or an active pointer target.
     */
    [[nodiscard]] bool ContainsInputTarget(const Element& subtree) const noexcept;

    /**
     * @brief Read the uniform radius configured for the surface.
     * @return Logical radius, or zero when the corners have independent radii.
     */
    [[nodiscard]] float GetCornerRadius() const noexcept;

    /**
     * @brief Resolve the same fitted outline used for drawing, clipping and hit testing.
     * @param bounds Local rectangle to round.
     * @return Skia outline with radii fitted to the available size.
     */
    [[nodiscard]] SkRRect GetPaintOutline(const SkRect& bounds) const noexcept;

    /**
     * @brief Query a view-local pointer position against its current clip.
     * @param point Logical position relative to this view's origin.
     * @return True when the pointer lies within the view's content clip.
     */
    [[nodiscard]] bool ContainsLocalPoint(SkPoint point) const noexcept;

    /**
     * @brief Resolve this view's content box after Yoga padding and borders.
     * @return Rectangle in element-local logical pixels after layout.
     */
    [[nodiscard]] SkRect GetContentBounds() const noexcept;

    /**
     * @brief Content box before pixel alignment, for position-independent text layout.
     * @return The current layout content bounds.
     */
    [[nodiscard]] SkRect GetLayoutContentBounds() const noexcept;

    /**
     * @brief Check whether a configured gradient paints the base surface.
     * @return True if the gradient is enabled.
     */
    [[nodiscard]] bool HasBackgroundGradient() const noexcept;

    /**
     * @brief Resolve one border for the current appearance and interaction state.
     * @return Configured border or the control's own state-dependent style.
     */
    [[nodiscard]] virtual Detail::PaintBorderStyle GetPaintBorder() const noexcept;

    /**
     * @brief Describe the underlying solid fill used as an implicit transition endpoint.
     * @return Base solid color, or empty when the fill cannot be interpolated as a solid.
     */
    [[nodiscard]] virtual std::optional<SkColor> GetBaseTransitionFill() const noexcept;

    /**
     * @brief Return the natural dimensions of a measured component.
     * @return Intrinsic content dimensions in logical pixels.
     */
    [[nodiscard]] virtual SkSize MeasureContent() const;

    /**
     * @brief Measure intrinsic content using Yoga's available width when one is supplied.
     * @param width Optional logical width excluding the view's padding and border.
     * @return Intrinsic dimensions for this constraint.
     */
    [[nodiscard]] virtual SkSize MeasureContentForWidth(std::optional<float> width) const;

    /**
     * @brief Paint component content in logical pixels.
     * @param canvas Borrowed canvas with a local origin and bounds clip.
     * @param bounds Element-local rectangle with a top-left origin of zero.
     */
    virtual void OnDraw(SkCanvas& canvas, const SkRect& bounds);

    /**
     * @brief React after descendants have run their layout callbacks.
     */
    virtual void OnLayout();

    /**
     * @brief Handle component-specific input.
     * @param event Input in this view's coordinates.
     * @return True if handled.
     */
    virtual bool OnPointer(const PointerEvent& event);

    /**
     * @brief Open this element's default context menu after DOM event dispatch.
     * @param position Pointer location in element-local logical pixels.
     * @return True if the element handled the menu request.
     */
    virtual bool OnContextMenu(SkPoint position);

    /**
     * @brief Send an editor command through the focused host, including clipboard mediation.
     * @param command Portable editing command.
     * @return True when this element was focused and consumed the command.
     */
    bool DispatchFocusedTextCommand(TextCommand command);

    /**
     * @brief Supply a read-only selection for clipboard copy without opening an IME session.
     * @return Selected UTF-16 text, empty text for no selection, or no value for other elements.
     */
    [[nodiscard]] virtual std::optional<std::u16string> ReadOnlyClipboardSelection() const;

    /**
     * @brief Allow a purely structural overlay to pass empty areas through to lower siblings.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] virtual bool HitTestSelf() const noexcept {
        return true;
    }

    /**
     * @brief Hover callbacks run once per boundary crossing, including for descendant hits.
     */
    virtual void OnPointerEnter() noexcept {
    }

    /**
     * @brief Notify a component after hover moves to another pointer path.
     */
    virtual void OnPointerLeave() noexcept {
    }

    /**
     * @brief Discard sampled touchpad velocity and queued scroll motion without dispatching input.
     * @details Only clear gesture state. The parent may be changing the tree during cancellation.
     */
    virtual void OnScrollCancelled() noexcept;

    /**
     * @brief Indicate whether the component participates in keyboard focus navigation.
     * @return True for a focusable component.
     */
    [[nodiscard]] virtual bool AcceptsFocus() const noexcept;

    /**
     * @brief Resolve focus requests made by code or restored after a popup.
     * @return This view when focusable, or a borrowed internal focus target.
     */
    [[nodiscard]] virtual Element* GetProgrammaticFocusTarget() noexcept;

    /**
     * @brief Choose the focus target for a press on this view or its passive content.
     * @return This view, a borrowed descendant, or null to let an ancestor choose.
     */
    [[nodiscard]] virtual Element* GetPointerFocusTarget() noexcept;

    /**
     * @brief Query a control's default mouse cursor in the absence of an explicit style.
     * @return Preferred cursor, or AUTO to continue inheriting.
     */
    [[nodiscard]] virtual CursorKind GetDefaultCursorKind() const noexcept;

    /**
     * @brief Resolve a default cursor over a component region or during pointer capture.
     * @param position Pointer in element-local logical coordinates.
     * @param captured True when querying for a captured gesture before normal hover.
     * @return Preferred cursor, or AUTO to fall back to the normal hover path.
     * @see GetDefaultCursorKind An element with region-aware hover must supply a base cursor.
     */
    [[nodiscard]] virtual CursorKind GetDefaultCursorKindAt(SkPoint position, bool captured)
        const noexcept;

    /**
     * @brief Notice a hosted keyboard focus transition.
     * @param focused True when focused.
     */
    virtual void OnFocusChanged(bool focused);

    /**
     * @brief Handle a native or programmatic edit command.
     * @param event Portable editing input.
     * @return True when the control consumed it.
     */
    virtual bool OnTextInput(const TextInputEvent& event);

    /**
     * @brief Handle a physical key before the toolkit applies editing commands.
     * @param event Native key identity.
     * @return True if consumed.
     */
    virtual bool OnKeyInput(const KeyEvent& event) {
        static_cast<void>(event);
        return false;
    }

    /**
     * @brief Let a focused editor handle Tab as text input.
     * @return True when Tab belongs to this view instead of focus traversal.
     */
    [[nodiscard]] virtual bool AcceptsTabInput() const noexcept {
        return false;
    }

    /**
     * @brief Discard temporary native composition while retaining committed text and selection.
     */
    virtual void CancelTextComposition() noexcept;

    /**
     * @brief Identify the element's native accessibility role without copying its content.
     * @return NONE for a layout-only or decorative element.
     */
    [[nodiscard]] virtual AccessibilityRole GetAccessibilityRole() const noexcept;

    /**
     * @brief Supply default accessible name and value when the native adapter queries them.
     * @param node Live node whose geometry and interaction state are already resolved.
     */
    virtual void DescribeAccessibility(AccessibilityNode& node) const;

    /**
     * @brief Apply a validated normalized value through the regular control event path.
     * @return True if the change to accessible range value was accepted.
     */
    virtual bool SetAccessibleRangeValue(double) {
        return false;
    }

    /**
     * @brief Open or dismiss a choice list through its ordinary popup lifecycle.
     * @return True if the change to accessible expanded was accepted.
     */
    virtual bool SetAccessibleExpanded(bool) {
        return false;
    }

    /**
     * @brief Determine whether the element has accessibility label.
     * @return True when the element has accessibility label.
     */
    [[nodiscard]] bool HasAccessibilityLabel() const noexcept {
        return accessibility_label_ != nullptr;
    }

    /**
     * @brief Media with no explicit description remains decorative.
     * @return Role offered to assistive technology for this image.
     */
    [[nodiscard]] AccessibilityRole AccessibleImageRole() const noexcept {
        return accessibility_label_ ? AccessibilityRole::IMAGE : AccessibilityRole::NONE;
    }

    /**
     * @brief Read a public editable UTF-16 span without describing the entire control.
     * @param first First UTF-16 code unit to read.
     * @param count UTF-16 length of the span.
     * @return Owned text, or no value for non-editors or invalid ranges.
     */
    [[nodiscard]] virtual std::optional<std::u16string> ReadAccessibilityText(
        std::size_t first,
        std::size_t count) const {
        static_cast<void>(first);
        static_cast<void>(count);
        return {};
    }

    /**
     * @brief Locate the visible part of a committed UTF-16 range.
     * @param first First UTF-16 code unit in the range.
     * @param count Length in UTF-16 code units, or zero for an insertion point.
     * @return Element-local bounds, or no value when the range cannot be located.
     */
    [[nodiscard]] virtual std::optional<SkRect> ReadAccessibilityTextBounds(
        std::size_t first,
        std::size_t count) const {
        static_cast<void>(first);
        static_cast<void>(count);
        return {};
    }

    /**
     * @brief Resolve a public editor's wrapped line and committed text range.
     * @param query Whether to resolve a line number or a UTF-16 offset.
     * @param position Zero-based value for the requested query.
     * @return Line information, or no value for unsupported or invalid queries.
     */
    [[nodiscard]] virtual std::optional<AccessibilityTextLine> ReadAccessibilityTextLine(
        AccessibilityTextLineQuery query,
        std::size_t                position) const {
        static_cast<void>(query);
        static_cast<void>(position);
        return {};
    }

    /**
     * @brief Move the selection of a public editor without changing its text.
     * @param first Selection start in UTF-16 code units.
     * @param count Selection length in UTF-16 code units.
     * @return True when the control accepted the action.
     */
    virtual bool SetAccessibilityTextSelection(std::size_t first, std::size_t count) {
        static_cast<void>(first);
        static_cast<void>(count);
        return false;
    }

    /**
     * @brief Mark semantic data dirty when this branch belongs to the exposed tree.
     */
    void InvalidateAccessibilityTree() noexcept;

    /**
     * @brief Read one logical row from a semantic container without realizing a view.
     * @param row Identity supplied by the list descriptor.
     * @return Semantic row in container-local coordinates, or empty for an expired handle.
     */
    [[nodiscard]] virtual std::optional<AccessibilityNode> DescribeAccessibilityRow(
        AccessibilityRowId row) const {
        static_cast<void>(row);
        return {};
    }

    /**
     * @brief Identify a logical row at a point without describing its contents.
     * @param point Position in the semantic container's coordinate space.
     * @return Logical row handle, or no value outside the row area.
     */
    [[nodiscard]] virtual std::optional<AccessibilityRowId> HitTestAccessibilityRow(
        SkPoint point) const noexcept {
        static_cast<void>(point);
        return {};
    }

    /**
     * @brief Perform a semantic action on a logical row.
     * @param row Identity supplied by the list descriptor.
     * @param action Requested action.
     * @return True when the live model accepts the action.
     */
    virtual bool PerformAccessibilityRowAction(AccessibilityRowId row, AccessibilityAction action) {
        static_cast<void>(row);
        static_cast<void>(action);
        return false;
    }

    /**
     * @brief Whether descendants have stable semantic identities suitable for native exposure.
     * @return False for containers that require a separate model-backed accessibility provider.
     */
    [[nodiscard]] virtual bool ExposesAccessibleDescendants() const noexcept;

    /**
     * @brief Return editor context in view-local coordinates.
     * @return Disabled context for non-editor views.
     */
    [[nodiscard]] virtual TextInputState GetTextInputState() const;

    /**
     * @brief Request the parts of the editor context needed for a particular operation.
     * @param query Requested text and candidate geometry.
     * @return Context or a disabled snapshot.
     */
    [[nodiscard]] virtual TextInputState QueryTextInputState(TextInputQuery query) const;

    /**
     * @brief Advance time-dependent content before a frame.
     * @param timestamp Monotonic time on the UI thread.
     * @return True to request a further native VSync tick.
     */
    virtual bool OnFrame(Window::Clock::time_point timestamp);

    /**
     * @brief Retire custom animation clocks without stopping unrelated input or media processing.
     */
    virtual void OnAnimationsStopped() noexcept {
    }

    /**
     * @brief Check whether the element can start animation.
     * @return True when the element can start animation.
     */
    [[nodiscard]] bool CanStartAnimation() const noexcept;

    /**
     * @brief Include this component in frame preparation only while it has work to do.
     * @param enabled True to call OnFrame on the next native paint.
     */
    void SetFrameUpdatesEnabled(bool enabled) noexcept;

    /**
     * @brief Apply a content translation shared by paint and hit testing.
     * @param child Direct child whose content transform is requested.
     * @return Additional logical translation for the child.
     */
    [[nodiscard]] virtual SkPoint GetChildOffset(const Element& child) const noexcept;

private:

    friend class ElementGroup;
    friend class ViewFactory;

    /**
     * @brief Opt-in flag for receiving file paths from the native window.
     */
    bool accepts_file_drop_ = false;
    friend class ElementHost;
    friend class WebView;
    friend class Popup;
    friend class ThemeSession;
    friend class Timeline;
    friend class AnimationBuilder;
    friend class AnimationHandle;
    /**
     * @brief Allow the animation factory to connect the track to its target and handle.
     * @param target Element that owns the active track.
     * @param values Property endpoints for this animation.
     * @param options Timing, easing and repetition settings.
     * @param complete Optional callback invoked on successful completion.
     * @return Handle for observing or controlling the track.
     */
    friend AnimationHandle Animate(
        Element&                      target,
        const AnimationValues&        values,
        const AnimationOptions&       options,
        std::function<void(Element&)> complete);

    /**
     * @brief Register a track with an optional empty span at the start of its logical time.
     * @param options Playback settings.
     * @param step Native frame callback applying progress.
     * @param complete Optional terminal callback.
     * @param firstSample Earliest logical position to sample automatically, within one traversal.
     * @return Registry identity or zero for an invalid track.
     */
    AnimationId RegisterAnimation(
        const AnimationOptions&       options,
        AnimationStep                 step,
        std::function<void(Element&)> complete,
        std::chrono::milliseconds     firstSample);

    /**
     * @brief Sample a registered track at an explicit position and preserve pause state.
     * @param id Track identity returned by registration.
     * @param position Logical position in milliseconds.
     * @return True when the track accepted and applied the requested position.
     */
    bool SeekAnimation(AnimationId id, std::chrono::duration<double, std::milli> position);

    /**
     * @brief Read the duration of a live finite track.
     * @param id Registered animation identity.
     * @return Duration excluding the initial delay, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::chrono::milliseconds> GetAnimationDuration(
        AnimationId id) const noexcept;

    /**
     * @brief Resolve optional state properties, falling back to the normal state.
     * @tparam Value Type of the paint property.
     * @param field Optional property to resolve.
     * @param state Interaction state to read.
     * @param states States.
     * @return Current state value, then normal value, or no override.
     */
    template <typename Value>
    [[nodiscard]] const std::optional<Value>& GetStateValue(
        std::optional<Value> ElementStateStyle::* field,
        ElementStates                             states) const noexcept {
        if (state_styles_) {
            /*
             * Resolve each property independently. A focused outline can coexist
             * with a hover fill, while validation keeps its error outline.
             */
            constexpr ElementState order[]{
                ElementState::DISABLED,
                ElementState::ERROR_STATE,
                ElementState::LOADING,
                ElementState::PRESSED,
                ElementState::FOCUS,
                ElementState::HOVER,
                ElementState::CHECKED,
                ElementState::SELECTED,
                ElementState::READ_ONLY};
            for (auto state : order) {
                if (!states.Has(state)) {
                    continue;
                }
                const auto& value = (*state_styles_)[static_cast<std::size_t>(state)].*field;
                if (value) {
                    return value;
                }
            }
            return state_styles_->basic_.front().*field;
        }
        static constexpr std::optional<Value> absent;
        return absent;
    }

    /**
     * @brief Resolve a state override and use the most recent animated sample when present.
     * @tparam Value Type of the paint property.
     * @param field Field in the state style.
     * @return Sampled or resolved override, if one applies to that property.
     */
    template <typename Value>
    [[nodiscard]] std::optional<Value> GetPaintStateValue(
        std::optional<Value> ElementStateStyle::* field) const noexcept {
        /*
         * Transitions only sample installed state styles.
         */
        if (!state_styles_) {
            return {};
        }
        if (const auto* sample = GetStateTransitionSample(); sample && sample->*field) {
            return sample->*field;
        }
        return GetStateValue(field, GetStates());
    }

    /**
     * @brief Read the active transition sample without exposing its timing state.
     * @return Borrowed sample, or null when the state is settled.
     */
    [[nodiscard]] const ElementStateStyle* GetStateTransitionSample() const noexcept;

    /**
     * @brief Resolve an animated color while limiting the focus palette to an active window.
     * @param field The background or border field to resolve.
     * @return Current paint override or empty to use the control's normal drawing.
     */
    [[nodiscard]] std::optional<SkColor> GetPaintStateColor(
        std::optional<SkColor> ElementStateStyle::* field) const noexcept;

    /**
     * @brief Reconcile style changes when an input state flag changes.
     * @param previous Interaction state before updating the flag.
     */
    void UpdateStateTransition(ElementStates previous) noexcept;

    /**
     * @brief Stop interpolating and release the associated frame source.
     */
    void StopStateTransition() noexcept;

    /**
     * @brief Redraw the enclosing composite while retaining tiles in this element.
     */
    void InvalidateCompositeOpacity() noexcept;

    /**
     * @brief Sample this transition for the current frame.
     * @param timestamp Monotonic frame time.
     * @param paced True while a native display clock continues driving frames.
     * @return True if the transition needs another frame.
     */
    bool AdvanceStateTransition(Window::Clock::time_point timestamp, bool paced) noexcept;

    /**
     * @brief Update pointer hover and reconcile the element's interaction style.
     * @param hovered True when this element lies on the pointer path.
     */
    void SetHovered(bool hovered) noexcept;

    /**
     * @brief Update pressed feedback for the active pointer gesture.
     * @param pressed Pressed for pointer pressed.
     */
    void SetPointerPressed(bool pressed) noexcept;

    /**
     * @brief Update logical focus styling before running focus callbacks.
     * @param focused True for the active focus target.
     */
    void SetInteractionFocused(bool focused) noexcept;

    /**
     * @brief Record whether the last focus change came from pointer input.
     * @param pointer Whether focus was requested by a pointer.
     */
    void SetPointerFocus(bool pointer) noexcept;

    /**
     * @brief Read the raw matrix used when no interaction style overrides it.
     * @return Borrowed base transform, or Skia's shared identity matrix.
     */
    [[nodiscard]] const SkMatrix& GetBaseTransform() const noexcept;

    /**
     * @brief Snapshot the animated properties before changing playback.
     * @param values Values.
     * @return Snapshot of the current presentation values.
     */
    [[nodiscard]] Detail::AnimationPose CaptureAnimationPose(
        const AnimationValues& values) const noexcept;

    /**
     * @brief Resolve the sampled or steady-state matrix for rendering and hit testing.
     * @param state Interaction state whose steady value is used outside an animation.
     * @return Borrowed effective matrix before the configured origin is applied.
     */
    [[nodiscard]] const SkMatrix& GetVisualTransform(ElementStates state) const noexcept;

    /**
     * @brief Redraw state changes and invalidate spatial hit testing if the transform changed.
     * @param previous Effective matrix before the update.
     */
    void InvalidateStateStyle(const SkMatrix& previous) noexcept;

    /**
     * @brief Refresh inherited interaction state and invalidate changed descendant paints.
     * @param parentEnabled Effective input state of the parent.
     */
    void RefreshEnabled(bool parentEnabled) noexcept;

    /**
     * @brief Combine focusability with the view's effective input state.
     * @return True when this element may become the keyboard target.
     */
    [[nodiscard]] bool CanReceiveFocus() const noexcept;

    /**
     * @brief Parse a state-qualified XML property.
     * @param name Complete attribute name.
     * @param value Declarative value.
     * @return Whether it was applied, or no value for an unrelated attribute.
     */
    std::optional<bool> SetStateAttribute(std::string_view name, std::string_view value);

    /**
     * @brief Owned sequence of children used by Yoga or a stacking snapshot.
     */
    using Children = std::vector<std::shared_ptr<Element>>;

    /**
     * @brief Minimum sibling count for which a bounds index can replace a linear scan.
     */
    static constexpr std::size_t spatial_index_min_children_ = 256;

    /**
     * @brief Subscription owned by a view.
     */
    struct Listener {
        /**
         * @brief Identifier used for tree-local document queries.
         */
        ListenerId id_;

        /**
         * @brief Phase for this subscription.
         */
        EventPhase phase_;

        /**
         * @brief Callback retained across mutation during dispatch.
         */
        std::shared_ptr<EventHandler> handler_;
    };

    /**
     * @brief Invoke listeners on this view in registration order.
     * @param event Borrowed event being dispatched.
     * @param phase Matching listener registration phase.
     */
    void Notify(ViewEvent& event, EventPhase phase);

    /**
     * @brief Invoke the listeners registered on the event target.
     * @param event Input or control event being dispatched.
     */
    void NotifyTarget(ViewEvent& event);

    /**
     * @brief Dispatch a control action with the associated value and text.
     * @param type Kind of event or operation.
     * @param value New property value.
     * @param text Text supplied by the caller.
     * @return True if the operation succeeds.
     */
    bool EmitSemanticEvent(std::string_view type, ViewEvent::Value* value, std::string_view text);

    /**
     * @brief Determine whether the element has ancestor subscriber.
     * @param type Kind of event or operation.
     * @return True when the element has ancestor subscriber.
     */
    [[nodiscard]] bool HasAncestorSubscriber(std::string_view type) const noexcept;

    /**
     * @brief Constrain the natural leaf size to Yoga's measurement contract.
     * @param node Measured Yoga leaf.
     * @param width Available logical width.
     * @param widthMode Width constraint mode.
     * @param height Available logical height.
     * @param heightMode Height constraint mode.
     * @return Constrained logical content size.
     */
    static YGSize Measure(
        YGNodeConstRef node,
        float          width,
        YGMeasureMode  widthMode,
        float          height,
        YGMeasureMode  heightMode);

    /**
     * @brief Borrow the child sequence until the next structural edit.
     * @return Current child sequence, empty for a leaf.
     */
    [[nodiscard]] std::span<const std::shared_ptr<Element>> ReadChildren() const noexcept;

    /**
     * @brief Read the live layout subset or the full ownership list.
     * @return Retained layout order, or null for a leaf.
     */
    [[nodiscard]] std::shared_ptr<const Children> ReadLayoutChildren() const noexcept;

    /**
     * @brief Clear cached geometry for a subtree leaving the active layout.
     */
    void ClearLayoutBounds() noexcept;

    /**
     * @brief Capture bottom-to-top sibling order, preserving insertion order for ties.
     * @return Shared snapshot retained for a paint or hit-test traversal.
     */
    [[nodiscard]] std::shared_ptr<const Children> ReadStackedChildren() const;

    /**
     * @brief Drop the derived sibling order and any spatial index built from it.
     */
    void InvalidateChildStacking() noexcept;

    /**
     * @brief Get writable children, preserving any sequence held by an active traversal.
     * @return Exclusive current child sequence.
     */
    Children& EditChildren();

    /**
     * @brief Combine application visibility with the container's active-child state.
     * @return True when the view participates in layout, drawing and input.
     */
    [[nodiscard]] bool IsPresented() const noexcept;

    /**
     * @brief Change container-controlled presentation without changing the visible attribute.
     * @param presented True when the parent presents this child.
     */
    void SetPresented(bool presented) noexcept;

    /**
     * @brief Synchronize Yoga and invalidate the drawable after a visibility change.
     */
    void UpdateVisibility() noexcept;

    /**
     * @brief Clip and draw a subtree at its bounds plus the parent's content translation.
     * @param canvas Borrowed canvas in parent coordinates.
     * @param offset Additional child translation, in logical pixels.
     * @param parentClip Optional conservative clip in parent coordinates.
     */
    void PaintAt(SkCanvas& canvas, SkPoint offset, const SkRect* parentClip = nullptr);

    /**
     * @brief Paint the configured outline stack above the content.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param bounds Rectangle delimiting the operation.
     */
    void PaintOutlineStrokes(SkCanvas& canvas, const SkRect& bounds);

    /**
     * @brief Determine whether to apply a nonidentity transform beyond the Yoga position.
     * @return True when the element has an active matrix.
     */
    [[nodiscard]] bool HasTransform() const noexcept;

    /**
     * @brief Compute the matrix mapping element-local coordinates to parent coordinates.
     * @param offset Extra translation supplied by the parent, such as scrolling.
     * @return Layout translation followed by the element's pivoted transform.
     */
    [[nodiscard]] SkMatrix GetParentTransform(SkPoint offset = {}) const noexcept;

    /**
     * @brief Compose an explicit matrix using this element's resolved origin and layout box.
     * @param matrix Local transform before its origin is applied.
     * @param offset Extra translation supplied by the parent.
     * @return Matrix mapping local pixels into the parent coordinate space.
     */
    [[nodiscard]] SkMatrix GetParentTransform(const SkMatrix& matrix, SkPoint offset)
        const noexcept;

    /**
     * @brief Compute the visible local box's conservative extent in parent coordinates.
     * @param offset Extra translation supplied by the parent.
     * @return Axis-aligned enclosure of the transformed Yoga box.
     */
    [[nodiscard]] SkRect GetTransformedBounds(SkPoint offset = {}) const noexcept;

    /**
     * @brief Damage both the old and new transformed area in the parent's tiles.
     * @param oldBounds Previous transformed bounds before the parent's scroll translation.
     */
    void InvalidateTransform(const SkRect& oldBounds) noexcept;

    /**
     * @brief Retire the previous transform's geometry when the effective matrix has changed.
     * @param previous Effective matrix before the change.
     */
    void InvalidateTransformChange(const SkMatrix& previous) noexcept;

    /**
     * @brief Check whether this element paints a single rectangular fill without custom content.
     * @return True when the leaf can draw its fill and opacity without a separate layer.
     */
    [[nodiscard]] bool IsPlainFill() const noexcept;

    /**
     * @brief Draw the visible portions of this view's enabled tile cache.
     * @param canvas Borrowed destination in local coordinates.
     * @param bounds Logical drawing bounds.
     * @return True if the tile cache painted the subtree.
     */
    [[nodiscard]] bool PaintTiles(SkCanvas& canvas, const SkRect& bounds);

    /**
     * @brief Paint this view's clipped content in its local coordinate space.
     * @param canvas Borrowed view-local destination.
     * @param local Content bounds in logical pixels.
     * @param tiles Physical tile areas expressed in logical pixels for a localized recording.
     * @pre The caller owns a canvas save scope or is recording a standalone picture.
     */
    void PaintContents(SkCanvas& canvas, const SkRect& local, std::span<const SkRect> tiles = {});

    /**
     * @brief Draw a snapshot of children in stacking order, batching eligible GPU fills.
     * @param canvas Borrowed parent-local destination.
     * @param children Tree order captured before custom drawing.
     */
    void PaintChildren(SkCanvas& canvas, std::span<const std::shared_ptr<Element>> children);

    /**
     * @brief Draw only the children that may contribute to a clipped tile recording.
     * @param canvas Parent-local recording canvas.
     * @param children Snapshot in stacking order.
     * @param tiles Visible missing tile bounds in logical pixels.
     * @return True when the spatial index painted the clipped region.
     */
    [[nodiscard]] bool
    PaintClippedChildren(SkCanvas& canvas, const Children& children, std::span<const SkRect> tiles);

    /**
     * @brief Resolve a shared index for the current sibling order of a fixed-position group.
     * @param children Siblings in bottom-to-top paint order.
     * @return Borrowed index, or null for unsupported groups or a stale snapshot.
     */
    [[nodiscard]] const Detail::ChildSpatialIndex* ReadChildSpatialIndex(
        std::span<const std::shared_ptr<Element>> children);

    /**
     * @brief Collect potential child hits in front-to-back order.
     * @param children Siblings in paint order.
     * @param position Element-local logical point.
     * @param end Exclusive end of the siblings still to check.
     * @param candidates Empty output receiving indices of potential hits.
     * @return True when the spatial query can replace the remaining linear scan.
     */
    [[nodiscard]] bool FindChildHitCandidates(
        std::span<const std::shared_ptr<Element>> children,
        SkPoint                                   position,
        std::size_t                               end,
        std::vector<int>&                         candidates);

    /**
     * @brief Discard the index and reset the estimate of how often it will be queried.
     */
    void InvalidateChildSpatialIndex() noexcept;

    /**
     * @brief Discard the parent's spatial index after this child's footprint changes.
     */
    void InvalidateParentSpatialIndex() noexcept;

    /**
     * @brief Record a changed region in each enclosing cache.
     * @param damage Region in this element's logical coordinates.
     * @return Borrowed root that can schedule a frame.
     */
    Element* MarkClippedPaintDirty(const SkRect& damage) noexcept;

    /**
     * @brief Parse a common paint attribute before considering layout or component properties.
     * @param name Attribute identifier.
     * @param value Declarative value to parse.
     * @return True or false for an applicable attribute, or no value when unknown.
     */
    [[nodiscard]] std::optional<bool> SetDecorationAttribute(
        std::string_view name,
        std::string_view value);

    /**
     * @brief Create optional style storage for views that use borders or gradients.
     * @return Owned paint data.
     */
    Detail::ViewDecoration& EnsureDecoration();

    /**
     * @brief Update the stroke and its layout-independent unit.
     * @param width Border width in the selected unit.
     * @param color sRGB stroke color.
     * @param physical True when width is measured in device pixels.
     * @return True if the width is finite and nonnegative.
     */
    bool SetBorderWidth(float width, SkColor color, bool physical);

    /**
     * @brief Paint the base fill before the view's content and children.
     * @param canvas Borrowed canvas with the view-local clip already applied.
     * @param bounds Local view rectangle.
     */
    void PaintBackground(SkCanvas& canvas, const SkRect& bounds);

    /**
     * @brief Paint an opaque field surface and its border using one outer coverage mask.
     * @param canvas Borrowed view-local canvas.
     * @param bounds Local view rectangle.
     * @param border Single resolved border.
     * @return True when the background and outline were both drawn.
     */
    bool PaintFramedBackground(
        SkCanvas&                       canvas,
        const SkRect&                   bounds,
        const Detail::PaintBorderStyle& border) const;

    /**
     * @brief Paint an inset outline above view content.
     * @param canvas Borrowed view-local canvas.
     * @param bounds Local view rectangle.
     * @param border Single resolved border.
     */
    void PaintBorder(SkCanvas& canvas, const SkRect& bounds, const Detail::PaintBorderStyle& border)
        const;

    /**
     * @brief Check whether a shadow or stroke may be visible even when the view itself is culled.
     * @param canvas Borrowed canvas with the parent clip.
     * @param bounds Element bounds in parent coordinates, including any scroll offset.
     * @return True when the shadow may intersect the current clip.
     */
    [[nodiscard]] bool CanPaintOutside(SkCanvas& canvas, const SkRect& bounds) const;

    /**
     * @brief Compute conservative coverage of outer shadows in the supplied coordinate space.
     * @param bounds Outline bounds before expanding or offsetting the shadow.
     * @return Combined shadow bounds, or an empty rectangle for inset-only or unset shadows.
     */
    [[nodiscard]] SkRect GetOuterPaintBounds(const SkRect& bounds) const noexcept;

    /**
     * @brief Check whether corner rounding changes the rectangular outline.
     * @return True for uniform or independent rounded corners.
     */
    [[nodiscard]] bool HasRoundedOutline() const noexcept;

    /**
     * @brief Draw a configured shadow behind the view and outside its rounded outline.
     * @param canvas Element-local canvas before applying the view's own clip.
     * @param bounds Local view rectangle.
     */
    void PaintShadow(SkCanvas& canvas, const SkRect& bounds) const;

    /**
     * @brief Paint inset shadows over the background and underneath view content.
     * @param canvas Element-local canvas.
     * @param bounds Local view rectangle.
     */
    void PaintInsetShadows(SkCanvas& canvas, const SkRect& bounds) const;

    /**
     * @brief Apply the rounded backdrop filter before painting the foreground.
     * @param canvas Element-local destination still containing the scene behind the element.
     * @param bounds Local element rectangle.
     * @param opacity Strength used when the element is translucent.
     */
    void PaintBackdrop(SkCanvas& canvas, const SkRect& bounds, float opacity) const;

    /**
     * @brief Whether an ancestor must preserve the destination for this subtree.
     * @return True when rendering depends on the parent surface.
     */
    [[nodiscard]] bool NeedsParentBackdrop() const noexcept;

    /**
     * @brief Keep content sampling the destination out of isolated tile recordings.
     */
    void RefreshBackdropInSubtree() noexcept;

    /**
     * @brief Associate a layout root with its host's pixel grid.
     * @param host Host for host.
     */
    void SetHost(ElementHost* host) noexcept;

    /**
     * @brief Resolve Yoga edges with the unsnapped remainder of the parent's origin.
     * @param scale Scale factor applied to local coordinates.
     * @param remainder Remainder.
     * @param force Whether to bypass the unchanged-state check.
     * @return True if the operation succeeds.
     */
    bool UpdateBounds(SkSize scale, SkPoint remainder, bool force);

    /**
     * @brief Propagate each pending layout edit to the host only once.
     */
    void RequestLayoutIfDirty() noexcept;

    /**
     * @brief Dispatch the registered listener and then the component's default action.
     * @param event Event in this view's coordinates.
     * @return True if handled by either receiver.
     */
    bool DispatchPointer(const PointerEvent& event);

    /**
     * @brief Advance animations across visible descendants.
     * @param timestamp Current UI frame time.
     * @param paced Whether the window has a display clock for subsequent animation frames.
     * @param displayTick Whether this paint carries a new sample from that clock.
     * @return True when any visible component requests another native frame.
     */
    bool AdvanceFrame(Window::Clock::time_point timestamp, bool paced, bool displayTick);

    /**
     * @brief Update cached frame sources for this view and its ancestors.
     * @param count Number of affected hooks or active animation groups.
     * @param added True to add sources and false to remove them.
     */
    void ChangeFrameSources(std::size_t count, bool added) noexcept;

    /**
     * @brief Hiding a page or closing its host also retires its retained surfaces.
     * @param releaseTiles Release tiles.
     */
    void StopAnimationTree(bool releaseTiles = false) noexcept;

    /**
     * @brief Stop tracks that no longer have a live target.
     */
    void RetireAnimations() noexcept;

    /**
     * @brief Deliver a playback state change for one animation track.
     * @param track Track.
     * @param state State to apply.
     */
    void NotifyAnimation(
        const std::shared_ptr<Detail::AnimationTrack>& track,
        AnimationState                                 state) noexcept;

    /**
     * @brief Deliver the initial animation state to registered observers.
     * @param id Animation identity assigned at creation.
     */
    void AnnounceAnimation(AnimationId id) noexcept;

    /**
     * @brief Attach a state observer to a tracked animation by identity.
     * @param id Animation identity assigned at creation.
     * @param callback Handler for subsequent notifications.
     * @return True if the operation succeeds.
     */
    bool ObserveAnimation(AnimationId id, AnimationStateCallback callback);

    /**
     * @brief Detach an animation track from the active collection by identity.
     * @param id Animation identity assigned at creation.
     * @return Detached track, or null if it is no longer active.
     */
    std::shared_ptr<Detail::AnimationTrack> TakeAnimation(AnimationId id) noexcept;

    /**
     * @brief Advance the current property animation tracks.
     * @param timestamp Monotonic frame time.
     * @param paced True when native display callbacks can continue the animation.
     * @return True when at least one track still needs a native frame.
     */
    bool AdvanceAnimations(Window::Clock::time_point timestamp, bool paced);

    /**
     * @brief Schedule a built-in property track and retire its predecessor on success.
     * @param property Property channel to replace.
     * @param duration Positive running time.
     * @param easing Timing function applied to elapsed progress.
     * @param options Configuration for this request.
     * @param step Applies samples to the element on the UI thread.
     * @param complete Completion callback for the operation.
     * @return Track ID or zero on invalid input without disturbing the previous animation.
     */
    AnimationId AnimateProperty(
        Detail::AnimationProperty     property,
        const AnimationOptions&       options,
        AnimationStep                 step,
        std::function<void(Element&)> complete);

    /**
     * @brief Play typed base properties and continue transform motion where applicable.
     * @param values Validated endpoints and optional keyframes.
     * @param options Settings for the new animation.
     * @param complete Optional normal or explicit completion callback.
     * @param rotation Rotation applied to the content.
     * @param update Update.
     * @return Animation identity, or zero when registration failed.
     */
    AnimationId AnimateValues(
        const AnimationValues&        values,
        const AnimationOptions&       options,
        std::function<void(Element&)> complete,
        std::optional<double>         rotation = {},
        AnimationStep                 update   = {});

    /**
     * @brief Queue the first useful paint for a started or resumed track.
     * @param track Currently registered animation.
     */
    void ScheduleAnimation(const Detail::AnimationTrack& track) noexcept;

    /**
     * @brief Owned Yoga node, linked to its parent when attached.
     */
    YGNodeRef node_ = nullptr;

    /**
     * @brief Borrowed parent, nulled during removal or parent destruction.
     */
    Element* parent_ = nullptr;

    /**
     * @brief Current child sequence. Active traversals retain its old contents across edits.
     */
    std::shared_ptr<Detail::ElementChildren> children_;

    /**
     * @brief Cached sibling order allocated only for containers with a nonzero child z-index.
     */
    mutable std::shared_ptr<const Children> stacked_children_;

    /**
     * @brief Number of direct children with nonzero indices, used by the insertion-order fast path.
     */
    std::size_t indexed_children_ = 0;

    /**
     * @brief Lazily built bounds index shared by tile recordings and point queries.
     */
    std::unique_ptr<const Detail::ChildSpatialIndex> child_spatial_index_;

    /**
     * @brief Borrowed host for an attached root.
     */
    ElementHost* host_ = nullptr;

    /**
     * @brief Last computed bounds in parent-local logical pixels.
     */
    SkRect bounds_ = SkRect::MakeEmpty();

    /**
     * @brief Optional cache of physical raster tiles for this subtree.
     */
    std::shared_ptr<Detail::TileCache> tile_cache_;

    /**
     * @brief Explicit cursor override, or empty to inherit the hovered ancestor's cursor.
     */
    std::optional<Cursor> cursor_;

    /**
     * @brief Native frame operation dispatched after an unprevented click.
     */
    std::optional<WindowFrameAction> frame_action_;

    /**
     * @brief Version of the pixels drawn within the view's bounds.
     */
    std::uint64_t paint_revision_ = 0;

    /**
     * @brief Whether the previous frame advanced an animation in this view.
     */
    bool frame_animated_ = false;

    /**
     * @brief Whether a layout pass has been requested.
     */
    bool layout_pending_ = false;

    /**
     * @brief Whether the cached bounds reflect the latest layout.
     */
    bool layout_valid_ = false;

    /**
     * @brief True if this subtree samples its current canvas backdrop.
     */
    bool subtree_has_backdrop_ = false;

    /**
     * @brief Whether to call the component's frame hook even without a property animation.
     */
    bool automatic_frame_ = true;

    /**
     * @brief Number of frame hooks and nonempty animation groups within this subtree.
     */
    std::size_t frame_sources_ = 1;

    /**
     * @brief Property animation registry, allocated only after an animation is scheduled.
     */
    std::unique_ptr<Detail::AnimationTracks> animations_;

    /**
     * @brief Non-owning list of ancestor-driven timeline clips targeting this view.
     */
    Detail::TimelineEntry* timeline_entry_ = nullptr;

    /**
     * @brief Application frame callback retained during reentrant replacement or cancellation.
     */
    std::shared_ptr<Detail::ElementAnimationLoop> animation_loop_;

    /**
     * @brief Opacity applied to this subtree during compositing.
     */
    float opacity_ = 1;

    /**
     * @brief State-specific paint overrides, allocated only when configured.
     */
    using StateStyles = Detail::ElementStateStyles;

    /**
     * @brief Visual overrides for hover, press, focus and disabled states.
     */
    std::unique_ptr<StateStyles> state_styles_;

    /**
     * @brief Optional timing and paint samples for animated state changes.
     */
    std::unique_ptr<Detail::StateTransition> state_transition_;

    /**
     * @brief Whether input is allowed by this element's own configuration.
     */
    bool enabled_ = true;

    /**
     * @brief Whether the builder may attach child elements to this control.
     */
    bool accepts_layout_children_ = true;

    /**
     * @brief Effective input state cached from this element and its ancestors.
     */
    bool effective_enabled_ = true;

    /**
     * @brief Explicit focus eligibility for an otherwise static element.
     */
    std::optional<bool> focusable_;

    /**
     * @brief Whether the pointer is over this element or a descendant.
     */
    ElementStates visual_states_;

    /**
     * @brief Whether the pointer is currently over this element.
     */
    bool hovered_ = false;

    /**
     * @brief Whether the element is tracking a pointer press.
     */
    bool pointer_pressed_ = false;

    /**
     * @brief Whether a pressed style is available for interaction feedback.
     */
    bool has_pressed_style_ = false;

    /**
     * @brief Optional state override for explicit style previews.
     */
    std::optional<ElementState> state_preview_;

    /**
     * @brief Whether the host has granted interaction focus to this element.
     */
    bool interaction_focused_ = false;

    /**
     * @brief Whether the focus indication originated from pointer interaction.
     */
    bool pointer_focus_ = false;

    /**
     * @brief Stacking order local to the immediate parent and independent of Yoga.
     */
    std::int32_t z_index_ = 0;

    /**
     * @brief Affine transform and origin, allocated only when an element configures either.
     */
    std::unique_ptr<Detail::ElementTransform> transform_;

    /**
     * @brief Last viewport constraints for this view when used as a layout root.
     */
    std::optional<SkSize> available_;

    /**
     * @brief Last requested Yoga root writing direction.
     */
    YGDirection direction_ = YGDirectionInherit;

    /**
     * @brief Identifier used for tree-local document queries.
     */
    std::string id_;

    /**
     * @brief Optional explicit accessible name from XML or SetAttribute.
     */
    std::unique_ptr<std::string> accessibility_label_;

    /**
     * @brief Help text presented by the host on hover or focus.
     */
    std::unique_ptr<std::string> tooltip_;

    /**
     * @brief Listener for externally observable pointer input.
     */
    std::shared_ptr<PointerHandler> pointer_handler_;

    /**
     * @brief Opt into right and middle button capture on this hit target only.
     */
    bool auxiliary_drag_enabled_ = false;

    /**
     * @brief Registered event listeners in subscription order.
     */
    using ListenerMap = std::map<std::string, std::vector<Listener>, std::less<>>;

    /**
     * @brief Event subscriptions removed when the element is released.
     */
    std::unique_ptr<ListenerMap> listeners_;

    /**
     * @brief Next event subscription identity.
     */
    ListenerId next_listener_ = 1;

    /**
     * @brief Background color drawn behind the view's content.
     */
    SkColor background_ = SK_ColorTRANSPARENT;

    /**
     * @brief Optional border and gradient data, initialized on demand.
     */
    std::unique_ptr<Detail::ViewDecoration> decoration_;

    /**
     * @brief Shared logical corner radius for the surface, border and optional content clip.
     */
    float corner_radius_ = 0;

    /**
     * @brief True to use the rounded surface shape for descendant clipping and hit testing.
     */
    bool clip_to_outline_ = false;

    /**
     * @brief Whether painting is restricted to the control content.
     */
    bool content_only_ = false;

    /**
     * @brief Shading applied to the control surface and edges.
     */
    bool relief_ = false;

    /**
     * @brief Determine whether pointer presses need to be tracked through release.
     * @return True while the control needs press tracking.
     */
    [[nodiscard]] bool TracksPress() const noexcept {
        return has_pressed_style_ || content_only_ || relief_;
    }

    /**
     * @brief Request keyboard focus with the appropriate pointer or keyboard focus indication.
     * @param pointer Whether focus was requested by a pointer.
     * @return True if the focus request succeeded.
     */
    bool RequestFocusImpl(bool pointer);

    /**
     * @brief Nearest explicit drag policy wins. Unset elements inherit from the parent.
     */
    std::optional<bool> window_drag_;

    /**
     * @brief True while the component participates in layout and draws.
     */
    bool visible_ = true;

    /**
     * @brief Whether the owning container currently presents the view.
     */
    bool presented_ = true;

    /**
     * @brief Guards callbacks against recursive animation cancellation.
     */
    bool stopping_animations_ = false;

    /**
     * @brief Cached clip information used when traversing children.
     */
    std::uint8_t child_clip_queries_ = 0;

    /**
     * @brief Dense point queries since the most recent geometry or stack change.
     */
    std::uint8_t child_hit_queries_ = 0;
};

/**
 * @brief Compatibility name for applications using the original component base.
 */
using View = Element;

}

#include "element-subscription.h"
#endif
