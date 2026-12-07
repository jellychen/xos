/**
 * @file wayland-connection.cc
 * @brief Binds Wayland globals and integrates the display socket with UI deadlines.
 */

#include "wayland-connection.h"

#include "wayland-clipboard.h"

#include "wayland-window.h"
#include "text-input.h"
#include "shm-buffer.h"
#include "xdg-activation.h"
#include "xdg-shell.h"
#include "../backends.h"
#include "../../../pointer-event.h"
#include "../../../../../../common/thread/event-looper.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <EGL/eglext.h>

#include <algorithm>
#include <cerrno>
#include <poll.h>
#include <string_view>
#include <utility>
#include <wayland-cursor.h>

namespace XOS::UI::Detail {

/**
 * @brief Tracks the first advertised pointer seat and its focused surface.
 */
struct PointerState {
    /**
     * @brief Global identity for the active seat.
     */
    std::uint32_t seat_id_ = 0;

    /**
     * @brief Runtime used for creating the pointer's native cursor surface.
     */
    WaylandConnection* backend_ = nullptr;

    /**
     * @brief Borrowed editor adapter receiving keyboard capability changes.
     */
    WaylandTextInput* input_ = nullptr;

    /**
     * @brief True while the adapter owns this seat's keyboard.
     */
    bool has_keyboard_ = false;

    /**
     * @brief Owned seat capability proxy.
     */
    wl_seat* seat_ = nullptr;

    /**
     * @brief Owned primary pointer, created when the seat advertises it.
     */
    wl_pointer* pointer_ = nullptr;

    /**
     * @brief Borrowed toplevel under the pointer or active compositor grab.
     */
    WaylandWindow* target_ = nullptr;

    /**
     * @brief Latest event in the focused surface's logical coordinates.
     */
    PointerEvent position_;

    /**
     * @brief Scroll axes and their source accumulated until the native pointer frame.
     */
    PointerEvent pending_scroll_;

    /**
     * @brief Native cursor surface shared by windows on this pointer seat.
     */
    wl_surface* cursor_surface_ = nullptr;

    /**
     * @brief Reusable image buffer holding the cursor shape.
     */
    std::unique_ptr<ShmBuffer> cursor_buffer_;

    /**
     * @brief Buffer attachment retained for every pointer-enter event.
     */
    wl_buffer* cursor_pixels_ = nullptr;

    /**
     * @brief Latest compositor pointer-enter serial that authorizes cursor updates.
     */
    std::uint32_t cursor_serial_ = 0;

    /**
     * @brief Active cursor theme for this seat's standard pointer shapes.
     */
    wl_cursor_theme* cursor_theme_ = nullptr;

    /**
     * @brief Custom buffers held until their compositor release arrives.
     */
    std::vector<std::unique_ptr<ShmBuffer>> custom_buffers_;

    /**
     * @brief Style already attempted for the current pointer focus.
     */
    std::optional<Cursor> applied_cursor_;

    /**
     * @brief Release all seat resources before disconnecting.
     */
    ~PointerState() {
        ReleasePointer();
        if (cursor_surface_) {
            wl_surface_destroy(cursor_surface_);
        }
        cursor_buffer_.reset();
        if (cursor_theme_) {
            wl_cursor_theme_destroy(cursor_theme_);
        }
        if (seat_) {
            if (wl_seat_get_version(seat_) >= WL_SEAT_RELEASE_SINCE_VERSION) {
                wl_seat_release(seat_);
            } else {
                wl_seat_destroy(seat_);
            }
        }
    }

    /**
     * @brief Release the pointer proxy after capability loss or session teardown.
     */
    void ReleasePointer() {
        if (pointer_) {
            if (wl_pointer_get_version(pointer_) >= WL_POINTER_RELEASE_SINCE_VERSION) {
                wl_pointer_release(pointer_);
            } else {
                wl_pointer_destroy(pointer_);
            }
            pointer_ = nullptr;
        }
    }

