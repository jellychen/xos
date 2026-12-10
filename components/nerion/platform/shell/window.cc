/**
 * @file window.cc
 * @brief Adapts the desktop event shell to an exclusive Nerion presentation surface.
 */

#include "window.h"
#include "../../../ui/platform/application.h"
#include "../../../ui/platform/window.h"
#include "../../../ui/platform/window-options.h"
#include "native-window.h"
#include "window-state.h"

#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Reuse one event dispatcher per thread while each window tracks its own output.
 * @param provided Optional application whose event loop already runs on this thread.
 * @return Shared dispatcher for the new window.
 * @throws std::runtime_error If the native desktop connection cannot be opened.
 */
std::shared_ptr<UI::Application> AcquireApplication(std::shared_ptr<UI::Application> provided) {
    /*
     * A weak reference allows the last window to release the desktop connection.
     */
    static thread_local std::weak_ptr<UI::Application> current;
    auto app = provided ? std::move(provided) : current.lock();
    if (!app) {
        app = UI::Application::Create();
    }
    if (!app) {
        throw std::runtime_error(
            "Could not open desktop session; pass the existing UI application if one is active");
    }
    current = app;
    return app;
}
}

/**
 * @brief Create a transparent native window and attach its exclusive renderer.
 * @param options Initial logical size, placement and backend selection.
 * @param app Optional event dispatcher shared with the host. An empty handle reuses the thread
 * dispatcher.
 * @throws std::runtime_error If the desktop, native window or graphics device cannot be opened.
 */
DesktopWindow::DesktopWindow(
    const DesktopWindowOptions&      options,
    std::shared_ptr<UI::Application> app)
    : state_(std::make_shared<Detail::DesktopWindowState>()) {
    auto& state = *state_;

    /*
     * Open the native shell without initializing a second graphics producer.
     */
    state.app_     = AcquireApplication(std::move(app));
    state.desired_ = {options.width_, options.height_};
    state.anchor_  = options.anchor_;
    state.window_  = state.app_->OpenWindow(
        {.title_         = options.title_,
          .width_         = options.width_,
          .height_        = options.height_,
          .resizable_     = false,
          .vsync_         = true,
          .borderless_    = true,
          .layered_       = true,
          .always_on_top_ = options.always_on_top_,
          .render_mode_   = UI::RenderMode::EXTERNAL});
    if (!state.window_) {
        throw std::runtime_error("Could not create a borderless transparent window");
    }
    static_cast<void>(state.Place({}, false));

    /*
     * Resolve the real drawable size and scale after placement, before attaching the device.
     */
    const auto metrics             = state.window_->GetMetrics();
    auto       config              = options.renderer_;
    config.transparent_background_ = true;
    state.renderer_                = std::make_unique<Isolated>(
        Detail::PresentationSurface(state.window_->GetExternalDrawable()),
        PixelSize{metrics.pixel_width_, metrics.pixel_height_},
        metrics.scale_,
        std::move(config));
    /*
     * The window compositor consumes display color. Select the transfer once so resizes
     * preserve a custom output transform installed later by the application.
     */
    state.renderer_->UseDisplayOutput();

    /*
     * Weak registrations allow a frame callback to destroy the window that installed it.
     */
    const std::weak_ptr<Detail::DesktopWindowState> weak = state_;
    state.window_->SetCloseHandler([weak] {
        if (auto owner = weak.lock()) {
            owner->RetireSurface();
        }
        return true;
    });
    state.window_->SetExternalFrameHandler([weak](auto tick) {
        if (auto owner = weak.lock()) {
            owner->Draw(tick);
        }
    });
}

/**
 * @brief Close the window before releasing its event registration and presentation target.
 */
DesktopWindow::~DesktopWindow() {
    Close();
}

/**
 * @brief Access the renderer to populate or edit the window's view tree.
 * @return Borrowed renderer valid for the lifetime of this window.
 */
Isolated& DesktopWindow::Renderer() const noexcept {
    return *state_->renderer_;
}

/**
 * @brief Coalesce paint requests until the next tick from the window's current display.
 */
void DesktopWindow::RequestRenderNextFrame() noexcept {
    if (!IsClosed()) {
        state_->window_->RequestFrame();
    }
}

/**
 * @brief Replace the registration invoked immediately before a requested display frame.
 * @param callback UI-thread callback receiving display seconds since the first frame. Pass an empty
 * function to remove it.
 */
void DesktopWindow::SetFrameCallback(std::function<void(double)> callback) {
    state_->callback_ =
        callback ? std::make_shared<std::function<void(double)>>(std::move(callback)) : nullptr;
}

/**
 * @brief Resize the borderless client, fitting both edges on its output.
 * @param width Requested logical width in points, from 1 through 16384.
 * @param height Requested logical height in points, from 1 through 16384.
 * @return True when the native shell accepts the fitted size.
 */
bool DesktopWindow::SetSize(int width, int height) {
    if (IsClosed() || width < 1 || height < 1 || width > 16384 || height > 16384) {
        return false;
    }
    state_->desired_ = {width, height};
    return state_->Place({}, false);
}

