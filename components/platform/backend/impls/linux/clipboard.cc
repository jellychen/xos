/**
 * @file clipboard.cc
 * @brief Reads and writes the local Wayland or X11 clipboard through desktop helpers.
 */

#include "clipboard-observation.h"
#include "commands.h"
#include "x11-display.h"
#include "../../backend-internal.h"
#include "../../peripheral-native.h"
#include "../../../../../common/strings/split.h"
#include "../../../../../common/strings/utf8.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <mutex>

namespace XOS::Platform::Internal {
namespace {

// The revision is shared by the notification worker and the metadata readers.
std::atomic<std::uint64_t> revision{0};

/**
 * @brief Checks whether this process is connected to a Wayland session.
 * @return True when a Wayland display or inherited socket was provided.
 */
bool HasWayland() {
    const char* display = std::getenv("WAYLAND_DISPLAY");
    const char* socket  = std::getenv("WAYLAND_SOCKET");
    return (display && *display) || (socket && *socket);
}

/**
 * @brief Queries advertised formats without transferring the current selection.
 * @param wayland True for wl-clipboard, false for the X11 helper.
 * @return Advertised formats or an error querying the selection.
 */
Result<std::string> ListClipboardTypes(bool wayland) {
    using namespace std::chrono_literals;
    if (wayland) {
        return RunLinuxCommand("wl-paste", {"--list-types"}, 2s);
    }
    return RunLinuxCommand("xclip", {"-selection", "clipboard", "-out", "-target", "TARGETS"}, 2s);
}

/**
 * @brief Recognizes a helper reporting that there is no current selection.
 * @param error Error obtained from a metadata-only query.
 * @return True when the desktop is available and the requested selection is empty.
 */
bool IsEmptySelection(const Error& error) {
    return error.message_.find("Nothing is copied") != std::string::npos ||
           error.message_.find("target TARGETS not available") != std::string::npos;
}

/**
 * @brief Checks whether a failed transfer represents an empty or non-text selection.
 * @return True when a metadata-only probe finds no supported representation.
 */
bool WaylandClipboardHasNoText() {
    const auto types = ListClipboardTypes(true);
    if (const auto* output = std::get_if<std::string>(&types)) {
        return !std::ranges::any_of(XOS::Common::SplitLines(*output), [](std::string_view type) {
            return type.starts_with("text/") || type == "UTF8_STRING" || type == "STRING" ||
                   type == "TEXT";
        });
    }
    return IsEmptySelection(std::get<Error>(types));
}

/**
 * @brief Reads one advertised X11 text target and converts legacy STRING to UTF-8.
 * @return Text when a compatible target is available, or a portable access error.
 */
Result<std::optional<std::string>> ReadX11ClipboardText() {
    using namespace std::chrono_literals;
    const auto formats = ListClipboardTypes(false);
    if (const auto* error = std::get_if<Error>(&formats)) {
        if (IsEmptySelection(*error)) {
            return std::nullopt;
        }
        return Error{error->code_, "The X11 clipboard formats could not be read"};
    }
    const auto targets = XOS::Common::SplitLines(std::get<std::string>(formats));
    // Some selection owners return their payload even when the requested target is unsupported.
    for (std::string_view format :
         {"UTF8_STRING", "text/plain;charset=utf-8", "text/plain", "STRING"}) {
        if (std::ranges::find(targets, format) == targets.end()) {
            continue;
        }
        auto result = RunLinuxClipboardReader(
            "xclip", {"-selection", "clipboard", "-out", "-target", std::string(format)}, 2s);
        if (const auto* error = std::get_if<Error>(&result)) {
            return Error{error->code_, "The local Linux clipboard could not be read"};
        }
        auto& output = std::get<std::string>(result);
        if (format == "STRING") {
            std::string utf8;
            utf8.reserve(output.size());
            for (const unsigned char byte : output) {
                if (!XOS::Common::AppendUtf8(utf8, byte) || utf8.size() > kClipboardTextLimit) {
                    return Unavailable("Clipboard text exceeds 64 KiB");
                }
            }
            output = std::move(utf8);
        }
        return std::optional<std::string>(std::move(output));
    }
    return std::nullopt;
}

}  // namespace

/**
 * @brief Returns the process-local clipboard revision without acquiring content reader locks.
 * @return Current revision metadata.
 */
ClipboardStatus LinuxClipboardRevision() {
    return ClipboardStatus{revision.load()};
}

/**
 * @brief Advances the process-local clipboard revision after an observable change.
 * @return Updated revision metadata.
 */
ClipboardStatus AdvanceLinuxClipboardRevision() {
    return ClipboardStatus{++revision};
}

/**
 * @brief Checks clipboard status access without fetching selection contents.
 * @return Availability of the native metadata reader or the local clipboard helper.
 */
Availability LinuxClipboardStatusAvailability() {
    if (ReadX11ClipboardStatus()) {
        return Availability::AVAILABLE;
    }
    const bool wayland = HasWayland();
    if (!wayland && !HasLocalX11()) {
        return Availability::UNAVAILABLE;
    }
    const auto  types = ListClipboardTypes(wayland);
    const auto* error = std::get_if<Error>(&types);
    return !error || IsEmptySelection(*error) ? Availability::AVAILABLE : ErrorAvailability(*error);
}

/**
 * @brief Checks local clipboard writer availability without transferring selection data.
 * @return Available when the session has the appropriate local writer helper.
 */
Availability LinuxClipboardWriteAvailability() {
    if (HasWayland()) {
        return HasLinuxCommand("wl-copy") ? Availability::AVAILABLE : Availability::UNAVAILABLE;
    }
    return HasLocalX11() && HasLinuxCommand("xclip") ? Availability::AVAILABLE
                                                     : Availability::UNAVAILABLE;
}

/**
 * @brief Reads only plain text without appending a helper-generated newline.
 * @return Clipboard text, no compatible selection, or a local session error.
 */
Result<std::optional<std::string>> ReadNativeClipboardText() {
    using namespace std::chrono_literals;
    if (!HasWayland()) {
        if (HasLocalX11() && HasLinuxCommand("xclip")) {
            return ReadX11ClipboardText();
        }
        return Unavailable("No local Linux clipboard reader is available");
    }
    if (!HasLinuxCommand("wl-paste")) {
        return Unavailable("No local Linux clipboard reader is available");
    }
    auto result = RunLinuxClipboardReader("wl-paste", {"--no-newline", "--type", "text"}, 2s);
    if (auto* text = std::get_if<std::string>(&result)) {
        return std::optional<std::string>(std::move(*text));
    }
    const auto& error = std::get<Error>(result);
    // A failed transfer can contain a partial payload. Inspect only advertised formats.
    if (error.message_ == "The system helper exited unsuccessfully" &&
        WaylandClipboardHasNoText()) {
        return std::nullopt;
    }
    return Error{error.code_, "The local Linux clipboard could not be read"};
}

/**
 * @brief Publishes text on the current local display server.
 * @param text Validated UTF-8 provided through private standard input.
 * @return Success after publication or a local helper error.
 */
ActionResult WriteNativeClipboardText(std::string_view text) {
    if (HasWayland() && HasLinuxCommand("wl-copy")) {
        return RunLinuxClipboardWriter("wl-copy", {"--type", "text/plain;charset=utf-8"}, text);
    }
    if (HasLocalX11() && HasLinuxCommand("xclip")) {
        return RunLinuxClipboardWriter("xclip", {"-selection", "clipboard", "-in"}, text);
    }
    return Unavailable("Install wl-clipboard or xclip for the current Linux desktop session");
}

/**
 * @brief Samples text changes when the desktop does not expose a clipboard revision.
 * @return A process-local revision that exposes neither contents nor their fingerprint.
 */
Result<ClipboardStatus> ReadNativeClipboardStatus() {
    if (const auto native = ReadX11ClipboardStatus()) {
        return *native;
    }
    static std::mutex                 mutex;
    static std::optional<std::size_t> last;
    std::lock_guard                   lock(mutex);
    const auto                        result = ReadNativeClipboardText();
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto& text = std::get<std::optional<std::string>>(result);
    const auto  fingerprint =
        text ? std::optional<std::size_t>(std::hash<std::string_view>{}(*text)) : std::nullopt;
    if (last != fingerprint) {
        last = fingerprint;
        return AdvanceLinuxClipboardRevision();
    }
    return LinuxClipboardRevision();
}

}  // namespace XOS::Platform::Internal