    /**
     * @brief Attach a desktop arrow to the compositor cursor role.
     */
    void ShowFallbackCursor() {
        constexpr int kWidth  = 16;
        constexpr int kHeight = 24;
        if (!cursor_buffer_) {
            auto raster = SkSurfaces::Raster(
                SkImageInfo::Make(kWidth, kHeight, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
            if (!raster) {
                return;
            }
            constexpr SkPoint kArrow[]{
                { 1,  1},
                { 1, 18},
                { 5, 14},
                { 8, 21},
                {11, 20},
                { 8, 13},
                {14, 13},
            };
            const auto shape  = SkPath::Polygon(kArrow, true);
            auto*      canvas = raster->getCanvas();
            canvas->clear(SK_ColorTRANSPARENT);
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setStrokeWidth(1.5f);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setColor(SK_ColorBLACK);
            canvas->drawPath(shape, paint);
            paint.setStyle(SkPaint::kFill_Style);
            paint.setColor(SK_ColorWHITE);
            canvas->drawPath(shape, paint);

            auto buffer = std::make_unique<ShmBuffer>(
                backend_->GetShm(), kWidth, kHeight, [] {}, WL_SHM_FORMAT_ARGB8888);
            SkPixmap pixels;
            if (!raster->peekPixels(&pixels) || !(cursor_pixels_ = buffer->CopyPixels(pixels))) {
                return;
            }
            // The cursor pixels never change and can be reattached without writing to them.
            cursor_buffer_ = std::move(buffer);
        }
        AttachCursor(cursor_pixels_, 1, 1);
    }

    /**
     * @brief Attach an already allocated buffer with the latest pointer focus serial.
     * @param buffer Native cursor buffer.
     * @param hotX Horizontal hotspot in cursor-surface coordinates.
     * @param hotY Vertical hotspot in cursor-surface coordinates.
     */
    void AttachCursor(wl_buffer* buffer, int hotX, int hotY) {
        wl_pointer_set_cursor(pointer_, cursor_serial_, cursor_surface_, hotX, hotY);
        wl_surface_attach(cursor_surface_, buffer, 0, 0);
        wl_surface_damage(cursor_surface_, 0, 0, 256, 256);
        wl_surface_commit(cursor_surface_);
    }

    /**
     * @brief Map a CSS cursor to a theme entry or custom image while pointer focus is valid.
     * @param cursor Portable cursor style to display.
     */
    void ShowCursor(const Cursor& cursor) {
        if (!pointer_ || !target_ || applied_cursor_ == cursor) {
            return;
        }
        applied_cursor_ = cursor;
        if (!cursor_surface_) {
            cursor_surface_ = wl_compositor_create_surface(backend_->GetCompositor());
            if (!cursor_surface_) {
                applied_cursor_.reset();
                return;
            }
        }
        std::erase_if(custom_buffers_, [](const auto& buffer) { return !buffer->IsBusy(); });
        SkBitmap bitmap;
        if (custom_buffers_.size() < 8 && RasterizeCursor(cursor, bitmap)) {
            auto buffer = std::make_unique<ShmBuffer>(
                backend_->GetShm(), bitmap.width(), bitmap.height(), [] {}, WL_SHM_FORMAT_ARGB8888);
            if (auto* pixels = buffer->CopyPixels(bitmap.pixmap())) {
                custom_buffers_.push_back(std::move(buffer));
                AttachCursor(
                    pixels,
                    std::clamp(cursor.hot_x_, 0, bitmap.width() - 1),
                    std::clamp(cursor.hot_y_, 0, bitmap.height() - 1));
                return;
            }
        }
        if (cursor.shape_ == CursorKind::NONE) {
            wl_pointer_set_cursor(pointer_, cursor_serial_, nullptr, 0, 0);
            return;
        }
        if (!cursor_theme_) {
            cursor_theme_ = wl_cursor_theme_load(nullptr, 24, backend_->GetShm());
        }
        if (cursor_theme_) {
            const auto name        = cursor.shape_ == CursorKind::AUTO
                                         ? "default"
                                         : GetCursorKeyword(cursor.shape_).data();
            auto*      themeCursor = wl_cursor_theme_get_cursor(cursor_theme_, name);
            if (!themeCursor) {
                const auto legacy = cursor.shape_ == CursorKind::TEXT      ? "xterm"
                                    : cursor.shape_ == CursorKind::POINTER ? "hand2"
                                    : cursor.shape_ == CursorKind::WAIT    ? "watch"
                                                                           : "left_ptr";
                themeCursor       = wl_cursor_theme_get_cursor(cursor_theme_, legacy);
            }
            if (themeCursor && themeCursor->image_count > 0) {
                auto* image = themeCursor->images[0];
                if (auto* buffer = wl_cursor_image_get_buffer(image)) {
                    AttachCursor(buffer, image->hotspot_x, image->hotspot_y);
                    return;
                }
            }
        }
        ShowFallbackCursor();
    }

    /**
     * @brief Deliver a pointer action with the latest position and optional scroll offsets.
     * @param type Portable input kind.
     * @param dx Horizontal scroll in logical pixels.
     * @param dy Vertical scroll in logical pixels.
     * @param serial Compositor serial for an implicit pointer grab.
     */
    void Deliver(PointerEvent::Type type, float dx = 0, float dy = 0, std::uint32_t serial = 0) {
        if (target_) {
            auto event      = position_;
            event.type_     = type;
            event.scroll_x_ = dx;
            event.scroll_y_ = dy;
            target_->ForwardPointer(event, serial);
        }
    }

    /**
     * @brief Record the newly focused surface.
     * @param data Borrowed seat state.
     * @param pointer Native pointer.
     * @param serial Pointer focus serial.
     * @param surface Surface under the pointer.
     * @param x Native fixed-point horizontal coordinate.
     * @param y Native fixed-point vertical coordinate.
     */
    static void OnEnter(
        void*         data,
        wl_pointer*   pointer,
        std::uint32_t serial,
        wl_surface*   surface,
        wl_fixed_t    x,
        wl_fixed_t    y) {
        auto& self          = *static_cast<PointerState*>(data);
        self.target_        = static_cast<WaylandWindow*>(wl_surface_get_user_data(surface));
        self.cursor_serial_ = serial;
        self.applied_cursor_.reset();
        OnMotion(data, pointer, 0, x, y);
        if (self.target_) {
            self.ShowCursor(self.target_->GetCursor());
        }
    }

    /**
     * @brief Cancel any active pointer interaction before losing focus.
     * @param data Borrowed seat state.
     * @param pointer Native pointer.
     * @param serial Pointer focus serial.
     * @param surface Surface losing pointer focus.
     */
    static void
    OnLeave(void* data, wl_pointer* pointer, std::uint32_t serial, wl_surface* surface) {
        static_cast<void>(pointer);
        static_cast<void>(serial);
        static_cast<void>(surface);
        auto& self = *static_cast<PointerState*>(data);
        self.Deliver(PointerEvent::Type::CANCEL);
        if (self.target_) {
            self.target_->ForwardPointerLeave();
        }
        self.target_         = nullptr;
        self.pending_scroll_ = {};
        self.applied_cursor_.reset();
    }

    /**
     * @brief Update logical surface coordinates and forward motion.
     * @param data Borrowed seat state.
     * @param pointer Native pointer.
     * @param time Input timestamp in milliseconds.
     * @param x Native fixed-point horizontal coordinate.
     * @param y Native fixed-point vertical coordinate.
     */
    static void
    OnMotion(void* data, wl_pointer* pointer, std::uint32_t time, wl_fixed_t x, wl_fixed_t y) {
        static_cast<void>(pointer);
        static_cast<void>(time);
        auto& self        = *static_cast<PointerState*>(data);
        self.position_.x_ = static_cast<float>(wl_fixed_to_double(x));
        self.position_.y_ = static_cast<float>(wl_fixed_to_double(y));
        self.Deliver(PointerEvent::Type::MOVE);
    }

    /**
     * @brief Forward the primary mouse button.
     * @param data Borrowed seat state.
     * @param pointer Native pointer.
     * @param serial Pointer button serial.
     * @param time Input timestamp in milliseconds.
     * @param button Linux input button code.
     * @param state Native pressed or released state.
     */
    static void OnButton(
        void*         data,
        wl_pointer*   pointer,
        std::uint32_t serial,
        std::uint32_t time,
        std::uint32_t button,
        std::uint32_t state) {
        static_cast<void>(pointer);
        static_cast<void>(time);
        constexpr std::uint32_t kButtonLeft = 0x110;
        if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
            static_cast<PointerState*>(data)->backend_->Clipboard().SetSerial(serial);
        }
        if (button == kButtonLeft) {
            static_cast<PointerState*>(data)->Deliver(
                state == WL_POINTER_BUTTON_STATE_PRESSED ? PointerEvent::Type::DOWN
                                                         : PointerEvent::Type::UP,
                0,
                0,
                serial);
        }
    }

    /**
     * @brief Forward the pointer scroll axis in surface-local units.
     * @param data Borrowed seat state.
     * @param pointer Native pointer.
     * @param time Input timestamp in milliseconds.
     * @param axis Native horizontal or vertical axis.
     * @param value Native signed scroll distance.
     */
    static void OnAxis(
        void*         data,
        wl_pointer*   pointer,
        std::uint32_t time,
        std::uint32_t axis,
        wl_fixed_t    value) {
        static_cast<void>(time);
        auto&      self  = *static_cast<PointerState*>(data);
        const auto delta = static_cast<float>(wl_fixed_to_double(value));
        if (wl_pointer_get_version(pointer) < WL_POINTER_FRAME_SINCE_VERSION) {
            self.Deliver(
                PointerEvent::Type::SCROLL,
                axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL ? delta : 0,
                axis == WL_POINTER_AXIS_VERTICAL_SCROLL ? delta : 0);
            return;
        }
        if (axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
            self.pending_scroll_.scroll_x_ += delta;
        } else if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
            self.pending_scroll_.scroll_y_ += delta;
        }
    }

