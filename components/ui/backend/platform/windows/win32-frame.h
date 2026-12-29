/**
 * @file win32-frame.h
 * @brief Coordinate window geometry, native corner preferences and owned shadow surfaces.
 */

#ifndef XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_FRAME_H
#define XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_FRAME_H

#include "layered-surface.h"
#include "win32-frame-paint.h"
#include <dwmapi.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief The outer shadow uses non-activating, click-through owned windows.
 * Four non-overlapping strips keep bitmap uploads proportional to perimeter.
 */
class Win32Frame final {
public:

    /**
     * @brief Initialize the win32 frame.
     * @param owner Owner associated with the operation.
     * @param layered Layered.
     * @param dropdown Dropdown.
     * @param opaqueBody Opaque body.
     */
    Win32Frame(HWND owner, bool layered, bool dropdown, bool opaqueBody)
        : owner_(owner), dropdown_(dropdown), opaque_body_(opaqueBody) {
        constexpr DWORD preference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
        constexpr DWORD round      = 2;   // DWMWCP_ROUND
        native_ =
            !layered && SUCCEEDED(DwmSetWindowAttribute(owner, preference, &round, sizeof(round)));
    }

    /**
     * @brief Release the resources retained by the win32 frame instance.
     */
    ~Win32Frame() {
        for (auto strip : strips_) {
            if (strip && GetWindow(strip, GW_OWNER) == owner_) {
                DestroyWindow(strip);
            }
        }
    }

    /**
     * @brief Check whether the compositor can round the native frame.
     * @return True when the system draws the rounded corners.
     */
    bool NativeCorners() const noexcept {
        return native_;
    }

    /**
     * @brief Resolve the corner radius for the current window state.
     * @param scale Scale factor applied to local coordinates.
     * @return Corner radius for the active frame.
     */
    float Radius(float scale) const noexcept {
        return IsZoomed(owner_) ? 0.f : (native_ ? 8.f : dropdown_ ? 10.f : 12.f) * scale;
    }

    /**
     * @brief Cache just four small coverage tiles. The same antialiased raster
     * samples are used by GPU and CPU, independently of MSAA support.
     * @param radius Corner radius in local units.
     * @return Cached coverage image, or null when unavailable.
     */
    static sk_sp<SkImage> Coverage(float radius) {
        const int side = static_cast<int>(std::ceil(radius)) * 2;
        auto      mask = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(side, side));
        if (!mask) {
            return {};
        }
        auto& canvas = *mask->getCanvas();
        canvas.clear(SK_ColorTRANSPARENT);
        SkPaint paint;
        paint.setColor(SK_ColorWHITE);
        paint.setAntiAlias(true);
        canvas.drawRoundRect(SkRect::MakeWH(side, side), radius, radius, paint);
        return mask->makeImageSnapshot();
    }

    /**
     * @brief Compute the fallback region for a custom window frame.
     * @param surface Native or rendering surface.
     * @param coverage Coverage.
     */
    static void Mask(SkSurface& surface, const SkImage& coverage) {
        auto&     canvas = *surface.getCanvas();
        const int n      = coverage.width() / 2;
        SkPaint   mask;
        mask.setBlendMode(SkBlendMode::kDstIn);
        for (int i = 0; i < 4; ++i) {
            const auto src = SkRect::MakeXYWH(i & 1 ? n : 0, i & 2 ? n : 0, n, n);
            const auto dst = SkRect::MakeXYWH(
                i & 1 ? surface.width() - n : 0, i & 2 ? surface.height() - n : 0, n, n);
            canvas.drawImageRect(
                &coverage,
                src,
                dst,
                SkSamplingOptions(),
                &mask,
                SkCanvas::kStrict_SrcRectConstraint);
        }
    }

    /**
     * @brief Complete the pending native frame update.
     * @param surface Native or rendering surface.
     * @param radius Corner radius in local units.
     * @param scale Scale factor applied to local coordinates.
     * @param lightFrame Light frame.
     */
    void Finish(SkSurface& surface, float radius, float scale, bool lightFrame) {
        auto& canvas = *surface.getCanvas();

        /*
         * Preserve the ordinary white client clear if alpha was requested
         * solely to antialias a previously opaque tool or modal window.
         */
        if (opaque_body_) {
            canvas.drawColor(SK_ColorWHITE, SkBlendMode::kDstOver);
        }
        if (radius <= 0) {
            return;
        }
        const auto w = surface.width(), h = surface.height();
        radius = std::min(radius, std::floor(std::min(w, h) * .5f));
        if (radius <= 0) {
            return;
        }
        PaintFrameEdge(
            canvas,
            SkRRect::MakeRectXY(SkRect::MakeWH(w, h), radius, radius),
            scale,
            1.f,
            lightFrame);
        if (!native_) {
            if (!coverage_ || radius != cached_radius_) {
                coverage_      = Coverage(radius);
                cached_radius_ = radius;
            }
            if (coverage_) {
                Mask(surface, *coverage_);
            }
        }
    }

private:

    /**
     * @brief Hide the auxiliary frame along with its owner.
     */
    void Hide() noexcept {
        if (!shown_) {
            return;
        }
        for (auto strip : strips_) {
            if (strip) {
                ShowWindow(strip, SW_HIDE);
            }
        }
        shown_ = false;
    }

