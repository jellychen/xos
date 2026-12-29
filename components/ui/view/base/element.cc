/**
 * @file element.cc
 * @brief Connects view state, tree painting and pointer dispatch to Yoga.
 */

#include "element.h"

#include "../animation/animation-tracks.h"
#include "../animation/element-animation-loop.h"
#include "../animation/state-transition.h"
#include "element-children.h"
#include "element-spatial-index.h"
#include "element-transform.h"

#include "element-host.h"
#include "../../renderer/view-decoration.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kClick[] = "click";

/**
 * @brief Keep Yoga coordinates unrounded until we know the destination pixel grid.
 * @return Layout configuration used by the element.
 */
YGConfigConstRef LayoutConfig() {
    static const auto config = [] {
        std::unique_ptr<YGConfig, decltype(&YGConfigFree)> result(YGConfigNew(), YGConfigFree);
        YGConfigSetPointScaleFactor(result.get(), 0);
        return result;
    }();
    return config.get();
}

/**
 * @brief Apply the same resolved padding and borders to layout and paint rectangles.
 * @param node Node being processed in the hierarchy.
 * @param size Requested dimensions.
 * @return Bounds of the content bounds in the active coordinate space.
 */
SkRect ContentBounds(YGNodeConstRef node, SkSize size) {
    const auto inset = [node](YGEdge edge) {
        return YGNodeLayoutGetPadding(node, edge) + YGNodeLayoutGetBorder(node, edge);
    };
    return SkRect::MakeLTRB(
        inset(YGEdgeLeft),
        inset(YGEdgeTop),
        size.width() - inset(YGEdgeRight),
        size.height() - inset(YGEdgeBottom));
}

/**
 * @brief Clamp an intrinsic content dimension to the measure mode given by Yoga.
 * @param natural Unconstrained size in logical pixels.
 * @param available Finite constraint for an exact or upper-bound measurement.
 * @param mode Yoga measurement constraint.
 * @return The resulting logical dimension.
 */
float FitMeasure(float natural, float available, YGMeasureMode mode) {
    switch (mode) {
    case YGMeasureModeExactly:   return available;
    case YGMeasureModeAtMost:    return std::min(natural, available);
    case YGMeasureModeUndefined: return natural;
    }
    return natural;
}

}

/**
 * @brief Construct a measurable leaf with a private Yoga node.
 */
Element::Element() : Element(true) {
}

/**
 * @brief Register the node's measurement callback for leaves.
 * @param measure True for an intrinsically measured leaf.
 */
Element::Element(bool measure) : Element(measure, true) {
}

/**
 * @brief Register intrinsic measurement and frame behavior for this component.
 * @param measure True for an intrinsically measured leaf.
 * @param automaticFrame True when OnFrame is required even without a property animation.
 */
Element::Element(bool measure, bool automaticFrame)
    : node_(YGNodeNewWithConfig(LayoutConfig())),
      automatic_frame_(automaticFrame),
      frame_sources_(automaticFrame ? 1 : 0) {
    /*
     * The node stores a borrowed pointer for its static measurement callback.
     */
    if (measure) {
        YGNodeSetContext(node_, this);
        YGNodeSetMeasureFunc(node_, Measure);
    }
}

/**
 * @brief Detach Yoga nodes before releasing child references.
 */
Element::~Element() {
    stopping_animations_ = true;
    if (animations_ || timeline_entry_ || animation_loop_) {
        RetireAnimations();
    }
    YGNodeRemoveAllChildren(node_);
    const auto snapshot = children_;
    if (snapshot) {
        for (const auto& child : snapshot->order_) {
            child->parent_ = nullptr;
            child->RefreshEnabled(true);
            child->available_.reset();
            child->SetPresented(true);
            if (child.use_count() > 1) {
                child->StopAnimationTree();
            }
        }
    }
    YGNodeFree(node_);
}

/**
 * @brief Apply a caller-supplied Yoga style edit.
 * @param edit Callback that applies only YGNodeStyle setters.
 */
void Element::EditLayout(const std::function<void(YGNodeRef)>& edit) {
    if (edit) {
        edit(node_);
        RequestLayoutIfDirty();
    }
}

/**
 * @brief Propagate each pending layout edit to the host only once.
 */
void Element::RequestLayoutIfDirty() noexcept {
    if (!layout_pending_ && YGNodeIsDirty(node_)) {
        layout_pending_ = true;
        InvalidateAppearance();
    }
}

/**
 * @brief Assign a finite nonnegative point extent without parsing a string.
 * @param width Horizontal extent in the target coordinate space.
 * @return True if the change to width was accepted.
 */
bool Element::SetWidth(float width) noexcept {
    if (!std::isfinite(width) || width < 0) {
        return false;
    }
    YGNodeStyleSetWidth(node_, width);
    RequestLayoutIfDirty();
    return true;
}

/**
 * @brief Update the height.
 * @param height Vertical extent in the target coordinate space.
 * @return True if the change to height was accepted.
 */
bool Element::SetHeight(float height) noexcept {
    if (!std::isfinite(height) || height < 0) {
        return false;
    }
    YGNodeStyleSetHeight(node_, height);
    RequestLayoutIfDirty();
    return true;
}