    /**
     * @brief Capture the source of the pending scroll frame.
     * @param data Borrowed seat state.
     * @param pointer Native pointer.
     * @param source Native wheel, finger or continuous input source.
     */
    static void OnAxisSource(void* data, wl_pointer* pointer, std::uint32_t source) {
        static_cast<void>(pointer);
        auto& scroll = static_cast<PointerState*>(data)->pending_scroll_;
        scroll.scroll_source_ =
            source == WL_POINTER_AXIS_SOURCE_WHEEL || source == WL_POINTER_AXIS_SOURCE_WHEEL_TILT
                ? PointerEvent::ScrollSource::WHEEL
                : PointerEvent::ScrollSource::PRECISE;
    }

    /**
     * @brief Infer a wheel source when the compositor only supplies discrete step metadata.
     * @param data Borrowed seat state.
     * @param pointer Native pointer.
     * @param axis Native input axis.
     * @param steps Discrete wheel steps accompanying the logical delta.
     */
    static void OnAxisDiscrete(void* data, wl_pointer* pointer, std::uint32_t axis, int steps) {
        static_cast<void>(pointer);
        static_cast<void>(axis);
        static_cast<void>(steps);
        auto& scroll = static_cast<PointerState*>(data)->pending_scroll_;
        if (scroll.scroll_source_ == PointerEvent::ScrollSource::UNSPECIFIED) {
            scroll.scroll_source_ = PointerEvent::ScrollSource::WHEEL;
        }
    }

