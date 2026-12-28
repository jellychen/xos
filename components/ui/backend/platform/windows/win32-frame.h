#pragma once

#include "layered-surface.h"
#include "win32-frame-paint.h"
#include <dwmapi.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::UI::Detail {

// The outer shadow uses non-activating, click-through owned windows.
// Four non-overlapping strips keep bitmap uploads proportional to perimeter.
class Win32Frame final {
public:
    Win32Frame(HWND owner, bool layered, bool dropdown, bool opaqueBody)
        : owner_(owner), dropdown_(dropdown), opaque_body_(opaqueBody) {
        constexpr DWORD preference = 33; // DWMWA_WINDOW_CORNER_PREFERENCE
        constexpr DWORD round = 2;       // DWMWCP_ROUND
        native_ = !layered && SUCCEEDED(DwmSetWindowAttribute(owner, preference, &round, sizeof(round)));
    }

    ~Win32Frame() {
        for (auto strip : strips_) {
            if (strip && GetWindow(strip, GW_OWNER) == owner_) DestroyWindow(strip);
        }
    }

    bool NativeCorners() const noexcept { return native_; }

    float Radius(float scale) const noexcept {
        return IsZoomed(owner_) ? 0.f : (native_ ? 8.f : dropdown_ ? 10.f : 12.f) * scale;
    }

    // Cache just four small coverage tiles. The same antialiased raster
    // samples are used by GPU and CPU, independently of MSAA support.
    static sk_sp<SkImage> Coverage(float radius) {
        const int side = static_cast<int>(std::ceil(radius)) * 2;
        auto mask = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(side, side));
        if (!mask) return {};
        auto& canvas = *mask->getCanvas();
        canvas.clear(SK_ColorTRANSPARENT);
        SkPaint paint;
        paint.setColor(SK_ColorWHITE);
        paint.setAntiAlias(true);
        canvas.drawRoundRect(SkRect::MakeWH(side, side), radius, radius, paint);
        return mask->makeImageSnapshot();
    }

    static void Mask(SkSurface& surface, const SkImage& coverage) {
        auto& canvas = *surface.getCanvas();
        const int n = coverage.width() / 2;
        SkPaint mask;
        mask.setBlendMode(SkBlendMode::kDstIn);
        for (int i = 0; i < 4; ++i) {
            const auto src = SkRect::MakeXYWH(i & 1 ? n : 0, i & 2 ? n : 0, n, n);
            const auto dst = SkRect::MakeXYWH(i & 1 ? surface.width() - n : 0,
                                              i & 2 ? surface.height() - n : 0, n, n);
            canvas.drawImageRect(&coverage, src, dst, SkSamplingOptions(), &mask,
                                 SkCanvas::kStrict_SrcRectConstraint);
        }
    }

    void Finish(SkSurface& surface, float radius, float scale, bool lightFrame) {
        auto& canvas = *surface.getCanvas();
        // Preserve the ordinary white client clear if alpha was requested
        // solely to antialias a previously opaque tool or modal window.
        if (opaque_body_) canvas.drawColor(SK_ColorWHITE, SkBlendMode::kDstOver);
        if (radius <= 0) return;
        const auto w = surface.width(), h = surface.height();
        radius = std::min(radius, std::floor(std::min(w, h) * .5f));
        if (radius <= 0) return;
        PaintFrameEdge(canvas, SkRRect::MakeRectXY(SkRect::MakeWH(w, h), radius, radius),
                       scale, 1.f, lightFrame);
        if (!native_) {
            if (!coverage_ || radius != cached_radius_) {
                coverage_ = Coverage(radius);
                cached_radius_ = radius;
            }
            if (coverage_) Mask(surface, *coverage_);
        }
    }

private:
    void Hide() noexcept {
        if (!shown_) return;
        for (auto strip : strips_) {
            if (strip) ShowWindow(strip, SW_HIDE);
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
        const int w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
        const UINT dpi = GetDpiForWindow(owner_);
        const float scale = dpi ? dpi / 96.f : 1.f;
        const float radius = Radius(scale);
        const int pad = std::lround(18 * scale);
        const int cap = static_cast<int>(std::ceil(radius)) + 3;
        if (!radius || w <= 2 * cap || h <= 2 * cap) {
            Hide();
            width_ = 0;
            return false;
        }

        const bool resize = width_ != w || height_ != h || dpi_ != dpi;
        if (!resize && shown_ && left_ == bounds.left && top_ == bounds.top) {
            return true;
        }

        const RECT parts[] = {{-pad, -pad, w + pad, cap}, {-pad, h - cap, w + pad, h + pad},
                              {-pad, cap, 3, h - cap}, {w - 3, cap, w + pad, h - cap}};
        for (size_t i = 0; i < strips_.size(); ++i) {
            auto& strip = strips_[i];
            if (!strip) {
                strip = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW |
                                            WS_EX_NOACTIVATE, L"STATIC", nullptr,
                                        WS_POPUP | WS_DISABLED, 0, 0, 0, 0, owner_, nullptr,
                                        GetModuleHandleW(nullptr), nullptr);
            }
            const auto& r = parts[i];
            if (!strip || !SetWindowPos(strip, nullptr, bounds.left + r.left, bounds.top + r.top,
                                       r.right - r.left, r.bottom - r.top,
                                       SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER) ||
                (resize && !Paint(strip, r, w, h, radius, scale))) {
                width_ = 0;
                for (auto other : strips_) if (other) ShowWindow(other, SW_HIDE);
                shown_ = false;
                return false;
            }
        }
        width_ = w;
        height_ = h;
        dpi_ = dpi;
        left_ = bounds.left;
        top_ = bounds.top;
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
    static bool Paint(HWND strip, RECT part, int w, int h, float radius, float scale) {
        const int width = part.right - part.left, height = part.bottom - part.top;
        LayeredSurface bitmap(width, height);
        if (!bitmap.GetPixels()) return false;
        auto surface = SkSurfaces::WrapPixels(SkImageInfo::MakeN32Premul(width, height),
                                              bitmap.GetPixels(), width * 4);
        if (!surface) return false;
        auto& canvas = *surface->getCanvas();
        canvas.clear(SK_ColorTRANSPARENT);
        canvas.translate(-part.left, -part.top);
        PaintFrameShadow(canvas, SkRRect::MakeRectXY(SkRect::MakeWH(w, h), radius, radius),
                         scale, 1.f);
        return bitmap.Present(strip);
    }

    sk_sp<SkImage> coverage_;
    float cached_radius_ = 0;
    HWND owner_;
    std::array<HWND, 4> strips_{};
    bool dropdown_ = false, opaque_body_ = false, native_ = false, shown_ = false;
    int width_ = 0, height_ = 0, left_ = 0, top_ = 0;
    UINT dpi_ = 0;
};

}
