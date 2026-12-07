/**
 * @file windows-screen.cc
 * @brief Windows desktop and window frames through native GDI.
 */

#include "../backend.h"

#include <windows.h>

#include <bit>
#include <cstring>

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
        const std::unique_ptr<std::remove_pointer_t<HDC>, decltype(&DeleteDC)> destination(
            CreateCompatibleDC(source.get()), DeleteDC);
        if (!destination) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Could not allocate a capture DC"});
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* data = nullptr;
        const std::unique_ptr<std::remove_pointer_t<HBITMAP>, decltype(&DeleteObject)> bitmap(
            CreateDIBSection(source.get(), &info, DIB_RGB_COLORS, &data, nullptr, 0), DeleteObject);
        if (!bitmap || !data) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Could not allocate the Windows capture bitmap"});
        }
        const auto old = SelectObject(destination.get(), bitmap.get());
        if (!old || old == HGDI_ERROR) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Could not select the Windows capture bitmap"});
        }
        const bool copied = BitBlt(destination.get(), 0, 0, width, height, source.get(), x, y,
            window_ ? SRCCOPY : SRCCOPY | CAPTUREBLT);
        GdiFlush();
        SelectObject(destination.get(), old);
        if (!copied) {
            return Result<Sample>::Failure({ErrorCode::UNAVAILABLE, "Windows could not copy the capture target"});
        }
        VideoFrame frame{width, height, Clock::now(), std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
        std::memcpy(frame.bgra_.data(), data, frame.bgra_.size());
        for (std::size_t i = 3; i < frame.bgra_.size(); i += 4) {
            frame.bgra_[i] = 255;
        }
        next_ = frame.timestamp_ + interval_;
        return Result<Sample>::Success(std::move(frame));
    }

private:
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
