/**
 * @file desktop.cc
 * @brief Select a desktop input without requiring FFmpeg for native display backends.
 */

#include "ffmpeg-device.h"

#include <charconv>
#include <cstdlib>
#include <string_view>

namespace XOS::Capture::Detail {

using OpenResult = Result<std::unique_ptr<Stream>>;

#if defined(_WIN32) && !defined(__CYGWIN__)
OpenResult OpenWindowsDisplay(const Options& options, std::uintptr_t window);
#else
OpenResult OpenWayland(const Options& options, const OpenControl& control);
OpenResult OpenPulseInput(const std::string& device);
#if defined(NXR_CAPTURE_HAS_X11)
OpenResult OpenX11(const Options& options, const char* display, std::uint32_t window);
#endif
#endif

namespace {

std::uint64_t ParseWindow(std::string_view id) {
    unsigned int base = 10;
    if (id.starts_with("0x") || id.starts_with("0X")) {
        id.remove_prefix(2);
        base = 16;
    }
    std::uint64_t number = 0;
    const auto result = std::from_chars(id.data(), id.data() + id.size(), number, base);
    return result.ec == std::errc{} && result.ptr == id.data() + id.size() ? number : 0;
}

}  // namespace

Result<std::unique_ptr<Stream>> OpenPlatform(const Options& options, const OpenControl& control) {
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (options.source_ == Source::CAMERA || options.source_ == Source::MICROPHONE) {
        return OpenDevice("dshow", options.id_, options, control);
    }
    if (options.source_ == Source::WINDOW) {
        const auto window = ParseWindow(options.id_);
        if (!window || window > UINTPTR_MAX) {
            return OpenResult::Failure({ErrorCode::INVALID_ARGUMENT, "Window capture requires a valid HWND"});
        }
        return OpenWindowsDisplay(options, static_cast<std::uintptr_t>(window));
    }
    if (!options.id_.empty()) {
        return OpenResult::Failure({ErrorCode::INVALID_ARGUMENT, "Windows screen capture uses an empty desktop ID"});
    }
    return OpenWindowsDisplay(options, 0);
#else
    if (options.source_ == Source::CAMERA) {
        // Exclude arbitrary file paths. These inputs are OS camera devices.
        const auto id = options.id_.empty() ? "/dev/video0" : options.id_;
        if (!id.starts_with("/dev/video") || id.size() <= 10 ||
            !std::all_of(id.begin() + 10, id.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            return OpenResult::Failure({ErrorCode::INVALID_ARGUMENT, "Expected a /dev/videoN camera device"});
        }
        return OpenDevice("v4l2", id, options, control);
    }
    if (options.source_ == Source::MICROPHONE) {
        if (options.id_.starts_with("pulse:")) {
            return OpenPulseInput(options.id_.substr(6));
        }
#if defined(__linux__)
        auto alsa = OpenDevice("alsa", options.id_.empty() ? "default" : options.id_, options, control);
        if (alsa || !options.id_.empty() || alsa.GetError().code_ == ErrorCode::PERMISSION_DENIED) {
            return alsa;
        }
        if (auto error = control.Interruption()) {
            return OpenResult::Failure(std::move(*error));
        }
        auto pulse = OpenPulseInput("");
        if (pulse || pulse.GetError().code_ != ErrorCode::UNSUPPORTED) {
            return pulse;
        }
        return alsa;
#else
        if (HasDeviceInput("sndio")) {
            return OpenDevice("sndio", options.id_.empty() ? "default" : options.id_, options, control);
        }
        if (!HasDeviceInput("oss") && options.id_.empty()) {
            return OpenPulseInput("");
        }
        return OpenDevice("oss", options.id_.empty() ? "/dev/dsp" : options.id_, options, control);
#endif
    }
    const auto* session = std::getenv("XDG_SESSION_TYPE");
    const auto* wayland = std::getenv("WAYLAND_DISPLAY");
    const auto* socket = std::getenv("WAYLAND_SOCKET");
    if ((session && std::string_view(session) == "wayland") || (wayland && *wayland) || (socket && *socket)) {
        return OpenWayland(options, control);
    }
#if !defined(NXR_CAPTURE_HAS_X11)
    if (!HasDeviceInput("x11grab")) {
        return OpenResult::Failure({ErrorCode::UNSUPPORTED, "No X11 capture backend in this build"});
    }
#endif
    const auto* display = std::getenv("DISPLAY");
    if (!display || !*display) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "There is no X11 display in the current session"});
    }
    std::uint64_t window = 0;
    if (options.source_ == Source::WINDOW) {
        window = ParseWindow(options.id_);
        if (!window || window > UINT32_MAX) {
            return OpenResult::Failure({ErrorCode::INVALID_ARGUMENT, "Window capture requires an X11 window ID"});
        }
    }
    const auto device = options.source_ == Source::SCREEN && !options.id_.empty() ? options.id_ : display;
#if defined(NXR_CAPTURE_HAS_X11)
    return OpenX11(options, device.c_str(), static_cast<std::uint32_t>(window));
#else
    return OpenDevice("x11grab", device, options, control, window);
#endif
#endif
}

}  // namespace XOS::Capture::Detail