    /**
     * @brief Deliver the accumulated, source-tagged scroll event for this pointer frame.
     * @param data Borrowed seat state.
     * @param pointer Native pointer.
     */
    static void OnPointerFrame(void* data, wl_pointer* pointer) {
        static_cast<void>(pointer);
        auto& self  = *static_cast<PointerState*>(data);
        auto  event = std::exchange(self.pending_scroll_, {});
        if (self.target_ && (event.scroll_x_ != 0 || event.scroll_y_ != 0)) {
            event.type_ = PointerEvent::Type::SCROLL;
            event.x_    = self.position_.x_;
            event.y_    = self.position_.y_;
            self.target_->ForwardPointer(event);
        }
    }

    /**
     * @brief Bind or release the pointer when the seat's capabilities change.
     * @param data Borrowed seat state.
     * @param seat Native seat.
     * @param capabilities Advertised device capabilities.
     */
    static void OnCapabilities(void* data, wl_seat* seat, std::uint32_t capabilities) {
        auto&      self     = *static_cast<PointerState*>(data);
        const bool keyboard = (capabilities & WL_SEAT_CAPABILITY_KEYBOARD) != 0;
        if (self.has_keyboard_ != keyboard) {
            auto* native       = keyboard ? wl_seat_get_keyboard(seat) : nullptr;
            self.has_keyboard_ = native != nullptr;
            self.input_->SetKeyboard(native);
        }
        if ((capabilities & WL_SEAT_CAPABILITY_POINTER) && !self.pointer_) {
            self.pointer_ = wl_seat_get_pointer(seat);
            if (self.pointer_) {
                static const wl_pointer_listener kListener = [] {
                    wl_pointer_listener listener{};
                    listener.enter       = OnEnter;
                    listener.leave       = OnLeave;
                    listener.motion      = OnMotion;
                    listener.button      = OnButton;
                    listener.axis        = OnAxis;
                    listener.frame       = OnPointerFrame;
                    listener.axis_source = OnAxisSource;
                    listener.axis_stop   = [](void*, wl_pointer*, std::uint32_t, std::uint32_t) {};
                    listener.axis_discrete = OnAxisDiscrete;
                    return listener;
                }();
                wl_pointer_add_listener(self.pointer_, &kListener, &self);
            }
        } else if (!(capabilities & WL_SEAT_CAPABILITY_POINTER)) {
            self.Deliver(PointerEvent::Type::CANCEL);
            self.target_ = nullptr;
            self.ReleasePointer();
        }
    }

