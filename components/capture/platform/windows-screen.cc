/**
 * @file windows-screen.cc
 * @brief Windows desktop and window frames through native GDI.
 */

#include "../pixels.h"

#include <windows.h>

#include <bit>

namespace XOS::Capture::Detail {
namespace {

bool IsCaptureRestricted(HWND window) {
    const auto root = GetAncestor(window, GA_ROOT);
    DWORD affinity = WDA_NONE;
    return GetWindowDisplayAffinity(root ? root : window, &affinity) && affinity != WDA_NONE;
}

class GdiStream final : public Stream {
public:
    GdiStream(HWND window, int rate)
        : window_(window), interval_(std::chrono::duration_cast<Clock::duration>(std::chrono::seconds(1)) / rate) {}

    Result<Sample> Read(Clock::time_point deadline) override {
        if (!WaitForFrame(next_, deadline)) {
            return Result<Sample>::Failure({ErrorCode::TIMEOUT, "No Windows frame is due before the deadline"});
        }
        // Use physical coordinates on hosts that have not set per-monitor DPI awareness.
        using SetDpiContext = HANDLE(WINAPI*)(HANDLE);
        static const auto setDpiContext = std::bit_cast<SetDpiContext>(GetProcAddress(
            GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext"));
        const auto previous = setDpiContext ? setDpiContext(reinterpret_cast<HANDLE>(-4)) : nullptr;
        const auto restore = [previous](void*) { if (previous) { setDpiContext(previous); } };
        const std::unique_ptr<void, decltype(restore)> dpiGuard(previous, restore);

        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        if (window_) {
            RECT bounds{};
            if (!IsWindowVisible(window_) || IsIconic(window_) || !GetWindowRect(window_, &bounds)) {
                return Result<Sample>::Failure({ErrorCode::UNAVAILABLE, "The Windows target is closed, hidden, or minimized"});
            }
            if (IsCaptureRestricted(window_)) {
                return Result<Sample>::Failure({ErrorCode::PERMISSION_DENIED, "The Windows target excludes capture"});
            }
            width = bounds.right - bounds.left;
            height = bounds.bottom - bounds.top;
        } else {
            x = GetSystemMetrics(SM_XVIRTUALSCREEN);
            y = GetSystemMetrics(SM_YVIRTUALSCREEN);
            width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
            height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        }
        if (!ValidDimensions(width, height)) {
            return Result<Sample>::Failure({ErrorCode::UNAVAILABLE, "The Windows capture target has invalid dimensions"});
        }
        const auto release = [window = window_](HDC dc) { ReleaseDC(window, dc); };
        const std::unique_ptr<std::remove_pointer_t<HDC>, decltype(release)> source(
            window_ ? GetWindowDC(window_) : GetDC(nullptr), release);
        if (!source) {
            return Result<Sample>::Failure({ErrorCode::UNAVAILABLE, "The Windows desktop or window DC is unavailable"});
        }
        if (!surface_ || width != surface_->width_ || height != surface_->height_) {
            surface_.reset();
            auto surface = std::make_unique<Surface>();
            if (!surface->Create(source.get(), width, height)) {
                return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Could not allocate the Windows capture surface"});
            }
            surface_ = std::move(surface);
        }
        if (!BitBlt(surface_->dc_, 0, 0, width, height, source.get(), x, y,
                window_ ? SRCCOPY : SRCCOPY | CAPTUREBLT) || !GdiFlush()) {
            surface_.reset();
            return Result<Sample>::Failure({ErrorCode::UNAVAILABLE, "Windows could not copy the capture target"});
        }
        const auto count = static_cast<std::size_t>(width) * height;
        auto frame = AllocateFrame(width, height);
        CopyOpaqueBgra(frame.bgra_.data(), static_cast<const std::uint8_t*>(surface_->data_), count);
        next_ = frame.timestamp_ + interval_;
        return Result<Sample>::Success(std::move(frame));
    }

private:
    // A stream is thread-affine. Keep its DIB selected between reads, but
    // release the borrowed window DC after each frame.
    struct Surface {
        HDC dc_ = nullptr;
        HBITMAP bitmap_ = nullptr;
        HGDIOBJ previous_ = nullptr;
        void* data_ = nullptr;
        int width_ = 0;
        int height_ = 0;

        bool Create(HDC source, int width, int height) {
            dc_ = CreateCompatibleDC(source);
            if (!dc_) {
                return false;
            }
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(info.bmiHeader);
            width_ = width;
            height_ = height;
            info.bmiHeader.biWidth = width;
            info.bmiHeader.biHeight = -height;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            bitmap_ = CreateDIBSection(source, &info, DIB_RGB_COLORS, &data_, nullptr, 0);
            if (!bitmap_ || !data_) {
                return false;
            }
            previous_ = SelectObject(dc_, bitmap_);
            return previous_ && previous_ != HGDI_ERROR;
        }

        ~Surface() {
            if (previous_ && previous_ != HGDI_ERROR) {
                SelectObject(dc_, previous_);
            }
            if (dc_) {
                DeleteDC(dc_);
            }
            if (bitmap_) {
                DeleteObject(bitmap_);
            }
        }
    };

    std::unique_ptr<Surface> surface_;
    HWND window_;
    Clock::duration interval_;
    Clock::time_point next_ = Clock::time_point::min();
};

}  // namespace

Result<std::unique_ptr<Stream>> OpenWindowsDisplay(const Options& options, std::uintptr_t window) {
    using OpenResult = Result<std::unique_ptr<Stream>>;
    auto target = reinterpret_cast<HWND>(window);
    if (target && !IsWindow(target)) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "The Windows window no longer exists"});
    }
    if (target && IsCaptureRestricted(target)) {
        return OpenResult::Failure({ErrorCode::PERMISSION_DENIED, "The Windows target excludes capture"});
    }
    return OpenResult::Success(std::make_unique<GdiStream>(target, options.frames_per_second_));
}

}  // namespace XOS::Capture::Detail
