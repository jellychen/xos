/**
 * @file wayland-window.cc
 * @brief Implements xdg-shell configuration and EGL or shared-memory presentation.
 */

#include "wayland-window.h"
#include "layer-shell.h"

#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
#include "../wpe-web-view.h"
#endif

#include "fractional-scale.h"
#include "frame-timestamp.h"
#include "wayland-clipboard.h"

#include "shm-buffer.h"
#include "text-input.h"
#include "wayland-connection.h"
#include "xdg-activation.h"
#include "xdg-shell.h"
#include "../egl-renderer.h"
#include "../vulkan-surfaces.h"
#include "../../../pointer-event.h"
#include "common/functional/scope-exit.h"
#include "../../../window-options.h"

#include "include/core/SkPixmap.h"

#include <algorithm>
#include <span>
#include <utility>
#include <wayland-egl.h>

namespace XOS::UI::Detail {

#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
/**
 * @brief Create a WPE browser in this window's client scene.
 * @param ready Callback on the UI thread once creation completes.
 * @return Owned browser, or null if the window closed or WPE is unavailable.
 */
std::shared_ptr<NativeWebView> WaylandWindow::CreateNativeWebView(
    NativeWebView::ReadyCallback ready) {
    return IsClosed() ? nullptr
                      : CreateWpeWebView(
                            std::move(ready), egl_ ? egl_->GetActiveDisplay() : EGL_NO_DISPLAY);
}
#endif

/**
 * @brief Create and commit an empty xdg-shell surface to request its initial configure.
 * @param backend Borrowed native Wayland runtime.
 * @param options Initial client dimensions, title and behavior.
 */
WaylandWindow::WaylandWindow(WaylandConnection& backend, const WindowOptions& options)
    : Window(options),
      backend_(backend),
#if defined(NXR_UI_VULKAN)
      try_vulkan_(GetRequestedRenderMode() == RenderMode::GPU),
#endif
      egl_candidates_(GetRequestedRenderMode() == RenderMode::GPU ? 2 : 0),
      width_(options.width_),
      height_(options.height_),
      normal_width_(options.width_),
      normal_height_(options.height_),
      resizable_(options.resizable_),
      wants_decorations_(options.custom_title_bar_ || (!options.borderless_ && !options.layered_)) {
    SetNativeKeyboardFocus(false);
    surface_ = wl_compositor_create_surface(backend_.GetCompositor());
    if (!surface_) {
        return;
    }
    static const wl_surface_listener kSurfaceListener = [] {
        wl_surface_listener listener{};
        listener.enter = OnEnter;
        listener.leave = OnLeave;
        return listener;
    }();
    wl_surface_add_listener(surface_, &kSurfaceListener, this);
    UpdateBackdrop();
    const auto scaleManager = backend_.GetFractionalScaleManager();
    const auto viewporter   = backend_.GetViewporter();
    if (scaleManager && viewporter) {
        viewport_ = WaylandScaling::CreateViewport(viewporter, surface_);
        if (viewport_) {
            static void (*kScaleListener[])(void) = {
                reinterpret_cast<void (*)(void)>(OnPreferredScale),
            };
            fractional_scale_ =
                WaylandScaling::ObserveScale(scaleManager, surface_, kScaleListener, this);
            if (!fractional_scale_) {
                WaylandScaling::Destroy(std::exchange(viewport_, nullptr));
            }
        }
    }
    const bool palette = !IsFocusable() && !options.popup_placement_;

    /*
     * An xdg_toplevel cannot promise never to take focus. Do not silently
     * turn a nonactivating palette into a regular keyboard recipient.
     */
    auto*      manager        = backend_.GetLayerShell();
    const bool positionedTool = options.anchor_ && options.tool_window_ && !options.modal_;
    if (palette && !manager) {
        return;
    }
    if (positionedTool && IsFocusable() && (!manager || wl_proxy_get_version(manager) < 4)) {
        return;
    }
    if ((positionedTool || palette || GetRequestedRenderMode() == RenderMode::EXTERNAL) &&
        manager) {
        overlay_ = LayerShell::Create(backend_.GetLayerShell(), surface_, options.always_on_top_);
        if (!overlay_) {
            return;
        }
        static void (*listeners[])(void) = {
            reinterpret_cast<void (*)(void)>(+[](void*         data,
                                                 wl_proxy*     role,
                                                 std::uint32_t serial,
                                                 std::uint32_t width,
                                                 std::uint32_t height) {
                auto& self = *static_cast<WaylandWindow*>(data);
                LayerShell::Acknowledge(role, serial);
                if (width) {
                    self.width_ = static_cast<int>(width);
                }
                if (height) {
                    self.height_ = static_cast<int>(height);
                }
                self.configured_           = true;
                self.needs_geometry_frame_ = true;
                self.RequestGeometryFrame();
            }),
            reinterpret_cast<void (*)(void)>(+[](void* data, wl_proxy*) {
                static_cast<void>(static_cast<WaylandWindow*>(data)->RequestClose());
            })};
        wl_proxy_add_listener(overlay_, listeners, this);
        if (positionedTool && IsFocusable()) {
            LayerShell::EnableOnDemandFocus(overlay_);
        }
        LayerShell::Place(overlay_, width_, height_, 0, 0);
        if (options.anchor_ || palette) {
            compositor_anchored_ = true;
            LayerShell::Anchor(
                overlay_, static_cast<unsigned>(options.anchor_.value_or(WindowAnchor::CENTER)));
        }
        wl_surface_commit(surface_);
        return;
    }
    shell_surface_ = XdgShell::CreateSurface(backend_.GetShell(), surface_);
    if (!shell_surface_) {
        return;
    }
    static void (*kConfigureListener[])(void) = {reinterpret_cast<void (*)(void)>(OnConfigure)};
    wl_proxy_add_listener(shell_surface_, kConfigureListener, this);
    if (options.popup_placement_) {
        const auto parent = std::dynamic_pointer_cast<WaylandWindow>(options.owner_);
        if (!parent || !parent->SupportsNativeToolPopup()) {
            return;
        }
        popup_ = XdgShell::CreatePopup(
            backend_.GetShell(), shell_surface_, parent->shell_surface_, *options.popup_placement_);
        if (!popup_) {
            return;
        }
        static void (*kPopupListener[])(void) = {
            reinterpret_cast<void (*)(void)>(OnPopupConfigure),
            reinterpret_cast<void (*)(void)>(OnPopupDone),
            reinterpret_cast<void (*)(void)>(+[](void*, wl_proxy*, std::uint32_t) {}),
        };
        wl_proxy_add_listener(popup_, kPopupListener, this);
        popup_placement_ = options.popup_placement_;
        scale_           = parent->scale_;
        wl_surface_commit(surface_);
        return;
    }
    toplevel_ = XdgShell::CreateToplevel(shell_surface_);
    if (!toplevel_) {
        return;
    }
    static void (*kToplevelListener[])(void) = {
        reinterpret_cast<void (*)(void)>(OnToplevelConfigure),
        reinterpret_cast<void (*)(void)>(OnClose),
    };
    wl_proxy_add_listener(toplevel_, kToplevelListener, this);
    SetNativeTitle(options.title_);
    XdgShell::SetAppId(toplevel_, "nxr-ui");
    if (auto owner = std::dynamic_pointer_cast<WaylandWindow>(options.owner_)) {
        XdgShell::SetParent(toplevel_, owner->toplevel_);
        if (options.modal_ && owner->toplevel_) {
            modal_dialog_ = XdgShell::CreateModalDialog(backend_.GetDialogManager(), toplevel_);
        }
    }
    static void (*kDecorationListener[])(void) = {
        reinterpret_cast<void (*)(void)>(OnDecoration),
    };
    decoration_ = XdgShell::RequestDecoration(
        backend_.GetDecorationManager(),
        toplevel_,
        options.borderless_ || options.layered_ || !HasCaptionButtons(),
        kDecorationListener,
        this);
    SetClientTitleBarRequired(options.custom_title_bar_ || (wants_decorations_ && !decoration_));
    XdgShell::SetSizeLimits(
        toplevel_,
        options.resizable_ ? options.min_width_ : width_,
        options.resizable_ ? options.min_height_ : height_,
        options.resizable_ ? options.max_width_ : width_,
        options.resizable_ ? options.max_height_ : height_);

    wl_surface_commit(surface_);
}

/**
 * @brief Release the native role objects in reverse order.
 */
WaylandWindow::~WaylandWindow() {
    DestroyNative();
}

/**
 * @brief Check whether a toplevel was created.
 * @return True for a valid native role.
 */
bool WaylandWindow::IsValid() const noexcept {
    return overlay_ || toplevel_ || popup_;
}

/**
 * @brief Check whether the mapped toplevel can own a repositionable compositor popup.
 * @return True when the installed xdg-shell version supports the required lifecycle.
 */
bool WaylandWindow::SupportsNativeToolPopup() const noexcept {
    return (toplevel_ || popup_) && mapped_ && wl_proxy_get_version(shell_surface_) >= 3;
}

/**
 * @brief Reposition a menu only after the first surface commit and only when its anchor changes.
 * @param owner Parent Wayland window originally assigned to the native role.
 * @param placement New owner-relative geometry.
 * @return True when retained or forwarded to the compositor.
 */
bool WaylandWindow::PositionNativeToolPopup(Window& owner, const ToolPopupPlacement& placement) {
    if (!popup_ || GetOwner().get() != &owner) {
        return false;
    }
    if (!mapped_ || (popup_placement_ && popup_placement_->anchor_ == placement.anchor_ &&
                     popup_placement_->size_ == placement.size_ &&
                     popup_placement_->align_right_ == placement.align_right_ &&
                     popup_placement_->beside_ == placement.beside_)) {
        return true;
    }
    if (!XdgShell::RepositionPopup(backend_.GetShell(), popup_, placement, ++reposition_token_)) {
        return false;
    }
    popup_placement_ = placement;
    return true;
}

/**
 * @brief Unmap and retire the popup role before another can be put on the compositor stack.
 */
void WaylandWindow::DismissNativeToolPopup() noexcept {
    XdgShell::Destroy(std::exchange(popup_, nullptr));
}

/**
 * @brief Use the compositor-chosen popup size on the corresponding xdg_surface transaction.
 * @param data Borrowed window wrapper.
 * @param popup Proxy carrying this geometry.
 * @param x Applied screen-independent horizontal position.
 * @param y Applied screen-independent vertical position.
 * @param width Logical width chosen by the compositor.
 * @param height Logical height chosen by the compositor.
 */
void WaylandWindow::OnPopupConfigure(
    void*     data,
    wl_proxy* popup,
    int       x,
    int       y,
    int       width,
    int       height) {
    static_cast<void>(popup);
    static_cast<void>(x);
    static_cast<void>(y);
    auto& self              = *static_cast<WaylandWindow*>(data);
    self.pending_configure_ = ToplevelConfiguration{width, height, false};
}

/**
 * @brief Close when the compositor dismisses the transient surface.
 * @param data Borrowed window wrapper.
 * @param popup Role carrying the dismissal.
 */
void WaylandWindow::OnPopupDone(void* data, wl_proxy* popup) {
    static_cast<void>(popup);
    auto& self = *static_cast<WaylandWindow*>(data);
    self.Close();
    if (const auto owner = self.GetOwner()) {
        owner->RequestFrame();
    }
}

/**
 * @brief Forward normalized Wayland input.
 * @param event Window-local logical event.
 * @param serial Compositor serial for the primary press.
 */
void WaylandWindow::ForwardPointer(PointerEvent event, std::uint32_t serial) {
    event.control_ = event.toggle_selection_;
    if (event.button_ != PointerEvent::Button::PRIMARY) {
        if (DispatchAuxiliaryButton(event) || event.type_ == PointerEvent::Type::UP ||
            event.button_ == PointerEvent::Button::MIDDLE) {
            return;
        }
        event.type_ = PointerEvent::Type::CONTEXT_MENU;
    }
    if (serial && !IsClosed() && !IsInputBlocked()) {
        backend_.RecordActivationInput(surface_, serial);
    }
    if (event.type_ == PointerEvent::Type::DOWN && !IsClosed() && !IsInputBlocked() &&
        ResizeFromEdge(event, serial)) {
        return;
    }

    /*
     * Only a live primary button can authorize a later compositor handoff.
     */
    if (event.type_ == PointerEvent::Type::DOWN) {
        drag_serial_ = serial;
    } else if (event.type_ == PointerEvent::Type::UP || event.type_ == PointerEvent::Type::CANCEL) {
        drag_serial_ = 0;
    }
    const auto             previous = std::exchange(move_serial_, serial);
    XOS::Common::ScopeExit restore([&]() noexcept { move_serial_ = previous; });
    DispatchPointer(event);
}

/**
 * @brief Forward Wayland text input to the focused window client.
 * @param event Translated input.
 * @return True if consumed.
 */
bool WaylandWindow::ForwardTextInput(const TextInputEvent& event) {
    return DispatchTextInput(event);
}

/**
 * @brief Dispatch Wayland key identity without translating it into a text command.
 * @param event Physical key and current layout metadata.
 * @return True if consumed by the scene.
 */
bool WaylandWindow::ForwardKeyInput(const KeyEvent& event) {
    return DispatchKeyInput(event);
}

/**
 * @brief Make compositor focus available to the hosted editor.
 * @param focused True when the window receives keyboard focus.
 */
void WaylandWindow::OnKeyboardFocusChanged(bool focused) noexcept {
    SetNativeKeyboardFocus(focused);
}

/**
 * @brief Return the view editor state for protocol context and candidate placement.
 * @param query Requested text and candidate geometry.
 * @return Current editor state.
 */
TextInputState WaylandWindow::GetEditorState(TextInputQuery query) const {
    return QueryTextInput(query);
}

/**
 * @brief Stop hover-style resolution after a compositor leave event.
 */
void WaylandWindow::ForwardPointerLeave() {
    DispatchPointerLeave();
}

/**
 * @brief Share the requested client cursor with the active pointer seat.
 * @param cursor Portable shape and optional custom image.
 */
void WaylandWindow::SetNativeCursor(const Cursor& cursor) {
    backend_.SetPointerCursor(this, cursor);
}

/**
 * @brief Query toplevel dragging independently of normal xdg move support.
 * @return Whether the seat can keep a top-level window beneath a drag.
 */
bool WaylandWindow::SupportsSurfaceDrag() const noexcept {
    return toplevel_ && backend_.Clipboard().CanCarryWindow();
}

/**
 * @brief Pass the original surface and press to the shared seat data device.
 * @param moving Optional application window attached to the local drag source.
 * @param grip Pointer hotspot in surface points.
 * @param handler Observer retained only for this drag.
 * @return True if the press was consumed.
 */
bool WaylandWindow::BeginSurfaceDrag(Window* moving, SkPoint grip, SurfaceDragHandler handler) {
    auto* other = dynamic_cast<WaylandWindow*>(moving);
    if (!surface_ || !drag_serial_ || IsInputBlocked() ||
        (moving && (!other || !other->toplevel_ || &other->backend_ != &backend_))) {
        return false;
    }
    if (!backend_.Clipboard().BeginDrag(
            surface_, drag_serial_, other ? other->toplevel_ : nullptr, grip, std::move(handler))) {
        return false;
    }
    drag_serial_ = 0;
    return true;
}

/**
 * @brief Hand the current implicit pointer grab to the Wayland compositor.
 * @return True when the move request was sent for a valid seat and press.
 */
bool WaylandWindow::BeginNativeMove() {
    if (auto* seat = backend_.GetSeat(); toplevel_ && seat && move_serial_) {
        XdgShell::Move(toplevel_, seat, move_serial_);
        return true;
    }
    return false;
}

/**
 * @brief Record genuine seat input for clipboard and window activation.
 * @param serial Compositor-issued keyboard serial.
 */
void WaylandWindow::RecordKeyboardSerial(std::uint32_t serial) noexcept {
    backend_.Clipboard().SetSerial(serial);
    backend_.RecordActivationInput(surface_, serial);
}

/**
 * @brief Set plain text using the seat's latest input event.
 * @param text Validated UTF-16 clipboard content.
 * @return True when submitted.
 */
bool WaylandWindow::SetNativeClipboardText(std::u16string_view text) {
    return backend_.Clipboard().SetText(text);
}

/**
 * @brief Register a one-shot asynchronous Wayland clipboard receiver.
 * @param callback Owned result callback.
 * @return True for an accepted read.
 */
bool WaylandWindow::RequestNativeClipboardText(ClipboardTextCallback callback) {
    return backend_.Clipboard().RequestText(std::move(callback));
}

/**
 * @brief Request surrounding text only when the seat can submit it to the compositor.
 * @return Bounded or metadata context for the active input path.
 */
TextInputQuery WaylandWindow::GetTextInputUpdateQuery() const noexcept {
    return backend_.GetTextInput().NeedsEditorContext(this) ? TextInputQuery::VISIBLE_SURROUNDING
                                                            : TextInputQuery::SUMMARY;
}

/**
 * @brief Forward updated editor context to the seat input adapter.
 * @param state Portable current editor state.
 */
void WaylandWindow::UpdateNativeTextInput(const TextInputState& state) {
    backend_.GetTextInput().Update(this, state);
}

/**
 * @brief Select the highest participating output scale.
 * @param removed Output removed from the registry, if any.
 */
void WaylandWindow::UpdateOutputs(wl_output* removed) {
    if (removed) {
        outputs_.erase(removed);
    }
    int                 scale    = 1;
    float               rate     = 0;
    std::uint64_t       selected = 0;
    std::pair<int, int> origin{};
    for (auto* native : outputs_) {
        const auto output = backend_.GetOutput(native);
        if (output.scale_ > scale || (output.scale_ == scale && output.refresh_hz_ >= rate)) {
            selected = output.id_;
            origin   = {output.x_, output.y_};
            rate  = output.scale_ > scale ? output.refresh_hz_ : std::max(rate, output.refresh_hz_);
            scale = static_cast<int>(output.scale_);
        }
    }
    if (overlay_ && compositor_anchored_ && selected) {
        for (auto* native : outputs_) {
            const auto screen = backend_.GetOutput(native);
            if (screen.id_ != selected || screen.width_ < 1 || screen.height_ < 1) {
                continue;
            }
            if (width_ > screen.width_ || height_ > screen.height_) {
                static_cast<void>(SetClientSize(
                    std::min(width_, screen.width_), std::min(height_, screen.height_)));
            }
            break;
        }
    }
    const bool moved         = std::exchange(output_origin_, origin) != origin;
    const bool outputChanged = std::exchange(output_id_, selected) != selected;
    const bool scaleChanged  = std::exchange(scale_, scale) != scale;
    const bool rateChanged   = std::exchange(refresh_hz_, rate) != rate;
    if (scaleChanged && !preferred_scale_) {
        needs_geometry_frame_ = true;
        RequestGeometryFrame();
    } else if (rateChanged || outputChanged || moved) {
        NotifyDesktopPlacementChanged();
        RequestFrame();
    }
}

/**
 * @brief Let the compositor handle frame input when it owns the visible decorations.
 * @param data Borrowed window instance.
 * @param decoration Proxy that delivered the new mode.
 * @param mode Wire decoration mode.
 */
void WaylandWindow::OnDecoration(void* data, wl_proxy* decoration, std::uint32_t mode) {
    static_cast<void>(decoration);
    constexpr std::uint32_t kServerSide                            = 2;
    static_cast<WaylandWindow*>(data)->pending_server_decorations_ = mode == kServerSide;
}

/**
 * @brief Delegate a press in the borderless client edge to the native resize operation.
 * @param event Window-local primary pointer press.
 * @param serial Compositor serial for that press.
 * @return True when an edge resize was requested.
 */
bool WaylandWindow::ResizeFromEdge(PointerEvent event, std::uint32_t serial) {
    if (!toplevel_ || !serial || !resizable_ || server_decorations_ || constrained_) {
        return false;
    }
    auto* seat = backend_.GetSeat();
    if (!seat || event.x_ < 0 || event.y_ < 0 || event.x_ >= width_ || event.y_ >= height_) {
        return false;
    }
    constexpr float         kResizeBorder = 6;
    constexpr std::uint32_t kTop          = 1;
    constexpr std::uint32_t kBottom       = 2;
    constexpr std::uint32_t kLeft         = 4;
    constexpr std::uint32_t kRight        = 8;
    const auto              borderX       = std::min(kResizeBorder, width_ * 0.5f);
    const auto              borderY       = std::min(kResizeBorder, height_ * 0.5f);
    const auto              edges         = (event.x_ < borderX             ? kLeft
                                             : event.x_ >= width_ - borderX ? kRight
                                                                            : 0u) |
                       (event.y_ < borderY              ? kTop
                        : event.y_ >= height_ - borderY ? kBottom
                                                        : 0u);
    if (!edges) {
        return false;
    }
    XdgShell::Resize(toplevel_, seat, serial, edges);
    return true;
}

/**
 * @brief Stage the compositor's latest toplevel size and state.
 * @param data Borrowed WaylandWindow.
 * @param toplevel Native role carrying the event.
 * @param width Suggested logical width, or zero for client choice.
 * @param height Suggested logical height, or zero for client choice.
 * @param states Current toplevel states.
 */
void WaylandWindow::OnToplevelConfigure(
    void*     data,
    wl_proxy* toplevel,
    int       width,
    int       height,
    wl_array* states) {
    static_cast<void>(toplevel);

    /*
     * xdg_toplevel.state values for the two compositor-controlled geometries.
     */
    constexpr std::uint32_t kMaximized  = 1;
    constexpr std::uint32_t kFullscreen = 2;
    constexpr std::uint32_t kActivated  = 4;
    const std::span         stateValues(
        static_cast<const std::uint32_t*>(states->data), states->size / sizeof(std::uint32_t));
    const auto hasState = [&](std::uint32_t state) {
        return std::ranges::find(stateValues, state) != stateValues.end();
    };
    const bool maximized                                  = hasState(kMaximized);
    static_cast<WaylandWindow*>(data)->pending_configure_ = ToplevelConfiguration{
        width, height, maximized || hasState(kFullscreen), maximized, hasState(kActivated)};
}

/**
 * @brief Queue a close after the current Wayland dispatch.
 * @param data Borrowed WaylandWindow.
 * @param toplevel Native toplevel receiving the event.
 */
void WaylandWindow::OnClose(void* data, wl_proxy* toplevel) {
    static_cast<void>(toplevel);
    static_cast<void>(static_cast<WaylandWindow*>(data)->RequestClose());
}

/**
 * @brief Apply the toplevel state associated with this serial before rendering the new size.
 * @param data Borrowed WaylandWindow.
 * @param surface Native xdg_surface.
 * @param serial Configure serial.
 */
void WaylandWindow::OnConfigure(void* data, wl_proxy* surface, std::uint32_t serial) {
    auto&      self     = *static_cast<WaylandWindow*>(data);
    const auto retained = self.weak_from_this().lock();
    if (self.IsClosed()) {
        return;
    }
    if (const auto pending = std::exchange(self.pending_configure_, std::nullopt)) {
        const auto [width, height, constrained, maximized, activated] = *pending;
        self.constrained_                                             = constrained;
        self.maximized_                                               = maximized;
        if (activated) {
            self.minimize_requested_ = false;
        }

        /*
         * On restore, a zero hint lets the client choose its last normal size.
         */
        const auto defaultWidth  = constrained ? self.width_ : self.normal_width_;
        const auto defaultHeight = constrained ? self.height_ : self.normal_height_;
        self.width_              = width > 0 ? width : defaultWidth;
        self.height_             = height > 0 ? height : defaultHeight;
        if (!constrained) {
            self.normal_width_  = self.width_;
            self.normal_height_ = self.height_;
        }
    }
    if (self.GetRequestedRenderMode() == RenderMode::EXTERNAL || self.frame_stalled_) {
        self.pending_ack_.reset();
        XdgShell::Acknowledge(surface, serial);
    } else {
        self.pending_ack_ = serial;
    }
    if (self.frame_stalled_) {
        /*
         * A compositor can wait for our ack before releasing a previous buffer.
         */
        wl_display_flush(self.backend_.GetNativeDisplay());
    }
    self.configured_           = true;
    self.needs_geometry_frame_ = true;

    /*
     * xdg_surface.configure does not replace the wl_surface or its frame callback.
     * A tick arriving just before a resize still drives the newly configured frame.
     */
    if (self.GetRequestedRenderMode() == RenderMode::EXTERNAL) {
        self.ResetVSync();
    }

    /*
     * The decoration configure applies with this xdg_surface configure.
     */
    if (const auto server = std::exchange(self.pending_server_decorations_, std::nullopt)) {
        self.server_decorations_ = *server;
    }
    self.SetClientTitleBarRequired(self.wants_decorations_ && !self.server_decorations_);
    if (self.IsClosed()) {
        return;
    }

    /*
     * Paint the latest size after dispatching this batch, including any buffer releases.
     */
    self.RequestGeometryFrame();
}

/**
 * @brief Track a newly intersecting output.
 * @param data Borrowed WaylandWindow.
 * @param surface Native surface.
 * @param output Output entered by the surface.
 */
void WaylandWindow::OnEnter(void* data, wl_surface* surface, wl_output* output) {
    static_cast<void>(surface);

    /*
     * A queued enter may reference an output removed by an earlier registry event.
     */
    if (!output) {
        return;
    }
    auto& self = *static_cast<WaylandWindow*>(data);
    self.outputs_.insert(output);
    self.UpdateOutputs();
}

/**
 * @brief Update the client when its surface leaves an output.
 * @param data Borrowed WaylandWindow.
 * @param surface Native surface.
 * @param output Output left by the surface.
 */
void WaylandWindow::OnLeave(void* data, wl_surface* surface, wl_output* output) {
    static_cast<void>(surface);
    static_cast<WaylandWindow*>(data)->UpdateOutputs(output);
}

/**
 * @brief Invalidate the buffer geometry independently of xdg-shell configure events.
 * @param data Borrowed window receiving the scale change.
 * @param proxy Per-surface scale endpoint.
 * @param scale Numerator in units of 1/120 logical-to-physical scale.
 */
void WaylandWindow::OnPreferredScale(void* data, wl_proxy* proxy, std::uint32_t scale) {
    auto& self = *static_cast<WaylandWindow*>(data);
    if (proxy != self.fractional_scale_ || !scale || self.IsClosed() ||
        self.preferred_scale_ == scale) {
        return;
    }
    self.preferred_scale_      = scale;
    self.needs_geometry_frame_ = true;
    self.RequestGeometryFrame();
}

/**
 * @brief Release the pending frame wait and consume its native callback.
 * @param data Borrowed window.
 * @param callback Native callback to destroy.
 * @param time Compositor timestamp, which can wrap and has an unspecified origin.
 */
void WaylandWindow::OnFrame(void* data, wl_callback* callback, std::uint32_t time) {
    auto& self = *static_cast<WaylandWindow*>(data);
    wl_callback_destroy(callback);
    self.frame_ = nullptr;
    self.SignalVSync({}, UpdateWaylandFrameTimestamp(self.compositor_frame_ms_, time));
}

/**
 * @brief Set the compositor-visible title.
 * @param title Borrowed UTF-8 bytes.
 */
void WaylandWindow::SetNativeTitle(std::string_view title) {
    if (toplevel_) {
        XdgShell::SetTitle(toplevel_, std::string(title).c_str());
    }
}

/**
 * @brief Borrow the presentation handle and current output from the exclusive window.
 * @return Native descriptor valid while the window is open, or an empty descriptor.
 */
NativeDrawable WaylandWindow::GetExternalDrawable() const noexcept {
    if (IsClosed() || !surface_ || GetRequestedRenderMode() != RenderMode::EXTERNAL) {
        return {};
    }
    NativeDrawable result{
        .kind_      = NativeDrawable::Kind::WAYLAND,
        .handle_    = surface_,
        .display_   = backend_.GetNativeDisplay(),
        .screen_id_ = output_id_};
    if (overlay_ && output_id_ && !compositor_anchored_) {
        result.position_ = std::pair{
            output_origin_.first + overlay_offset_.first,
            output_origin_.second + overlay_offset_.second};
    }
    return result;
}

/**
 * @brief Request a borderless client extent in logical units.
 * @param width Requested width in points.
 * @param height Requested height in points.
 * @return True when the native resize request was accepted.
 */
bool WaylandWindow::SetClientSize(int width, int height) {
    if (IsClosed() || (!toplevel_ && !overlay_) || width < 1 || height < 1 || width > 16384 ||
        height > 16384) {
        return false;
    }
    width_ = normal_width_ = width;
    height_ = normal_height_ = height;
    if (overlay_) {
        LayerShell::Place(overlay_, width, height, overlay_offset_.first, overlay_offset_.second);
    } else if (!resizable_) {
        XdgShell::SetSizeLimits(toplevel_, width, height, width, height);
    }
    needs_geometry_frame_ = true;
    RequestGeometryFrame();
    return true;
}

/**
 * @brief Apply persistent stacking to a window with a layer-shell role.
 * @param enabled Whether to use the overlay layer.
 * @return True when the layer request was submitted.
 */
bool WaylandWindow::SetNativeAlwaysOnTop(bool enabled) {
    if (!overlay_ || IsClosed()) {
        return false;
    }
    LayerShell::SetAbove(overlay_, enabled);
    wl_surface_commit(surface_);
    return true;
}

/**
 * @brief Apply a window anchor using the platform work area.
 * @param anchor Reference point or element for positioning.
 * @return True if the operation succeeds.
 */
bool WaylandWindow::PlaceNative(WindowAnchor anchor) {
    if (!overlay_ || !surface_) {
        return false;
    }
    compositor_anchored_ = true;
    overlay_offset_      = {};
    LayerShell::Anchor(overlay_, static_cast<unsigned>(anchor));
    wl_surface_commit(surface_);
    return true;
}

/**
 * @brief Position the top-left corner in this backend's desktop coordinate system.
 * @param x Left edge in desktop units.
 * @param y Top edge in desktop units.
 * @return True when the native shell accepts the requested origin.
 */
bool WaylandWindow::SetDesktopPosition(int x, int y) {
    if (!overlay_ || IsClosed()) {
        return false;
    }

    /*
     * A layer surface is assigned to one output by the compositor. Translate desktop units to
     * margins.
     */
    for (auto* output : outputs_) {
        const auto screen = backend_.GetOutput(output);
        if (screen.id_ != output_id_ || x < screen.x_ || y < screen.y_ ||
            std::int64_t(x) + width_ > std::int64_t(screen.x_) + screen.width_ ||
            std::int64_t(y) + height_ > std::int64_t(screen.y_) + screen.height_) {
            continue;
        }
        compositor_anchored_ = false;

        /*
         * Absolute desktop coordinates include panel reservations.
         */
        wl_proxy_marshal_flags(overlay_, 1, nullptr, 2, 0, 5u);
        wl_proxy_marshal_flags(overlay_, 2, nullptr, 2, 0, -1);
        overlay_offset_ = {x - screen.x_, y - screen.y_};
        LayerShell::Place(overlay_, width_, height_, overlay_offset_.first, overlay_offset_.second);
        wl_surface_commit(surface_);
        return true;
    }
    return false;
}

/**
 * @brief Determine the physical raster dimensions and current output scale.
 * @return Drawable metrics when buffers can be submitted.
 */
WindowMetrics WaylandWindow::GetNativeMetrics() const noexcept {
    if (!configured_ || frame_stalled_) {
        return {};
    }
    constexpr auto kUnit = WaylandScaling::kScaleUnit;
    const auto     units = preferred_scale_ ? preferred_scale_ : scale_ * kUnit;

    /*
     * Round positive logical extents to the nearest buffer pixel, with ties rounded up.
     */
    const auto toPixels = [units](int size) {
        return std::max<std::uint64_t>(
            1, (static_cast<std::uint64_t>(size) * units + kUnit / 2) / kUnit);
    };
    const auto width  = toPixels(width_);
    const auto height = toPixels(height_);
    if (width > 32767 || height > 32767) {
        return {};
    }
    return {
        static_cast<int>(width),
        static_cast<int>(height),
        static_cast<float>(units) / kUnit,
        refresh_hz_,
        static_cast<float>(width_),
        static_cast<float>(height_)};
}

/**
 * @brief Attach one frame callback to the next surface commit.
 * @return True when the compositor can receive the callback request.
 */
bool WaylandWindow::QueueFrameCallback() {
    frame_ = wl_surface_frame(surface_);
    if (!frame_) {
        return false;
    }
    static const wl_callback_listener kListener{OnFrame};
    wl_callback_add_listener(frame_, &kListener, this);
    return true;
}

/**
 * @brief Prepare the native surface before an external renderer presents a frame.
 */
void WaylandWindow::PrepareExternalFrame() noexcept {
    /*
     * A clock-only commit still carries the old buffer. Wait until the callback
     * batch has drained so only the newest viewport reaches the external producer.
     */
    if (needs_geometry_frame_) {
        ApplyBufferScale();
        needs_geometry_frame_ = false;
    }
}

/**
 * @brief Request a compositor frame after the surface has been mapped.
 * @return True when a compositor tick is pending.
 */
bool WaylandWindow::ArmVSync() {
    if (GetRequestedRenderMode() == RenderMode::EXTERNAL && configured_) {
        /*
         * A compositor may withhold frame callbacks until a surface has mapped. Commit a
         * transparent native buffer once; all scene rendering still requires a frame signal.
         */
        if (!mapped_) {
            const auto metrics = GetNativeMetrics();
            auto*      buffer  = PrepareBuffer(metrics.pixel_width_, metrics.pixel_height_);
            return buffer && CommitBuffer(buffer->ClearTransparent());
        }
    } else if (!mapped_ || (needs_geometry_frame_ && !frame_)) {
        return false;
    }
    if (!frame_) {
        if (!QueueFrameCallback()) {
            return false;
        }

        /*
         * An idle surface needs a commit to activate a standalone VSync request.
         */
        wl_surface_commit(surface_);
    }
    return true;
}

/**
 * @brief Query the native display clock for this drawable.
 * @return True while a native subscription is supported.
 */
bool WaylandWindow::HasNativeVSync() const noexcept {
    return overlay_ || toplevel_ || popup_;
}

/**
 * @brief Paint pending damage on the host work source because Wayland has no expose event.
 */
void WaylandWindow::ScheduleNativePaint() noexcept {
    PaintFromNativeCallback();
}

/**
 * @brief Refresh the compositor role after a registry or capability change.
 * @return True if the operation succeeds.
 */
bool WaylandWindow::UpdateBackdrop() {
    const auto state = GetBackdropState();
    if (!surface_ || state.requested_ == WindowBackdrop::NONE) {
        return false;
    }
    auto& effects = backend_.BackgroundEffects();
    if (effects.Provider() == state.provider_) {
        return false;
    }
    effects.Release(surface_, background_effect_, state.provider_);
    background_effect_ = effects.Create(backend_.GetCompositor(), surface_);
    SetNativeBackdrop(
        background_effect_ ? state.requested_ : WindowBackdrop::NONE, effects.Provider());
    return state.provider_ != GetBackdropState().provider_;
}

/**
 * @brief Select the frame surface established when the window was opened.
 * @param metrics Current drawable size.
 * @return Skia surface in the configured rendering mode.
 */
sk_sp<SkSurface> WaylandWindow::AcquireFrameSurface(WindowMetrics metrics) {
#if defined(NXR_UI_VULKAN)
    if (std::exchange(try_vulkan_, false)) {
        vulkan_ = CreateWaylandVulkan(backend_.GetNativeDisplay(), surface_, NeedsAlphaBuffers());
    }
    if (vulkan_) {
        if (auto frame = vulkan_->Acquire(metrics)) {
            return frame;
        }
        if (vulkan_->IsValid()) {
            RequestFrame();
            return {};
        }
        vulkan_.reset();
    }
#endif
    while (!egl_ && egl_candidates_) {
        const auto display = backend_.GetEglDisplay(--egl_candidates_ != 0);
        if (display.handle_ != EGL_NO_DISPLAY) {
            egl_window_ =
                wl_egl_window_create(surface_, metrics.pixel_width_, metrics.pixel_height_);
            if (egl_window_) {
                egl_size_ = SkISize::Make(metrics.pixel_width_, metrics.pixel_height_);
                egl_      = std::make_unique<EglRenderer>(
                    display, egl_window_, std::nullopt, NeedsAlphaBuffers(), false);
                if (!egl_->IsValid()) {
                    RetireEgl();
                }
            }
        }
    }
    if (egl_) {
        const auto size    = SkISize::Make(metrics.pixel_width_, metrics.pixel_height_);
        const bool resized = size != egl_size_;
        if (resized) {
            wl_egl_window_resize(egl_window_, size.width(), size.height(), 0, 0);
            egl_size_ = size;
        }
        if (auto surface = egl_->Acquire(metrics, false)) {
            return surface;
        }

        /*
         * Some EGL providers expose the old extent until a swap. A stale buffer
         * cannot be swapped to advance it. Reopen this provider at the new size
         * once before moving to another driver. A fresh window is already sized.
         */
        if (resized && egl_->IsValid()) {
            ++egl_candidates_;
        }
        RetireEgl();
        if (egl_candidates_) {
            RequestFrame();
            return {};
        }
    }

    /*
     * Skip layout and CPU drawing while all raster buffers are held by the compositor.
     */
    if (std::ranges::all_of(
            buffers_, [](const auto& buffer) { return buffer && buffer->IsBusy(); })) {
        /*
         * Do not wait for a buffer release while the compositor is waiting for our ack.
         */
        if (auto serial = std::exchange(pending_ack_, std::nullopt)) {
            XdgShell::Acknowledge(shell_surface_, *serial);
            wl_display_flush(backend_.GetNativeDisplay());
        }
        frame_stalled_ = true;
        return nullptr;
    }
    return Window::AcquireFrameSurface(metrics);
}

/**
 * @brief Restore the previous graphics context after committing the rendered buffer.
 */
void WaylandWindow::FinishFrameSurface() noexcept {
#if defined(NXR_UI_VULKAN)
    if (vulkan_) {
        vulkan_->Finish();
    }
#endif
    if (egl_) {
        egl_->Finish();
    }
}

/**
 * @brief Submit pixels from an available current-size shared buffer.
 * @param pixels Borrowed top-down Skia pixels to copy.
 * @return True after queuing a buffer attachment and surface commit.
 */
bool WaylandWindow::Present(const SkPixmap& pixels) {
    auto* buffer = PrepareBuffer(pixels.width(), pixels.height());
    return buffer && CommitBuffer(buffer->CopyPixels(pixels));
}

/**
 * @brief Submit the GPU back buffer or use the CPU bitmap transport.
 * @param surface Completed Skia frame.
 * @return True when a raster or GPU frame was committed.
 */
bool WaylandWindow::PresentFrameSurface(SkSurface& surface) {
    const auto target = GetNativeMetrics();
    if (surface.width() != target.pixel_width_ || surface.height() != target.pixel_height_) {
        RetryGeometryFrame();
        return false;
    }
    if (!surface.recordingContext()) {
        return Window::PresentFrameSurface(surface);
    }
    const auto revision = GetPlacementRevision();
    ApplyBufferScale();
    if (IsVSyncEnabled() && !frame_) {
        QueueFrameCallback();
    }

    /*
     * Both WSI implementations attach the GPU buffer and commit pending scale and callback state.
     */

#if defined(NXR_UI_VULKAN)
    const bool submitted = vulkan_ ? vulkan_->Present(surface) : egl_ && egl_->Swap(surface);
#else
    const bool submitted = egl_ && egl_->Swap(surface);
#endif
    if (submitted) {
        /*
         * A driver may dispatch a newer configure while swapping the old buffer.
         */
        if (revision == GetPlacementRevision()) {
            OnFrameCommitted();
            return true;
        }
        RetryGeometryFrame();
        return false;
    }

    /*
     * The GPU surface is still borrowed by the paint scope. Switch targets on the next frame.
     */
    RetryGeometryFrame();
    return false;
}

/**
 * @brief Find an idle pixel buffer and preserve its shared pool across size changes.
 * @param width Physical pixel width.
 * @param height Physical pixel height.
 * @return Borrowed initialized slot, or null while unavailable.
 */
ShmBuffer* WaylandWindow::PrepareBuffer(int width, int height) {
    auto slot = std::find_if(buffers_.begin(), buffers_.end(), [&](const auto& buffer) {
        return buffer && buffer->CanReuse(width, height);
    });
    if (slot != buffers_.end()) {
        return slot->get();
    }
    slot = std::find_if(buffers_.begin(), buffers_.end(), [](const auto& buffer) {
        return !buffer || !buffer->IsBusy();
    });
    if (slot == buffers_.end()) {
        /*
         * Wait for a wl_buffer.release before redrawing so a busy compositor cannot spin us.
         */
        frame_stalled_ = true;
        return nullptr;
    }
    if (!*slot) {
        *slot = std::make_unique<ShmBuffer>(
            backend_.GetShm(),
            width,
            height,
            [this] {
                if (std::exchange(frame_stalled_, false)) {
                    if (needs_geometry_frame_) {
                        RetryGeometryFrame();
                    } else {
                        RequestFrame();
                    }
                }
            },
            NeedsAlphaBuffers() ? WL_SHM_FORMAT_ARGB8888 : WL_SHM_FORMAT_XRGB8888);
        return (*slot)->CanReuse(width, height) ? slot->get() : nullptr;
    }
    return (*slot)->Resize(width, height) ? slot->get() : nullptr;
}

/**
 * @brief Commit the completed buffer and request the compositor's next display tick.
 * @param buffer Finished buffer ready for the current surface size.
 * @return True when queued.
 */
bool WaylandWindow::CommitBuffer(wl_buffer* buffer) {
    if (!buffer) {
        return false;
    }
    ApplyBufferScale();
    wl_surface_attach(surface_, buffer, 0, 0);
    wl_surface_damage(surface_, 0, 0, width_, height_);
    if (IsVSyncEnabled() && !frame_) {
        /*
         * Include the next tick in the buffer commit so the compositor can schedule both.
         */
        QueueFrameCallback();
    }
    wl_surface_commit(surface_);
    OnFrameCommitted();
    return true;
}

/**
 * @brief Apply pending scale state in the same commit that attaches the resized buffer.
 */
void WaylandWindow::ApplyBufferScale() {
    /*
     * Never associate a standalone clock commit with the next window size.
     */
    if (auto serial = std::exchange(pending_ack_, std::nullopt)) {
        XdgShell::Acknowledge(shell_surface_, *serial);
    }
    const auto bufferScale = preferred_scale_ ? 1 : scale_;
    if (std::exchange(queued_buffer_scale_, bufferScale) != bufferScale) {
        wl_surface_set_buffer_scale(surface_, bufferScale);
    }
    if (preferred_scale_) {
        const auto destination = SkISize::Make(width_, height_);
        if (std::exchange(queued_destination_, destination) != destination) {
            WaylandScaling::SetDestination(viewport_, width_, height_);
        }
    }
}

/**
 * @brief Complete mapping and geometry after the compositor accepts a buffer commit.
 */
void WaylandWindow::OnFrameCommitted() {
    if (needs_geometry_frame_ && mapped_) {
        /*
         * Send the matching buffer and viewport now. The connection pump handles
         * backpressure on POLLOUT without blocking input on a compositor round trip.
         */
        wl_display_flush(backend_.GetNativeDisplay());
    }
    const bool wasMapped = std::exchange(mapped_, true);
    if (!wasMapped && popup_) {
        if (const auto owner = GetOwner()) {
            owner->RequestFrame();
        }
    }
    needs_geometry_frame_ = false;
}

/**
 * @brief Release the graphics context and EGL surface before destroying their native window.
 */
void WaylandWindow::RetireEgl() noexcept {
    egl_.reset();
    if (egl_window_) {
        wl_egl_window_destroy(std::exchange(egl_window_, nullptr));
    }
}

/**
 * @brief Destroy frame listeners, buffers and native surface roles.
 */
void WaylandWindow::DestroyNative() noexcept {
#if defined(NXR_UI_VULKAN)
    vulkan_.reset();
#endif
    RetireEgl();
    if (!surface_) {
        return;
    }
    backend_.Unregister(this);
    backend_.BackgroundEffects().Release(
        surface_, std::exchange(background_effect_, nullptr), GetBackdropState().provider_);
    backend_.ForgetActivationInput(surface_);
    XdgActivation::DestroyToken(std::exchange(activation_token_, nullptr));
    if (frame_) {
        wl_callback_destroy(std::exchange(frame_, nullptr));
    }
    for (auto& buffer : buffers_) {
        buffer.reset();
    }
    LayerShell::Destroy(std::exchange(overlay_, nullptr));
    XdgShell::Destroy(std::exchange(decoration_, nullptr));
    XdgShell::Destroy(std::exchange(modal_dialog_, nullptr));
    DismissNativeToolPopup();
    XdgShell::Destroy(std::exchange(toplevel_, nullptr));
    XdgShell::Destroy(std::exchange(shell_surface_, nullptr));
    WaylandScaling::Destroy(std::exchange(fractional_scale_, nullptr));
    WaylandScaling::Destroy(std::exchange(viewport_, nullptr));
    wl_surface_destroy(std::exchange(surface_, nullptr));
}

/**
 * @brief Forward client caption buttons as xdg-shell state requests.
 * @param action Portable operation selected by the application.
 * @return True when the compositor request was queued.
 */
bool WaylandWindow::PerformNativeFrameAction(WindowFrameAction action) {
    if (overlay_) {
        return IsFocusable() &&
               (action == WindowFrameAction::BRING_TO_TOP ||
                action == WindowFrameAction::ACTIVATE) &&
               RequestActivation();
    }
    if (!toplevel_) {
        return false;
    }
    switch (action) {
    case WindowFrameAction::MINIMIZE:
        XdgShell::Minimize(toplevel_);
        minimize_requested_ = true;
        ReleaseTileCaches();
        return true;
    case WindowFrameAction::MAXIMIZE:
        if (minimize_requested_ && !RequestActivation()) {
            return false;
        }
        XdgShell::Maximize(toplevel_, true);
        return true;
    case WindowFrameAction::RESTORE:
        if (minimize_requested_) {
            return RequestActivation();
        }
        XdgShell::Maximize(toplevel_, false);
        return true;
    case WindowFrameAction::ACTIVATE: return RequestActivation();
    case WindowFrameAction::HIDE:     return false;
    case WindowFrameAction::TOGGLE_MAXIMIZE:
        XdgShell::Maximize(toplevel_, !maximized_);
        return true;
    case WindowFrameAction::BRING_TO_TOP: return RequestActivation();
    case WindowFrameAction::CLOSE:        return false;
    }
    return false;
}

/**
 * @brief Keep at most one activation request outstanding for this window.
 * @return True when a request is pending or was newly queued.
 */
bool WaylandWindow::RequestActivation() {
    if (!activation_token_) {
        static void (*kListener[])(void){reinterpret_cast<void (*)(void)>(OnActivationToken)};
        activation_token_ = backend_.RequestActivation(kListener, this);
    }
    return activation_token_ != nullptr;
}

/**
 * @brief Use the granted token only while the requesting window can receive input.
 * @param data Borrowed window that owns the request proxy.
 * @param proxy Completed token proxy.
 * @param token Compositor-issued token, borrowed during this callback.
 */
void WaylandWindow::OnActivationToken(void* data, wl_proxy* proxy, const char* token) {
    auto& self             = *static_cast<WaylandWindow*>(data);
    self.activation_token_ = nullptr;
    if (self.surface_ && token && *token && !self.IsClosed() && !self.IsInputBlocked()) {
        self.backend_.Activate(self.surface_, token);
    }
    XdgActivation::DestroyToken(proxy);
}

}