    /**
     * @brief Receive the seat label required by the v2 protocol.
     * @param data Borrowed seat state.
     * @param seat Native seat.
     * @param name Compositor-provided label.
     */
    static void OnName(void* data, wl_seat* seat, const char* name) {
        static_cast<void>(data);
        static_cast<void>(seat);
        static_cast<void>(name);
    }
};

/**
 * @brief Bind the registry and read the initial output and seat state.
 * @param display Owned Wayland display.
 */
WaylandConnection::WaylandConnection(wl_display* display)
    : display_(display),
      input_(std::make_unique<WaylandTextInput>()),
      clipboard_(std::make_unique<WaylandClipboard>()) {
    registry_ = wl_display_get_registry(display_);
    if (registry_) {
        static const wl_registry_listener kListener{OnGlobal, OnRemove};
        wl_registry_add_listener(registry_, &kListener, this);
        connected_ = wl_display_roundtrip(display_) >= 0 && wl_display_roundtrip(display_) >= 0;
    }
}

/**
 * @brief Destroy every bound global before disconnecting.
 */
WaylandConnection::~WaylandConnection() {
    if (egl_display_ != EGL_NO_DISPLAY) {
        eglTerminate(egl_display_);
    }
    clipboard_.reset();
    input_.reset();
    pointer_.reset();
    for (auto& [id, output] : outputs_) {
        wl_output_destroy(output.proxy_);
    }
    XdgShell::Destroy(decoration_manager_);
    XdgShell::Destroy(activation_manager_);
    XdgShell::Destroy(shell_);
    if (shm_) {
        wl_shm_destroy(shm_);
    }
    if (compositor_) {
        wl_compositor_destroy(compositor_);
    }
    if (registry_) {
        wl_registry_destroy(registry_);
    }
    wl_display_flush(display_);
    wl_display_disconnect(display_);
}

/**
 * @brief Check the set of globals required to show desktop windows.
 * @return True when the compositor supports shared-memory xdg-shell windows.
 */
bool WaylandConnection::IsValid() const noexcept {
    return connected_ && compositor_ && shm_ && shell_;
}

/**
 * @brief Probe the graphics driver on the compositor's native Wayland connection.
 * @return Initialized EGL display, or EGL_NO_DISPLAY if pixel damage or EGL is unavailable.
 */
EGLDisplay WaylandConnection::GetEglDisplay() noexcept {
    if (!egl_probed_) {
        egl_probed_ = true;
        // Keep buffer damage in physical coordinates through output scale changes.
        if (wl_compositor_get_version(compositor_) >= WL_SURFACE_DAMAGE_BUFFER_SINCE_VERSION) {
            const auto display = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, display_, nullptr);
            if (display != EGL_NO_DISPLAY && eglInitialize(display, nullptr, nullptr)) {
                egl_display_ = display;
            }
        }
    }
    return egl_display_;
}

/**
 * @brief Report the selected Linux connection.
 * @return Wayland backend kind.
 */
BackendKind WaylandConnection::GetKind() const noexcept {
    return BackendKind::WAYLAND;
}

/**
 * @brief Enumerate the outputs announced by the compositor.
 * @return Snapshots of the current output modes and logical extents.
 */
std::vector<Screen> WaylandConnection::GetScreens() const {
    std::vector<Screen> screens;
    screens.reserve(outputs_.size());
    for (const auto& [id, output] : outputs_) {
        screens.push_back(GetOutput(output.proxy_));
    }
    return screens;
}

/**
 * @brief Convert an output's mode dimensions to its logical orientation and scale.
 * @param proxy Borrowed wl_output handle from a surface event.
 * @return Snapshot or default values if the output was removed.
 */
Screen WaylandConnection::GetOutput(wl_output* proxy) const {
    if (auto* output = static_cast<Output*>(wl_output_get_user_data(proxy))) {
        auto screen = output->state_;
        if (output->rotated_) {
            std::swap(screen.width_, screen.height_);
        }
        screen.width_ /= static_cast<int>(screen.scale_);
        screen.height_ /= static_cast<int>(screen.scale_);
        return screen;
    }
    return {};
}

/**
 * @brief Create and register a toplevel surface.
 * @param options Initial window configuration.
 * @return An owned window, or null for native creation errors.
 */
std::shared_ptr<Window> WaylandConnection::OpenWindow(const WindowOptions& options) {
    auto window = std::make_shared<WaylandWindow>(*this, options);
    if (!window->IsValid()) {
        return {};
    }
    windows_.insert(window.get());
    return window;
}