/**
 * @brief Apply two finite point sizes together with one layout invalidation.
 * @param size Requested logical extent.
 * @return True for a finite and nonnegative extent.
 */
bool Element::SetSize(SkSize size) {
    if (!std::isfinite(size.width()) || !std::isfinite(size.height()) || size.width() < 0 ||
        size.height() < 0) {
        return false;
    }
    YGNodeStyleSetWidth(node_, size.width());
    YGNodeStyleSetHeight(node_, size.height());
    RequestLayoutIfDirty();
    return true;
}

/**
 * @brief Check root constraints and Yoga's propagated layout dirtiness.
 * @param available Available logical size.
 * @param direction Root writing direction.
 * @return True when layout must run before painting.
 */
bool Element::NeedsLayout(SkSize available, YGDirection direction) const noexcept {
    return !parent_ && (available_ != available || direction_ != direction || YGNodeIsDirty(node_));
}

/**
 * @brief Calculate root layout and refresh logical bounds.
 * @param available Available logical size.
 * @param direction Root writing direction.
 */
void Element::Layout(SkSize available, YGDirection direction) {
    if (!NeedsLayout(available, direction)) {
        return;
    }
    const bool resnap = !available_ || direction_ != direction;
    available_        = available;
    direction_        = direction;

    /*
     * A virtualized container may reconcile newly visible children in its layout callback.
     */
    constexpr int kMaxPasses = 2;
    for (int pass = 0; pass < kMaxPasses; ++pass) {
#if defined(YG_HAS_HOST_PIXEL_ALIGNMENT)
        YGNodeCalculateLayoutUnrounded(node_, available.width(), available.height(), direction);
#else
        YGNodeCalculateLayout(node_, available.width(), available.height(), direction);
#endif
        UpdateBounds(GetLayoutScale(), {0, 0}, resnap && pass == 0);
        if (!YGNodeIsDirty(node_)) {
            break;
        }
    }
}

/**
 * @brief Get this view's most recent layout rectangle.
 * @return Bounds in parent coordinates.
 */
SkRect Element::GetBounds() const noexcept {
    return bounds_;
}

/**
 * @brief Convert Yoga's resolved insets to the local content rectangle.
 * @return Logical content bounds excluding padding and Yoga borders.
 */
SkRect Element::GetContentBounds() const noexcept {
    return ContentBounds(node_, {bounds_.width(), bounds_.height()});
}

/**
 * @brief A translated box can gain or lose a raster pixel without changing its line breaks.
 * @return The current layout content bounds.
 */
SkRect Element::GetLayoutContentBounds() const noexcept {
    if (bounds_.isEmpty()) {
        return SkRect::MakeEmpty();
    }
    return ContentBounds(node_, {YGNodeLayoutGetWidth(node_), YGNodeLayoutGetHeight(node_)});
}

/**
 * @brief Read the declarative identity assigned to the view.
 * @return Borrowed UTF-8 identity.
 */
std::string_view Element::GetId() const noexcept {
    return id_;
}

/**
 * @brief Update the background color and request a paint.
 * @param color New ARGB background.
 */
void Element::SetBackground(SkColor color) noexcept {
    if (background_ != color) {
        background_ = color;
        InvalidatePaint(SkRect::MakeWH(bounds_.width(), bounds_.height()));
    }
}

/**
 * @brief Apply a cursor override and refresh the hovered style without needing a new frame.
 * @param cursor Explicit cursor, or empty to restore inheritance.
 */
void Element::SetCursor(std::optional<Cursor> cursor) {
    if (cursor_ == cursor) {
        return;
    }
    cursor_    = std::move(cursor);
    auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    if (root->host_) {
        root->host_->UpdatePointerCursor();
    }
}

/**
 * @brief Parse a cursor keyword, inherited value or local image with fallback.
 * @param style CSS pointer style.
 * @param directory Base location for image assets.
 * @return True for a supported style.
 */
bool Element::SetCursorStyle(std::string_view style, const std::filesystem::path& directory) {
    if (auto cursor = ParseCursorStyle(style, directory)) {
        SetCursor(std::move(cursor));
        return true;
    }
    return false;
}

/**
 * @brief Allow passive views to inherit an ancestor's mouse cursor.
 * @return AUTO because the base view supplies no mouse cursor preference.
 */
CursorKind Element::GetDefaultCursorKind() const noexcept {
    return CursorKind::AUTO;
}

/**
 * @brief Use the normal component cursor when it has no position-specific policy.
 * @param position Element-local pointer position.
 * @param captured True when checking whether a gesture overrides hover.
 * @return Existing component preference for hover, or AUTO during capture.
 */
CursorKind Element::GetDefaultCursorKindAt(SkPoint position, bool captured) const noexcept {
    static_cast<void>(position);
    return captured ? CursorKind::AUTO : GetDefaultCursorKind();
}

/**
 * @brief Change visibility consistently for Yoga and visual traversal.
 * @param visible True to participate in layout and drawing.
 */
void Element::SetVisible(bool visible) noexcept {
    if (visible_ != visible) {
        visible_ = visible;
        UpdateVisibility();
    }
}

/**
 * @brief Query effective visibility at this node independently of its ancestors.
 * @return True when the view participates in layout, drawing and input.
 */
bool Element::IsVisible() const noexcept {
    return IsPresented();
}