public:

    /**
     * @brief Move and render the shadow without exposing new strips.
     * @return True when all four strips can be shown for the current bounds.
     */
    [[nodiscard]] bool PrepareShadow() noexcept {
        RECT bounds{};
        if (!IsWindowVisible(owner_) || IsIconic(owner_) || !GetWindowRect(owner_, &bounds)) {
            Hide();
            return false;
        }
        const int   w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
        const UINT  dpi    = GetDpiForWindow(owner_);
        const float scale  = dpi ? dpi / 96.f : 1.f;
        const float radius = Radius(scale);
        const int   pad    = std::lround(18 * scale);
        const int   cap    = static_cast<int>(std::ceil(radius)) + 3;
        if (!radius || w <= 2 * cap || h <= 2 * cap) {
            Hide();
            width_ = 0;
            return false;
        }

        const bool resize = width_ != w || height_ != h || dpi_ != dpi;
        if (!resize && shown_ && left_ == bounds.left && top_ == bounds.top) {
            return true;
        }

        const RECT parts[] = {
            { -pad,    -pad, w + pad,     cap},
            { -pad, h - cap, w + pad, h + pad},
            { -pad,     cap,       3, h - cap},
            {w - 3,     cap, w + pad, h - cap}
        };
        for (size_t i = 0; i < strips_.size(); ++i) {
            auto& strip = strips_[i];
            if (!strip) {
                strip = CreateWindowExW(
                    WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                    L"STATIC",
                    nullptr,
                    WS_POPUP | WS_DISABLED,
                    0,
                    0,
                    0,
                    0,
                    owner_,
                    nullptr,
                    GetModuleHandleW(nullptr),
                    nullptr);
            }
            const auto& r = parts[i];
            if (!strip ||
                !SetWindowPos(
                    strip,
                    nullptr,
                    bounds.left + r.left,
                    bounds.top + r.top,
                    r.right - r.left,
                    r.bottom - r.top,
                    SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER) ||
                (resize && !Paint(strip, r, w, h, radius, scale))) {
                width_ = 0;
                for (auto other : strips_) {
                    if (other) {
                        ShowWindow(other, SW_HIDE);
                    }
                }
                shown_ = false;
                return false;
            }
        }
        width_  = w;
        height_ = h;
        dpi_    = dpi;
        left_   = bounds.left;
        top_    = bounds.top;
        return true;
    }

    /**
     * @brief Reveal the prepared shadow without taking focus from the owner.
     * @pre PrepareShadow succeeded for the current placement.
     */
    void ShowShadow() noexcept {
        if (!shown_) {
            for (auto strip : strips_) {
                ShowWindow(strip, SW_SHOWNOACTIVATE);
            }
            shown_ = true;
        }
    }

    /**
     * @brief Follow subsequent visibility, placement and size changes.
     */
    void Sync() noexcept {
        if (PrepareShadow()) {
            ShowShadow();
        }
    }

private:

    /**
     * @brief Draw the highlighted edge and shadow around the client surface.
     * @param strip Strip.
     * @param part Part.
     * @param w W.
     * @param h H.
     * @param radius Corner radius in local units.
     * @param scale Scale factor applied to local coordinates.
     * @return True if the operation succeeds.
     */
    static bool Paint(HWND strip, RECT part, int w, int h, float radius, float scale) {
        const int      width = part.right - part.left, height = part.bottom - part.top;
        LayeredSurface bitmap(width, height);
        if (!bitmap.GetPixels()) {
            return false;
        }
        auto surface = SkSurfaces::WrapPixels(
            SkImageInfo::MakeN32Premul(width, height), bitmap.GetPixels(), width * 4);
        if (!surface) {
            return false;
        }
        auto& canvas = *surface->getCanvas();
        canvas.clear(SK_ColorTRANSPARENT);
        canvas.translate(-part.left, -part.top);
        PaintFrameShadow(
            canvas, SkRRect::MakeRectXY(SkRect::MakeWH(w, h), radius, radius), scale, 1.f);
        return bitmap.Present(strip);
    }

    /**
     * @brief Cached antialiased corner mask.
     */
    sk_sp<SkImage> coverage_;

    /**
     * @brief Radius used when generating the cached corner coverage.
     */
    float cached_radius_ = 0;

    /**
     * @brief Native owner whose position and visibility the frame follows.
     */
    HWND owner_;

    /**
     * @brief Edge surfaces surrounding the owner rectangle.
     */
    std::array<HWND, 4> strips_{};

    /**
     * @brief Whether the frame uses popup shadow metrics.
     */
    bool dropdown_ = false;

    /**
     * @brief Whether the client body can be treated as fully opaque.
     */
    bool opaque_body_ = false;

    /**
     * @brief Whether the system supplies native rounding.
     */
    bool native_ = false;

    /**
     * @brief Whether the auxiliary frame is visible.
     */
    bool shown_ = false;

    /**
     * @brief Horizontal extent used for layout and drawing.
     */
    int width_ = 0;

    /**
     * @brief Vertical extent used for layout and drawing.
     */
    int height_ = 0;

    /**
     * @brief Left screen coordinate of the cached frame.
     */
    int left_ = 0;

    /**
     * @brief Top screen coordinate of the cached frame.
     */
    int top_ = 0;

    /**
     * @brief Monitor dots per inch used to scale the frame geometry.
     */
    UINT dpi_ = 0;
};

}

#endif  // XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_FRAME_H