/**
 * @brief Remove a toplevel from focus and output routing.
 * @param window Window being retired.
 */
void WaylandConnection::Unregister(WaylandWindow* window) noexcept {
    if (pointer_ && pointer_->target_ == window) {
        pointer_->target_ = nullptr;
    }
    input_->Unregister(window);
    windows_.erase(window);
}

/**
 * @brief Forward an in-window cursor change with the current pointer-enter serial.
 * @param window Surface requesting the change.
 * @param cursor Resolved CSS cursor and image fallback.
 */
void WaylandConnection::SetPointerCursor(WaylandWindow* window, const Cursor& cursor) {
    if (pointer_ && pointer_->target_ == window) {
        pointer_->ShowCursor(cursor);
    }
}

/**
 * @brief Dispatch pending events and poll using the prepare/read/cancel contract.
 * @param timeout Maximum poll time.
 * @return True while the server connection is healthy.
 */
bool WaylandConnection::Pump(std::chrono::milliseconds timeout) {
    using XOS::Common::EventLooper;
    if (auto* looper = EventLooper::Current(); looper && looper->DispatchHostEvents()) {
        timeout = std::chrono::milliseconds::zero();
    }
    const auto dispatchReady = [&] {
        if (wl_display_dispatch_pending(display_) < 0) {
            return false;
        }

        // Read native releases and focus changes before delivering a due repeat.
        input_->DispatchKeyRepeat();
        return true;
    };
    const int delivered = wl_display_dispatch_pending(display_);
    if (delivered < 0) {
        return false;
    }
    if (delivered > 0) {
        timeout = std::chrono::milliseconds::zero();
    }
    if (wl_display_prepare_read(display_) != 0) {
        return dispatchReady();
    }

    short events = POLLIN;
    if (wl_display_flush(display_) < 0) {
        if (errno != EAGAIN) {
            wl_display_cancel_read(display_);
            return false;
        }
        events |= POLLOUT;
    }
    const auto*         host = EventLooper::Current();
    std::vector<pollfd> descriptors{
        {          wl_display_get_fd(display_), events, 0},
        {host ? host->GetHostDescriptor() : -1, POLLIN, 0},
    };
    clipboard_->Prepare(descriptors, timeout);
    timeout = input_->LimitRepeatWait(timeout);
    const int result =
        poll(descriptors.data(), descriptors.size(), static_cast<int>(timeout.count()));
    const int  pollError = errno;
    const auto ready     = descriptors.front().revents;
    if (result > 0 && (ready & POLLIN)) {
        if (wl_display_read_events(display_) < 0) {
            return false;
        }
    } else {
        wl_display_cancel_read(display_);
    }
    if ((result < 0 && pollError != EINTR) || (ready & (POLLERR | POLLHUP | POLLNVAL))) {
        return false;
    }
    clipboard_->Process(std::span<const pollfd>(descriptors).subspan(2));
    // Common callbacks may use Wayland, so deliver them only after read or cancel.
    if (descriptors[1].revents & POLLIN) {
        if (auto* looper = EventLooper::Current();
            looper && looper->GetHostDescriptor() == descriptors[1].fd) {
            looper->DispatchHostEvents();
        }
    }
    return dispatchReady();
}

/**
 * @brief Return the compositor global for surface creation.
 * @return Borrowed compositor.
 */
wl_compositor* WaylandConnection::GetCompositor() const noexcept {
    return compositor_;
}

/**
 * @brief Return the global for creation of raster buffers.
 * @return Borrowed shared-memory proxy.
 */
wl_shm* WaylandConnection::GetShm() const noexcept {
    return shm_;
}

/**
 * @brief Return the global for creation of desktop window roles.
 * @return Borrowed xdg_wm_base proxy.
 */
wl_proxy* WaylandConnection::GetShell() const noexcept {
    return shell_;
}

/**
 * @brief Return the optional server-side decoration manager.
 * @return Borrowed proxy, or null if unavailable.
 */
wl_proxy* WaylandConnection::GetDecorationManager() const noexcept {
    return decoration_manager_;
}

/**
 * @brief Return the input adapter for the current native seat.
 * @return Borrowed native input adapter.
 */
WaylandTextInput& WaylandConnection::GetTextInput() noexcept {
    return *input_;
}

/**
 * @brief Return the input seat used for native movement.
 * @return Borrowed seat, if available.
 */
wl_seat* WaylandConnection::GetSeat() const noexcept {
    return pointer_ ? pointer_->seat_ : nullptr;
}