/**
 * @brief Determine whether both the application and container show this view.
 * @return True when the view participates in layout, drawing and input.
 */
bool Element::IsPresented() const noexcept {
    return visible_ && presented_;
}

/**
 * @brief Show or hide a page without overwriting the application's visibility setting.
 * @param presented True when the container presents this view.
 */
void Element::SetPresented(bool presented) noexcept {
    if (presented_ != presented) {
        presented_ = presented;
        UpdateVisibility();
    }
}

/**
 * @brief Apply effective visibility to the Yoga node and schedule a frame.
 */
void Element::UpdateVisibility() noexcept {
    if (parent_ && NeedsParentBackdrop()) {
        parent_->RefreshBackdropInSubtree();
    }
    YGNodeStyleSetDisplay(node_, IsPresented() ? YGDisplayFlex : YGDisplayNone);
    InvalidateAccessibilityTree();
    InvalidateAppearance();
    if (!IsPresented()) {
        const auto keepAlive = weak_from_this().lock();
        StopAnimationTree(true);
        if (const auto host = GetElementHost(); host && !IsPresented()) {
            host->RetireSubtreeInput(*this);
        }
    }
}

/**
 * @brief Coalesce native updates while ignoring private and recycled subtrees.
 */
void Element::InvalidateAccessibilityTree() noexcept {
    if (!children_ && GetAccessibilityRole() == AccessibilityRole::NONE) {
        return;
    }
    const auto* root = this;
    for (auto* ancestor = parent_; ancestor; ancestor = ancestor->parent_) {
        if (!ancestor->IsPresented() || !ancestor->ExposesAccessibleDescendants() ||
            ancestor->GetAccessibilityRole() != AccessibilityRole::NONE) {
            return;
        }
        root = ancestor;
    }
    if (root->host_) {
        root->host_->InvalidateAccessibilityTree();
    }
}

/**
 * @brief Mark a view as a native drag region after its input handlers decline the press.
 * @param draggable True to move the window from this view.
 */
void Element::SetWindowDrag(bool draggable) noexcept {
    window_drag_ = draggable;
}

/**
 * @brief Install a public input listener.
 * @param handler Listener which may consume an event.
 */
void Element::SetPointerHandler(PointerHandler handler) {
    pointer_handler_ = handler ? std::make_shared<PointerHandler>(std::move(handler)) : nullptr;
}

/**
 * @brief Register a listener on this view.
 * @param type Case-sensitive event name.
 * @param phase Listener phase.
 * @param handler Callback to retain.
 * @return Listener ID or zero for an empty registration.
 */
Element::ListenerId
Element::AddEventListener(std::string type, EventPhase phase, EventHandler handler) {
    if (type.empty() || !handler) {
        return 0;
    }
    if (!listeners_) {
        listeners_ = std::make_unique<ListenerMap>();
    }
    const auto id       = next_listener_++;
    auto       callback = std::make_shared<EventHandler>(std::move(handler));
    (*listeners_)[std::move(type)].push_back({id, phase, std::move(callback)});
    return id;
}

/**
 * @brief Remove an event listener, including during dispatch.
 * @param id Identity returned by AddEventListener.
 */
void Element::RemoveEventListener(ListenerId id) noexcept {
    if (!listeners_ || !id) {
        return;
    }
    for (auto it = listeners_->begin(); it != listeners_->end(); ++it) {
        auto& entries = it->second;
        auto  found   = std::ranges::lower_bound(entries, id, {}, &Listener::id_);
        if (found == entries.end() || found->id_ != id) {
            continue;
        }

        /*
         * Destruct captures only after the index is consistent. A capture may own another token.
         */
        auto retired = std::move(found->handler_);
        entries.erase(found);
        if (entries.empty()) {
            listeners_->erase(it);
            if (listeners_->empty()) {
                listeners_.reset();
            }
        }
        return;
    }
}

/**
 * @brief Transfer the subscription state from the source instance.
 * @param other Instance used for comparison or transfer.
 */
Element::Subscription::Subscription(Subscription&& other) noexcept
    : owner_(std::move(other.owner_)), id_(std::exchange(other.id_, 0)) {
}

/**
 * @brief Replace the state of this instance with the supplied state.
 * @param other Instance used for comparison or transfer.
 * @return A reference to this instance.
 */
Element::Subscription& Element::Subscription::operator=(Subscription&& other) noexcept {
    if (this != &other) {
        Reset();
        owner_ = std::move(other.owner_);
        id_    = std::exchange(other.id_, 0);
    }
    return *this;
}

/**
 * @brief Release the active registration and detach the listener.
 */
void Element::Subscription::Reset() noexcept {
    const auto id = std::exchange(id_, 0);
    if (auto owner = owner_.lock()) {
        owner_.reset();
        owner->RemoveEventListener(id);
    }
}

/**
 * @brief Subscribe on a shared view without having to track a listener ID manually.
 * @param type Kind of event or operation.
 * @param handler Callback to register for the requested operation.
 * @param phase Phase.
 * @return Subscription token controlling the callback lifetime.
 */
Element::Subscription Element::Subscribe(std::string type, EventHandler handler, EventPhase phase) {
    auto owner = weak_from_this();
    if (owner.expired()) {
        return {};
    }
    return {std::move(owner), AddEventListener(std::move(type), phase, std::move(handler))};
}