/**
 * @brief Move the client and release its previous anchor after a successful move.
 * @param x Requested left edge in native desktop coordinates.
 * @param y Requested top edge in native desktop coordinates.
 * @return True when the compositor accepts the fitted position.
 */
bool DesktopWindow::SetPosition(int x, int y) {
    if (IsClosed() || !state_->Place(std::pair{x, y}, true)) {
        return false;
    }
    state_->anchor_.reset();
    return true;
}

/**
 * @brief Keep the window aligned to a point on its current output across geometry changes.
 * @param anchor Corner, edge midpoint or center of the output.
 * @return True when the compositor accepts the placement.
 */
bool DesktopWindow::SetAnchor(WindowAnchor anchor) {
    if (IsClosed() ||
        static_cast<unsigned>(anchor) > static_cast<unsigned>(WindowAnchor::BOTTOM_RIGHT)) {
        return false;
    }
    const auto previous = std::exchange(state_->anchor_, anchor);
    if (state_->Place({}, true)) {
        return true;
    }
    state_->anchor_ = previous;
    return false;
}

/**
 * @brief Request a one-time raise subject to the window manager's activation policy.
 * @return True when the native backend accepts the request.
 */
bool DesktopWindow::BringToTop() {
    return state_->window_->BringToTop();
}

/**
 * @brief Change the persistent stacking preference for the native window.
 * @param enabled Whether the window should stay above ordinary windows.
 * @return True when the native backend accepts the request.
 */
bool DesktopWindow::SetAlwaysOnTop(bool enabled) {
    return state_->window_->SetAlwaysOnTop(enabled);
}

/**
 * @brief Read the current drawable extent for sizing GPU attachments.
 * @return Physical pixel dimensions, which may be zero while minimized.
 */
PixelSize DesktopWindow::GetFramebufferSize() const noexcept {
    const auto metrics = state_->window_->GetMetrics();
    return {metrics.pixel_width_, metrics.pixel_height_};
}

/**
 * @brief Read the logical dimensions used for layout.
 * @return Client width and height in points.
 */
std::pair<float, float> DesktopWindow::GetSize() const noexcept {
    const auto metrics = state_->window_->GetMetrics();
    return {metrics.GetLogicalWidth(), metrics.GetLogicalHeight()};
}

/**
 * @brief Read the top-left corner of the native client.
 * @return Desktop coordinates, or an empty value when the window system withholds its position.
 */
std::optional<std::pair<int, int>> DesktopWindow::GetPosition() const noexcept {
    return state_->window_->GetExternalDrawable().position_;
}

/**
 * @brief Match the window's current native output with the current display list.
 * @return An owned screen snapshot, or an empty value during disconnect or before mapping.
 */
std::optional<DesktopScreen> DesktopWindow::GetScreen() const {
    const auto id = state_->window_->GetExternalDrawable().screen_id_;
    for (const auto& screen : state_->app_->GetScreens()) {
        if (id && screen.id_ == id) {
            return Detail::DesktopWindowState::CopyScreen(screen);
        }
    }
    return {};
}

/**
 * @brief Capture the connected displays for screen selection and placement.
 * @return Owned snapshots in the native desktop coordinate system.
 */
std::vector<DesktopScreen> DesktopWindow::GetScreens() const {
    std::vector<DesktopScreen> result;
    const auto                 screens = state_->app_->GetScreens();
    result.reserve(screens.size());
    for (const auto& screen : screens) {
        result.push_back(Detail::DesktopWindowState::CopyScreen(screen));
    }
    return result;
}

/**
 * @brief Read the number of successful submissions from this window.
 * @return Submitted frame count since construction.
 */
std::uint64_t DesktopWindow::GetFrameCount() const noexcept {
    return state_->frames_;
}

/**
 * @brief Inspect the most recent error reported while producing a frame.
 * @return Borrowed diagnostic, empty after successful rendering.
 */
const std::string& DesktopWindow::GetLastError() const noexcept {
    return state_->error_;
}

/**
 * @brief Dispatch native events for all windows sharing the application.
 * @param maxWait Maximum idle wait before returning control to the caller.
 * @return True while this window and its event dispatcher remain active.
 */
bool DesktopWindow::Pump(std::chrono::milliseconds maxWait) {
    /*
     * Keep the dispatcher alive when a callback destroys the public facade.
     */
    const auto state = state_;
    return !state->window_->IsClosed() && state->app_->Pump(maxWait) && !state->window_->IsClosed();
}

/**
 * @brief Dispatch native events on the creating thread until the window or its application closes.
 */
void DesktopWindow::Run() {
    const auto state = state_;
    /*
     * Block on native events between requests; an idle window consumes no display ticks.
     */
    while (!state->window_->IsClosed() && state->app_->Pump(std::chrono::hours(24))) {
    }
}

/**
 * @brief Check whether native teardown has been requested.
 * @return True once the window starts closing.
 */
bool DesktopWindow::IsClosed() const noexcept {
    return state_->window_->IsClosed();
}

/**
 * @brief Stop scheduling frames and release the presentation surface before native teardown.
 */
void DesktopWindow::Close() noexcept {
    if (!IsClosed()) {
        state_->window_->SetExternalFrameHandler({});
        state_->RetireSurface();
        state_->window_->Close();
    }
}
}