/**
 * @brief Retain the last local user event for subsequent activation requests.
 * @param surface Native surface that received the input.
 * @param serial Serial associated with the input event.
 */
void WaylandConnection::RecordActivationInput(wl_surface* surface, std::uint32_t serial) noexcept {
    activation_source_ = surface;
    activation_serial_ = serial;
}

/**
 * @brief Clear activation input that refers to a retiring surface.
 * @param surface Live surface just before destruction.
 */
void WaylandConnection::ForgetActivationInput(wl_surface* surface) noexcept {
    if (activation_source_ == surface) {
        RecordActivationInput(nullptr, 0);
    }
}

/**
 * @brief Obtain a token from the compositor using the most recent seat input.
 * @param listener Stable token listener.
 * @param data Window that will receive the result.
 * @return Owned request proxy, or null when unavailable.
 */
wl_proxy* WaylandConnection::RequestActivation(void (**listener)(void), void* data) {
    return activation_manager_ ? XdgActivation::RequestToken(
                                     activation_manager_,
                                     activation_source_,
                                     GetSeat(),
                                     activation_serial_,
                                     listener,
                                     data)
                               : nullptr;
}

/**
 * @brief Forward the token without bypassing compositor focus policy.
 * @param target Surface to raise.
 * @param token Compositor-provided activation token.
 */
void WaylandConnection::Activate(wl_surface* target, const char* token) {
    if (activation_manager_) {
        XdgActivation::Activate(activation_manager_, target, token);
    }
}

/**
 * @brief Return the native clipboard adapter for this connection.
 * @return Borrowed session clipboard.
 */
WaylandClipboard& WaylandConnection::Clipboard() noexcept {
    return *clipboard_;
}

/**
 * @brief Bind supported globals when the compositor advertises them.
 * @param data Borrowed runtime.
 * @param registry Native registry.
 * @param id Unique registry-global name.
 * @param interface Native interface name.
 * @param version Maximum protocol version.
 */
void WaylandConnection::OnGlobal(
    void*         data,
    wl_registry*  registry,
    std::uint32_t id,
    const char*   interface,
    std::uint32_t version) {
    auto&                  self = *static_cast<WaylandConnection*>(data);
    const std::string_view name(interface);
    if (name == wl_compositor_interface.name && version >= 3 && !self.compositor_) {
        self.compositor_ = static_cast<wl_compositor*>(
            wl_registry_bind(registry, id, &wl_compositor_interface, std::min(version, 4u)));
    } else if (name == wl_shm_interface.name && !self.shm_) {
        self.shm_ = static_cast<wl_shm*>(wl_registry_bind(registry, id, &wl_shm_interface, 1));
        static const wl_shm_listener kShmListener{
            // XRGB8888 is mandatory for wl_shm. Other advertised formats are unused.
            [](void*, wl_shm*, std::uint32_t) {},
        };
        if (self.shm_) {
            wl_shm_add_listener(self.shm_, &kShmListener, nullptr);
        }
    } else if (name == XdgShell::kShellInterface.name && !self.shell_) {
        self.shell_ = static_cast<wl_proxy*>(
            wl_registry_bind(registry, id, &XdgShell::kShellInterface, std::min(version, 3u)));
        static void (*kShellListener[])(void){
            reinterpret_cast<void (*)(void)>(+[](void*, wl_proxy* shell, std::uint32_t serial) {
                XdgShell::Pong(shell, serial);
            }),
        };
        if (self.shell_) {
            wl_proxy_add_listener(self.shell_, kShellListener, nullptr);
        }
    } else if (name == XdgShell::kDecorationManagerInterface.name && !self.decoration_manager_) {
        self.decoration_manager_ = static_cast<wl_proxy*>(
            wl_registry_bind(registry, id, &XdgShell::kDecorationManagerInterface, 1));
    } else if (name == XdgActivation::kInterface.name && !self.activation_manager_) {
        self.activation_manager_ =
            static_cast<wl_proxy*>(wl_registry_bind(registry, id, &XdgActivation::kInterface, 1));
        self.activation_manager_id_ = id;
    } else if (name == wl_data_device_manager_interface.name) {
        self.clipboard_->Bind(registry, id, version);
    } else if (name == "zwp_text_input_manager_v3") {
        self.input_->Bind(registry, id);
    } else if (name == wl_seat_interface.name && !self.pointer_) {
        auto pointer      = std::make_unique<PointerState>();
        pointer->seat_id_ = id;
        pointer->backend_ = &self;
        pointer->input_   = self.input_.get();
        pointer->seat_    = static_cast<wl_seat*>(
            wl_registry_bind(registry, id, &wl_seat_interface, std::min(version, 5u)));
        static const wl_seat_listener kSeatListener{
            PointerState::OnCapabilities, PointerState::OnName};
        if (pointer->seat_) {
            wl_seat_add_listener(pointer->seat_, &kSeatListener, pointer.get());
            self.input_->SetSeat(pointer->seat_);
            self.clipboard_->SetSeat(pointer->seat_);
            self.pointer_ = std::move(pointer);
        }
    } else if (name == wl_output_interface.name && version >= 2) {
        auto& output      = self.outputs_[id];
        output.backend_   = &self;
        output.state_.id_ = id;
        output.proxy_ =
            static_cast<wl_output*>(wl_registry_bind(registry, id, &wl_output_interface, 2));
        if (!output.proxy_) {
            self.outputs_.erase(id);
            return;
        }
        static const wl_output_listener kOutputListener = [] {
            wl_output_listener listener{};
            // Geometry positions use compositor space. The current mode is reported separately.
            listener.geometry = [](void* ctx,
                                   wl_output*,
                                   int x,
                                   int y,
                                   int,
                                   int,
                                   int,
                                   const char* make,
                                   const char* model,
                                   int         transform) {
                auto& output        = *static_cast<Output*>(ctx);
                output.state_.x_    = x;
                output.state_.y_    = y;
                output.state_.name_ = std::string(make) + " " + model;
                output.rotated_     = (transform & 1) != 0;
            };
            listener.mode =
                [](void* ctx, wl_output*, std::uint32_t flags, int width, int height, int refresh) {
                    if (flags & WL_OUTPUT_MODE_CURRENT) {
                        auto& output              = *static_cast<Output*>(ctx);
                        output.state_.width_      = width;
                        output.state_.height_     = height;
                        output.state_.refresh_hz_ = refresh / 1000.f;
                    }
                };
            listener.done = [](void* ctx, wl_output*) {
                static_cast<Output*>(ctx)->backend_->UpdateWindows();
            };
            listener.scale = [](void* ctx, wl_output*, int scale) {
                static_cast<Output*>(ctx)->state_.scale_ =
                    static_cast<float>(std::clamp(scale, 1, 16));
            };
            return listener;
        }();
        wl_output_add_listener(output.proxy_, &kOutputListener, &output);
    }
}