/**
 * @brief Dispatch an application or control event through the current tree.
 * @param type Case-sensitive event name.
 * @param value Owned optional payload.
 * @return True if no receiver prevented the default action.
 */
bool Element::EmitEvent(std::string_view type, ViewEvent::Value value) {
    return EmitSemanticEvent(type, &value, {});
}

/**
 * @brief Dispatch a control action with the associated value and text.
 * @param type Kind of event or operation.
 * @param value New property value.
 * @param text Text supplied by the caller.
 * @return True if the operation succeeds.
 */
bool Element::EmitSemanticEvent(
    std::string_view  type,
    ViewEvent::Value* value,
    std::string_view  text) {
    const bool               click = type == kClick;
    std::shared_ptr<Element> retained;
    const bool               routed = HasAncestorSubscriber(type);
    if (routed || (listeners_ && listeners_->contains(type))) {
        /*
         * Keep the target alive through default actions even if a callback detaches it.
         */
        retained = weak_from_this().lock();
        ViewEvent event(
            type, *this, value ? std::move(*value) : ViewEvent::Value(std::string(text)));

        /*
         * Freeze the route before the first callback. A local notification needs
         * no path storage, coordinate snapshots, or per-ancestor reference counts.
         */
        if (routed) {
            ElementHost::DispatchEvent(event, nullptr, {}, true);
        } else {
            NotifyTarget(event);
        }
        if (event.IsDefaultPrevented()) {
            return false;
        }
    }
    if (click && frame_action_) {
        if (auto host = GetElementHost()) {
            static_cast<void>(host->window_->PerformFrameAction(*frame_action_));
        }
    }
    return true;
}

/**
 * @brief Check whether an event would reach a listener on its current propagation path.
 * @param type Case-sensitive event name.
 * @return True when the target or an ancestor subscribes to the event.
 */
bool Element::HasEventSubscriber(std::string_view type) const noexcept {
    return (listeners_ && listeners_->contains(type)) || HasAncestorSubscriber(type);
}

/**
 * @brief Determine whether the element has ancestor subscriber.
 * @param type Kind of event or operation.
 * @return True when the element has ancestor subscriber.
 */
