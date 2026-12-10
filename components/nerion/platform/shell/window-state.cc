/**
 * @file window-state.cc
 * @brief Resolves output placement and submits the exclusive renderer at a native display tick.
 */

#include "window-state.h"

#include "native-window.h"
#include "window-placement.h"
#include "../../../ui/platform/application.h"

#include "../../../../common/functional/scope-exit.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Locate the output containing a requested point, or the closest connected output.
 * @param screens Current desktop topology, including monitors with negative origins.
 * @param current Identity reported for this native window.
 * @param point Optional free-placement request in desktop coordinates.
 * @return Borrowed output from screens, or null while no output has usable dimensions.
 */
const UI::Screen* SelectScreen(
    const std::vector<UI::Screen>&     screens,
    std::uint64_t                      current,
    std::optional<std::pair<int, int>> point) noexcept {
    /*
     * Keep the nearest candidate without allocating or sorting the monitor list.
     */
    const UI::Screen* selected = nullptr;
    double            nearest  = std::numeric_limits<double>::infinity();

    for (const auto& screen : screens) {
        /*
         * A compositor can advertise an output before it has supplied its mode.
         */
        if (screen.width_ <= 0 || screen.height_ <= 0) {
            continue;
        }
        if (!point) {
            if (screen.id_ == current) {
                return &screen;
            }
            if (!selected) {
                selected = &screen;
            }
            continue;
        }

        /*
         * Distance to the rectangle handles gaps, negative origins and irregular monitor layouts.
         */
        const double x = point->first;
        const double y = point->second;
        const double dx =
            x - std::clamp(x, double(screen.x_), double(screen.x_) + screen.width_ - 1);
        const double dy =
            y - std::clamp(y, double(screen.y_), double(screen.y_) + screen.height_ - 1);
        const double distance = dx * dx + dy * dy;
        if (distance < nearest || (distance == nearest && screen.id_ == current)) {
            selected = &screen;
            nearest  = distance;
        }
    }
    return selected;
}

}

/**
 * @brief Release GPU claims before the native event loop retires its drawable.
 */
DesktopWindowState::~DesktopWindowState() {
    renderer_.reset();

    /*
     * The native window may already exist if GPU creation failed during construction.
     */
    if (window_) {
        window_->Close();
    }
}

/**
 * @brief Release the native presentation claim before the event loop destroys the drawable.
 */
void DesktopWindowState::RetireSurface() noexcept {
    /*
     * A painter may close its own window. The active submission retires the surface on return.
     */
    if (!submitting_ && renderer_) {
        try {
            renderer_->DetachSurface();
        } catch (...) {
            /*
             * Destruction still owns the device and performs the final resource teardown.
             */
        }
    }
}

/**
 * @brief Copy the fields needed by a caller without exposing an OS monitor handle.
 * @param screen Native display snapshot.
 * @return Independent public snapshot in the original desktop coordinate system.
 */
DesktopScreen DesktopWindowState::CopyScreen(const UI::Screen& screen) {
    return {
        screen.id_,
        screen.name_,
        screen.x_,
        screen.y_,
        screen.width_,
        screen.height_,
        screen.scale_,
        screen.refresh_hz_};
}

/**
 * @brief Recheck placement after a move, a DPI change or an explicit size request.
 * @param origin Optional free position; other calls preserve the selected anchor.
 * @param requirePosition True for placement commands that must distinguish compositor rejection.
 * @return True when all required native operations succeeded.
 */
bool DesktopWindowState::Place(std::optional<std::pair<int, int>> origin, bool requirePosition) {
    checked_revision_ = window_->GetPlacementRevision();

    /*
     * Fetch topology only when something changed. A static layout needs no per-frame monitor query.
     */
    const auto  native  = window_->GetExternalDrawable();
    const auto  screens = app_->GetScreens();
    const auto* screen  = SelectScreen(screens, native.screen_id_, origin);
    if (!screen) {
        return false;
    }

    /*
     * Win32 and X11 use physical desktop coordinates. AppKit and Wayland use logical units.
     */
    using Kind          = UI::NativeDrawable::Kind;
    const bool physical = native.kind_ == Kind::X11 || native.kind_ == Kind::WINDOWS_HWND;
    const auto anchor   = origin ? std::nullopt : anchor_;
    const auto point =
        origin.value_or(native.position_.value_or(std::pair{screen->x_, screen->y_}));
    const auto placement =
        FitWindow(CopyScreen(*screen), desired_, physical ? screen->scale_ : 1, anchor, point);
    const auto metrics = window_->GetMetrics();

    /*
     * Fit the size first: moving an oversized client cannot bring its far edge onto the output.
     */
    if (std::lround(metrics.GetLogicalWidth()) != placement.logical_.width_ ||
        std::lround(metrics.GetLogicalHeight()) != placement.logical_.height_) {
        if (!window_->SetClientSize(placement.logical_.width_, placement.logical_.height_)) {
            return false;
        }
    }
    if (native.position_ == placement.origin_) {
        return true;
    }
    const bool placed =
        window_->SetDesktopPosition(placement.origin_.first, placement.origin_.second);
    return placed || (!requirePosition && native.kind_ == Kind::WAYLAND && !native.position_);
}

/**
 * @brief Use the current geometry and a single display timestamp throughout frame production.
 * @param tick Local monotonic sample corresponding to the native display event.
 */
void DesktopWindowState::Draw(UI::Window::Clock::time_point tick) {
    try {
        if (checked_revision_ != window_->GetPlacementRevision()) {
            static_cast<void>(Place({}, false));
        }
        if (!start_) {
            start_ = tick;
        }

        /*
         * Retain the registration so the application can replace it or destroy its window inside
         * it.
         */
        if (const auto callback = callback_) {
            (*callback)(std::chrono::duration<double>(tick - *start_).count());
        }
        if (window_->IsClosed()) {
            return;
        }

        /*
         * Resize is idempotent. Read geometry after the callback, which may have resized the
         * window.
         */
        const auto      metrics = window_->GetMetrics();
        const PixelSize size{metrics.pixel_width_, metrics.pixel_height_};
        renderer_->Resize(size, metrics.scale_);

        submitting_ = true;
        const Common::ScopeExit finish([this]() noexcept {
            submitting_ = false;
            if (window_->IsClosed()) {
                RetireSurface();
            }
        });
        const auto              status = renderer_->Render();
        if (status == FrameStatus::RENDERED) {
            ++frames_;
        } else {
            if (status == FrameStatus::SURFACE_LOST) {
                /*
                 * Force replacement even if the OS supplies the same underlying native handle.
                 */
                renderer_->DetachSurface();
                renderer_->AttachSurface(
                    PresentationSurface(window_->GetExternalDrawable()), size, metrics.scale_);
            }

            /*
             * A skipped drawable can recover on a later native tick; never retry in a busy loop.
             */
            window_->RequestFrame();
        }
        error_.clear();
    } catch (const std::exception& error) {
        error_ = error.what();
    } catch (...) {
        error_ = "The frame callback or native renderer raised an unknown exception";
    }
}

}