/**
 * @brief Retire a removed seat or output and refresh affected windows.
 * @param data Borrowed Wayland runtime.
 * @param registry Native registry.
 * @param id Removed global name.
 */
void WaylandConnection::OnRemove(void* data, wl_registry* registry, std::uint32_t id) {
    static_cast<void>(registry);
    auto& self = *static_cast<WaylandConnection*>(data);
    if (auto output = self.outputs_.find(id); output != self.outputs_.end()) {
        self.UpdateWindows(output->second.proxy_);
        wl_output_destroy(output->second.proxy_);
        self.outputs_.erase(output);
    }
    self.input_->Remove(id);
    self.clipboard_->Remove(id);
    if (self.activation_manager_id_ == id) {
        XdgShell::Destroy(std::exchange(self.activation_manager_, nullptr));
        self.activation_manager_id_ = 0;
    }
    if (self.pointer_ && self.pointer_->seat_id_ == id) {
        self.pointer_->Deliver(PointerEvent::Type::CANCEL);
        self.input_->SetSeat(nullptr);
        self.clipboard_->SetSeat(nullptr);
        self.pointer_.reset();
        self.RecordActivationInput(nullptr, 0);
    }
}

/**
 * @brief Update output information for each native surface.
 * @param removed Output being retired, if any.
 */
void WaylandConnection::UpdateWindows(wl_output* removed) {
    for (auto* window : windows_) {
        window->UpdateOutputs(removed);
    }
}

/**
 * @brief Connect directly to the current Wayland desktop.
 * @return Active Wayland runtime or null when the compositor cannot be reached.
 */
std::unique_ptr<DesktopBackend> CreateWaylandBackend() {
    std::unique_ptr<wl_display, decltype(&wl_display_disconnect)> display(
        wl_display_connect(nullptr), wl_display_disconnect);
    if (!display) {
        return {};
    }
    auto backend = std::make_unique<WaylandConnection>(display.get());
    static_cast<void>(display.release());
    return backend->IsValid() ? std::move(backend) : nullptr;
}

}