bool Element::HasAncestorSubscriber(std::string_view type) const noexcept {
    for (const auto* view = parent_; view; view = view->parent_) {
        if (!view->listeners_) {
            continue;
        }
        const auto it = view->listeners_->find(type);
        if (it != view->listeners_->end() &&
            std::ranges::any_of(it->second, [](const Listener& listener) {
                return listener.phase_ != EventPhase::TARGET;
            })) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Invoke the listeners registered on the event target.
 * @param event Input or control event being dispatched.
 */
void Element::NotifyTarget(ViewEvent& event) {
    event.phase_ = EventPhase::TARGET;
    Notify(event, EventPhase::CAPTURE);
    Notify(event, EventPhase::TARGET);
    Notify(event, EventPhase::BUBBLE);
}

/**
 * @brief Invoke listeners on this view in registration order.
 * @param event Borrowed event being dispatched.
 * @param phase Matching listener registration phase.
 */
void Element::Notify(ViewEvent& event, EventPhase phase) {
    /*
     * Do not keep map/vector iterators across user code. New registrations start next phase.
     */
    const auto end  = next_listener_;
    ListenerId last = 0;
    while (listeners_ && !event.immediate_stopped_) {
        const auto found = listeners_->find(event.GetType());
        if (found == listeners_->end()) {
            return;
        }
        const auto& entries = found->second;
        auto        it =
            last ? std::ranges::upper_bound(entries, last, {}, &Listener::id_) : entries.begin();
        while (it != entries.end() && it->phase_ != phase) {
            ++it;
        }
        if (it == entries.end() || it->id_ >= end) {
            return;
        }
        last                = it->id_;
        const bool done     = last == entries.back().id_;
        auto       callback = it->handler_;
        (*callback)(event);
        if (done) {
            return;
        }
    }
}

/**
 * @brief Move hosted focus to this visible view.
 * @return True when focus was granted.
 */
bool Element::RequestFocus() {
    return RequestFocusImpl(false);
}

/**
 * @brief Request focus as part of pointer interaction.
 * @return True if the operation succeeds.
 */
bool Element::RequestPointerFocus() {
    return RequestFocusImpl(true);
}

/**
 * @brief Request keyboard focus with the appropriate pointer or keyboard focus indication.
 * @param pointer Whether focus was requested by a pointer.
 * @return True if the focus request succeeded.
 */
bool Element::RequestFocusImpl(bool pointer) {
    if (!IsEnabled() || focusable_ == false) {
        return false;
    }
    auto* target = GetProgrammaticFocusTarget();
    if (!target) {
        return false;
    }
    auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    return root->host_ && root->host_->SetFocus(target->weak_from_this().lock(), pointer);
}

/**
 * @brief Return the owning container for structural or semantic queries.
 * @return Borrowed current parent.
 */
Element* Element::GetParent() const noexcept {
    return parent_;
}

/**
 * @brief Track active loops in the existing sparse frame traversal; static siblings stay idle.
 * @param update Update for animation loop.
 */
void Element::SetAnimationLoop(std::function<void(double)> update) {
    const bool active = static_cast<bool>(animation_loop_);
    if (update) {
        if (!CanStartAnimation()) {
            return;
        }
        auto next       = std::make_shared<Detail::ElementAnimationLoop>();
        next->update_   = std::move(update);
        animation_loop_ = std::move(next);
        if (!active) {
            ChangeFrameSources(1, true);
        }
        InvalidateAppearance();
    } else if (active) {
        animation_loop_.reset();
        ChangeFrameSources(1, false);
    }
}

/**
 * @brief Invalidate private content and schedule its normal window paint.
 */
void Element::Invalidate() noexcept {
    OnContentInvalidated();
    InvalidateAppearance();
}

/**
 * @brief Walk up the tree to coalesce an invalidation at the hosted root.
 */
void Element::InvalidateAppearance() noexcept {
    auto* root = this;
    while (root->parent_) {
        ++root->paint_revision_;
        root = root->parent_;
    }
    ++root->paint_revision_;
    if (root->host_) {
        root->host_->Invalidate();
    }
}

/**
 * @brief Mark cached content stale along the path to the hosted root.
 */
void Element::MarkPaintDirty() noexcept {
    for (auto* view = this; view; view = view->parent_) {
        ++view->paint_revision_;
    }
}

/**
 * @brief Coalesce a deferred view invalidation at the owning window.
 * @param due Earliest monotonic time for the update.
 */
void Element::InvalidateAt(Window::Clock::time_point due) noexcept {
    auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    if (root->host_) {
        root->host_->InvalidateAt(due);
    }
}

/**
 * @brief Require both logical view focus and native keyboard focus.
 * @return True if the host can route keyboard input to this view.
 */
bool Element::HasActiveKeyboardFocus() const noexcept {
    auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    return root->host_ && root->host_->HasActiveKeyboardFocus(*this);
}

/**
 * @brief Resolve activity through the attached tree, including in-window popups.
 * @return True when the hosting window accepts keyboard input or the tree is detached.
 */
bool Element::HasActiveWindow() const noexcept {
    auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    return !root->host_ || root->host_->HasActiveWindow();
}

/**
 * @brief Read the system palette from the host of the current tree.
 * @return Native appearance or portable default for a detached element.
 */
WindowAppearance Element::GetWindowAppearance() const noexcept {
    const auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    return root->host_ ? root->host_->window_->GetAppearance() : WindowAppearance{};
}

/**
 * @brief Retire cached grid alignment when a root changes scenes.
 * @param host Host for host.
 */
void Element::SetHost(ElementHost* host) noexcept {
    host_ = host;
    available_.reset();
}

/**
 * @brief Read the scale captured at frame start, including during a live resize.
 * @return The current layout scale.
 */
SkSize Element::GetLayoutScale() const noexcept {
    const auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    return root->host_ ? root->host_->layout_scale_ : SkSize::Make(1, 1);
}

/**
 * @brief Supply device geometry for callers preparing rendering outside a paint callback.
 * @return Local transform scaled to the host window's current physical pixels.
 */
SkMatrix Element::GetLocalToDeviceTransform() const noexcept {
    const auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    if (const auto* host = root->host_) {
        const auto metrics   = host->window_->GetMetrics();
        auto       transform = host->GetTransformToWindow(*this, false).value_or(GetTransform());
        transform.postScale(metrics.GetPixelScaleX(), metrics.GetPixelScaleY());
        return transform;
    }
    return GetTransform();
}

/**
 * @brief Find the UI scheduler that can deliver work after the current interaction.
 * @return Borrowed application or null without a live native window.
 */
Application* Element::GetApplication() const noexcept {
    const auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    return root->host_ ? root->host_->GetApplication() : nullptr;
}

/**
 * @brief Get the live scene that contains this element.
 * @return Shared host, or null when the element is detached or the window is closed.
 */
std::shared_ptr<ElementHost> Element::GetElementHost() const noexcept {
    const auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    return root->host_ && !root->host_->window_->IsClosed() ? root->host_->weak_from_this().lock()
                                                            : nullptr;
}

/**
 * @brief Query the native clock of the window containing this element.
 * @return True when frame-driven scrolling can continue after this input event.
 */
bool Element::HasDisplayClock() const noexcept {
    auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    return root->host_ && root->host_->window_->HasVSync();
}

/**
 * @brief Look up the closest explicit Yoga direction, then the root layout direction.
 * @return Left-to-right or right-to-left for text shaping.
 */
YGDirection Element::GetWritingDirection() const noexcept {
    for (auto* view = this; view; view = view->parent_) {
        if (const auto direction = YGNodeStyleGetDirection(view->node_);
            direction != YGDirectionInherit) {
            return direction;
        }
        if (!view->parent_ && view->direction_ == YGDirectionRTL) {
            return YGDirectionRTL;
        }
    }
    return YGDirectionLTR;
}

/**
 * @brief Both axes are explicit point lengths and the current layout is settled.
 * @return True when the element has fixed layout size.
 */
bool Element::HasFixedLayoutSize() const noexcept {
    return layout_valid_ && !YGNodeIsDirty(node_) &&
           YGNodeStyleGetWidth(node_).unit == YGUnitPoint &&
           YGNodeStyleGetHeight(node_).unit == YGUnitPoint;
}

/**
 * @brief Dirty the Yoga cache for an intrinsically measured leaf.
 */
void Element::InvalidateMeasurement() noexcept {
    if (YGNodeHasMeasureFunc(node_)) {
        YGNodeMarkDirty(node_);
    }
    InvalidateAppearance();
}

/**
 * @brief Protect active input targets in content about to be reused by a container.
 * @param subtree Root of the content the container wants to reuse.
 * @return True if the owning host still references an input target in the subtree.
 */
bool Element::ContainsInputTarget(const Element& subtree) const noexcept {
    const auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    return root->host_ && root->host_->HasInputInSubtree(subtree);
}

/**
 * @brief Give an unstyled leaf no intrinsic size.
 * @return Zero logical dimensions.
 */
SkSize Element::MeasureContent() const {
    return SkSize::Make(0, 0);
}

/**
 * @brief Preserve unconstrained measurement for views without width-dependent content.
 * @param width Optional available width supplied by Yoga.
 * @return The component's intrinsic dimensions.
 */
SkSize Element::MeasureContentForWidth(std::optional<float> width) const {
    static_cast<void>(width);
    return MeasureContent();
}

/**
 * @brief Allow a bare view to paint only its configured background.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Element-local bounds.
 */
void Element::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    static_cast<void>(canvas);
    static_cast<void>(bounds);
}

/**
 * @brief Provide a default layout hook for static leaves.
 */
void Element::OnLayout() {
}

/**
 * @brief Allow events to bubble through non-interactive views.
 * @param event Element-local pointer event.
 * @return False so ancestors can handle the event.
 */
bool Element::OnPointer(const PointerEvent& event) {
    static_cast<void>(event);
    return false;
}

/**
 * @brief Leave context-menu requests available to enclosing controls by default.
 * @param position Element-local pointer position.
 * @return False when this element has no default menu.
 */
bool Element::OnContextMenu(SkPoint position) {
    static_cast<void>(position);
    return false;
}

/**
 * @brief Route a menu's editing action only if the intended editor still owns focus.
 * @param command Portable editing command sent through the host.
 * @return True if the intended editor handled the command.
 */
bool Element::DispatchFocusedTextCommand(TextCommand command) {
    auto* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    const auto host = root->host_ ? root->host_->weak_from_this().lock() : nullptr;
    return host && host->focused_.lock().get() == this &&
           host->OnTextInput(MakeTextCommand(command));
}

/**
 * @brief Leave copy handling with the regular text input path by default.
 * @return No read-only selection provider.
 */
std::optional<std::u16string> Element::ReadOnlyClipboardSelection() const {
    return std::nullopt;
}

/**
 * @brief Leave stateless elements unchanged when scroll input is cancelled.
 */
void Element::OnScrollCancelled() noexcept {
}

/**
 * @brief Exclude plain views from keyboard focus.
 * @return False by default.
 */
bool Element::AcceptsFocus() const noexcept {
    return focusable_.value_or(false);
}

/**
 * @brief Keep ordinary programmatic focus requests directed to this view.
 * @return This view when it accepts focus, or null otherwise.
 */
Element* Element::GetProgrammaticFocusTarget() noexcept {
    return CanReceiveFocus() ? this : nullptr;
}

/**
 * @brief Follow the standard focus target when a control has no pointer-specific target.
 * @return This view when focusable, or null to leave the choice to the parent.
 */
Element* Element::GetPointerFocusTarget() noexcept {
    return GetProgrammaticFocusTarget();
}

/**
 * @brief Accept focus state changes on views without focus styling.
 * @param focused Current focus state.
 */
void Element::OnFocusChanged(bool focused) {
    static_cast<void>(focused);
}

/**
 * @brief Allow keyboard commands to pass through non-interactive components.
 * @param event Portable input method event.
 * @return False to indicate no component action.
 */
bool Element::OnTextInput(const TextInputEvent& event) {
    static_cast<void>(event);
    return false;
}

/**
 * @brief Leave non-editor controls unchanged when a native composition ends.
 */
void Element::CancelTextComposition() noexcept {
}

/**
 * @brief Treat generic layout elements as structural rather than spoken controls.
 * @return No independent accessibility role.
 */
AccessibilityRole Element::GetAccessibilityRole() const noexcept {
    return AccessibilityRole::NONE;
}

/**
 * @brief Leave label and value empty for components that lack content semantics.
 * @param node Node receiving component-specific properties.
 */
void Element::DescribeAccessibility(AccessibilityNode& node) const {
    static_cast<void>(node);
}

/**
 * @brief Allow ordinary containers to expose their live child controls.
 * @return True for children with normal view ownership.
 */
bool Element::ExposesAccessibleDescendants() const noexcept {
    return true;
}

/**
 * @brief Report that a non-editor does not enable native IME.
 * @return Disabled input method state.
 */
TextInputState Element::GetTextInputState() const {
    return {};
}

/**
 * @brief Fall back to the original state provider for controls without scoped queries.
 * @param query Requested text and candidate geometry.
 * @return Full editor context or a disabled snapshot.
 */
TextInputState Element::QueryTextInputState(TextInputQuery query) const {
    static_cast<void>(query);
    return GetTextInputState();
}

/**
 * @brief End frame scheduling for static content.
 * @param timestamp Current UI frame time.
 * @return False for static views.
 */
bool Element::OnFrame(Window::Clock::time_point timestamp) {
    static_cast<void>(timestamp);
    return false;
}

/**
 * @brief Leave ordinary children at their Yoga-computed positions.
 * @param child Direct child.
 * @return Zero content translation.
 */
SkPoint Element::GetChildOffset(const Element& child) const noexcept {
    static_cast<void>(child);
    return SkPoint::Make(0, 0);
}

/**
 * @brief Produce an intrinsic size while honoring Yoga's requested axis limits.
 * @param node Borrowed Yoga node with a view context.
 * @param width Available width in logical pixels.
 * @param widthMode Measurement mode for width.
 * @param height Available height in logical pixels.
 * @param heightMode Measurement mode for height.
 * @return Constrained intrinsic content size.
 */
YGSize Element::Measure(
    YGNodeConstRef node,
    float          width,
    YGMeasureMode  widthMode,
    float          height,
    YGMeasureMode  heightMode) {
    const auto* view    = static_cast<const Element*>(YGNodeGetContext(node));
    const auto  natural = view->MeasureContentForWidth(
        widthMode == YGMeasureModeUndefined ? std::nullopt : std::optional(width));
    return {
        FitMeasure(natural.width(), width, widthMode),
        FitMeasure(natural.height(), height, heightMode)};
}

/**
 * @brief Borrow the current tree order for a traversal that invokes no callbacks.
 * @return Borrowed sequence invalidated by a structural edit.
 */
std::span<const std::shared_ptr<Element>> Element::ReadChildren() const noexcept {
    return children_ ? std::span<const std::shared_ptr<Element>>(children_->order_)
                     : std::span<const std::shared_ptr<Element>>{};
}

/**
 * @brief Retain the layout subset without taking a copy of the underlying child sequence.
 * @return Active layout snapshot, or null for a node without children.
 */
std::shared_ptr<const Element::Children> Element::ReadLayoutChildren() const noexcept {
    if (!children_) {
        return {};
    }
    return children_->layout_order_
               ? children_->layout_order_
               : std::shared_ptr<const Children>{children_, &children_->order_};
}

/**
 * @brief Copy the child sequence only when a live traversal already holds it.
 * @return Current writable child sequence.
 */
Element::Children& Element::EditChildren() {
    InvalidateChildStacking();
    if (!children_) {
        children_ = std::make_shared<Detail::ElementChildren>();
    } else if (children_.use_count() != 1) {
        children_ =
            std::make_shared<Detail::ElementChildren>(children_->order_, children_->layout_order_);
    } else {
        children_->frame_indices_.reset();
    }
    return children_->order_;
}

/**
 * @brief Clear physical placement and invalidate recordings before a subtree goes offscreen.
 */
void Element::ClearLayoutBounds() noexcept {
    bounds_.setEmpty();
    layout_valid_ = false;
    ++paint_revision_;
    InvalidateChildSpatialIndex();
    if (const auto children = ReadLayoutChildren()) {
        for (const auto& child : *children) {
            child->ClearLayoutBounds();
        }
    }
}

/**
 * @brief Copy Yoga rectangles and refresh cached content when local geometry changes.
 * @param scale Scale factor applied to local coordinates.
 * @param remainder Remainder.
 * @param force Whether to bypass the unchanged-state check.
 * @return True if the subtree's geometry changed in its parent's coordinates.
 */
bool Element::UpdateBounds(SkSize scale, SkPoint remainder, bool force) {
    /*
     * Yoga reuses whole subtrees. A changed pixel grid or fractional ancestor
     * translation still requires new device edges even if Yoga reused every size.
     */
    force = force || !layout_valid_;
    if (!force && !YGNodeGetHasNewLayout(node_)) {
        return false;
    }
    layout_valid_   = true;
    layout_pending_ = false;
#if defined(YG_HAS_HOST_PIXEL_ALIGNMENT)
    const bool childLayout = YGNodeGetHasNewChildLayout(node_);
#else
    constexpr bool childLayout = true;
#endif
    YGNodeSetHasNewLayout(node_, false);
    const auto previous = bounds_;

    /*
     * Round shared edges in window pixels. Passing the residual down the tree is
     * equivalent to snapping absolute origins and subtracting the snapped parent.
     * A parent's fractional motion can then cancel a child's opposite inset exactly.
     */
    const auto snap = [](double pixels) {
        /*
         * Match Yoga's tolerance for values that are effectively half a pixel.
         */
        constexpr double kTolerance = 1e-4;
        return std::floor(pixels + 0.5 + kTolerance);
    };
    const double x      = remainder.x() + double(YGNodeLayoutGetLeft(node_)) * scale.width();
    const double y      = remainder.y() + double(YGNodeLayoutGetTop(node_)) * scale.height();
    const auto   left   = snap(x);
    const auto   top    = snap(y);
    const auto   right  = snap(x + double(YGNodeLayoutGetWidth(node_)) * scale.width());
    const auto   bottom = snap(y + double(YGNodeLayoutGetHeight(node_)) * scale.height());
    bounds_             = SkRect::MakeLTRB(
        left / scale.width(), top / scale.height(), right / scale.width(), bottom / scale.height());
    const bool moved = bounds_ != previous;
    if (moved) {
        InvalidateParentSpatialIndex();
    }
    const bool resized =
        bounds_.width() != previous.width() || bounds_.height() != previous.height();
    if (resized) {
        InvalidateChildSpatialIndex();
    }
    bool changed = resized;
    if (children_) {
        const auto next   = SkPoint::Make(x - left, y - top);
        const bool resnap = force || children_->layout_remainder_ != next;
        if (resnap || childLayout) {
            children_->layout_remainder_ = next;
            if (const auto children = ReadLayoutChildren()) {
                for (const auto& child : *children) {
                    if (child->parent_ == this) {
                        changed = child->UpdateBounds(scale, next, resnap) || changed;
                    }
                }
            }
        }
    }
    if (changed) {
        ++paint_revision_;
    }
    OnLayout();
    return changed || moved;
}

/**
 * @brief Allow a public listener to consume an event before the default component behavior.
 * @param event Element-local pointer event.
 * @return True if this view handled the event.
 */
bool Element::DispatchPointer(const PointerEvent& event) {
    /*
     * Retain the active listener if it replaces itself during dispatch.
     */
    const auto handler = pointer_handler_;
    return (handler && (*handler)(event)) || OnPointer(event);
}

/**
 * @brief Advance visible time-dependent content in the current frame.
 * @param timestamp Monotonic UI frame time.
 * @param paced Paced.
 * @param displayTick Display tick.
 * @return True if another native frame is requested.
 */
bool Element::AdvanceFrame(Window::Clock::time_point timestamp, bool paced, bool displayTick) {
    if (frame_sources_ == 0 || !IsPresented()) {
        return false;
    }

    /*
     * A collapsed element can own the animation that reopens it. Leave drawing
     * callbacks dormant until it has a drawable area again.
     */
    if (bounds_.isEmpty()) {
        return animations_ && animations_->active_ != 0 && AdvanceAnimations(timestamp, paced);
    }
    const bool properties =
        animations_ && animations_->active_ != 0 && AdvanceAnimations(timestamp, paced);
    const bool transition = state_transition_ && state_transition_->running_ &&
                            AdvanceStateTransition(timestamp, paced);
    const bool content = automatic_frame_ && OnFrame(timestamp);
    const bool sample  = displayTick && animation_loop_;
    if (sample) {
        const auto loop = animation_loop_;
        if (!loop->start_) {
            loop->start_ = timestamp;
        }
        loop->update_(std::chrono::duration<double>(timestamp - *loop->start_).count());

        /*
         * This paint is already scheduled. Refresh private retained layers, including
         * CanvasView and NerionView, without scheduling another paint behind this one.
         */
        OnContentInvalidated();
    }
    if (sample || content || frame_animated_) {
        MarkPaintDirty();
    }
    frame_animated_       = content;
    bool       more       = properties || transition || content || (animation_loop_ && paced);
    const auto ownSources = static_cast<std::size_t>(automatic_frame_) +
                            static_cast<bool>(animation_loop_) +
                            (animations_ && animations_->active_ != 0) +
                            (state_transition_ && state_transition_->running_);
    if (frame_sources_ == ownSources) {
        return more;
    }
    const auto children = children_;
    if (!children) {
        return more;
    }
    if (const auto active = children->layout_order_) {
        for (const auto& child : *active) {
            if (child->frame_sources_ != 0 && child->parent_ == this) {
                more = child->AdvanceFrame(timestamp, paced, displayTick) || more;
            }
        }
        return more;
    }

    const auto& order   = children->order_;
    std::size_t next    = 0;
    const auto  advance = [&](std::size_t index) {
        const auto& child = order[index];
        if (child->frame_sources_ != 0 && child->parent_ == this) {
            more = child->AdvanceFrame(timestamp, paced, displayTick) || more;
        }
    };

    /*
     * Dense branches are cheaper to traverse in place. The subtree source count bounds the
     * number of direct child candidates without scanning the children to estimate sparsity.
     */
    constexpr std::size_t kMinimumIndexedChildren = 32;
    constexpr std::size_t kSparseDivisor          = 8;
    const auto            descendantSources       = frame_sources_ - ownSources;
    if (order.size() >= kMinimumIndexedChildren &&
        descendantSources <= order.size() / kSparseDivisor) {
        if (!children->frame_indices_) {
            auto active = std::make_shared<std::vector<std::size_t>>();
            active->reserve(descendantSources);
            for (std::size_t index = 0; index < order.size(); ++index) {
                if (order[index]->frame_sources_ != 0) {
                    active->push_back(index);
                }
            }
            children->frame_indices_ = std::move(active);
        }
        const auto snapshot = children->frame_indices_;
        for (const auto index : *snapshot) {
            advance(index);
            if (children != children_ || children->frame_indices_ != snapshot) {
                /*
                 * A callback can awaken a later sibling. Continue in the original tree order
                 * with the same live eligibility checks as a dense traversal.
                 */
                next = index + 1;
                break;
            }
        }
        if (next == 0) {
            return more;
        }
    }
    for (; next < order.size(); ++next) {
        advance(next);
    }
    return more;
}
}
