/**
 * @file clipboard.cc
 * @brief Implements Unicode clipboard exchange on the current Windows window station.
 */

#include "../../backend-internal.h"
#include "../../peripheral-native.h"
#include "../../../../../common/functional/scope-exit.h"
#include "status-error.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Opens the clipboard for the lifetime of a single synchronous operation.
 */
class ClipboardAccess final {
public:

    /**
     * @brief Acquires the current clipboard for a writing window or a read-only caller.
     * @param window Window that will own published data, or null when reading.
     */
    explicit ClipboardAccess(HWND window) : opened_(OpenClipboard(window) != FALSE) {
    }

    /**
     * @brief Releases clipboard access after rendering or reading the requested format.
     */
    ~ClipboardAccess() {
        if (opened_) {
            CloseClipboard();
        }
    }

    /**
     * @brief True when this operation owns clipboard access.
     */
    const bool opened_;
};

}  // namespace

/**
 * @brief Reads the clipboard sequence number without opening its contents.
 * @return The sequence number or an error for an inaccessible window station.
 */
Result<ClipboardStatus> ReadNativeClipboardStatus() {
    const auto revision = GetClipboardSequenceNumber();
    return revision ? Result<ClipboardStatus>(ClipboardStatus{revision})
                    : Result<ClipboardStatus>(Unavailable("The Windows clipboard is unavailable"));
}

/**
 * @brief Reads a bounded Unicode text item while holding clipboard access.
 * @return UTF-8 text or an empty optional when the format is unavailable.
 */
Result<std::optional<std::string>> ReadNativeClipboardText() {
    const ClipboardAccess clipboard(nullptr);
    if (!clipboard.opened_) {
        return WindowsStatusError(GetLastError());
    }
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        return std::nullopt;
    }
    const auto memory = GetClipboardData(CF_UNICODETEXT);
    if (!memory) {
        return WindowsStatusError(GetLastError());
    }
    const auto* start = static_cast<const wchar_t*>(GlobalLock(memory));
    if (!start) {
        return WindowsStatusError(GetLastError());
    }
    const XOS::Common::ScopeExit unlock([&]() noexcept { GlobalUnlock(memory); });
    const auto  count = std::min(GlobalSize(memory) / sizeof(wchar_t), kClipboardTextLimit + 1);
    const auto* end   = std::find(start, start + count, L'\0');
    if (end == start + count) {
        return Unavailable("Windows clipboard text is incomplete or exceeds 64 KiB");
    }
    if (end == start) {
        return std::optional<std::string>(std::in_place);
    }
    const auto units = static_cast<int>(end - start);
    const int  size  = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, start, units, nullptr, 0, nullptr, nullptr);
    if (size <= 0 || static_cast<std::size_t>(size) > kClipboardTextLimit) {
        return Unavailable("Windows clipboard text is invalid or exceeds 64 KiB");
    }
    std::string text(size, '\0');
    if (!WideCharToMultiByte(
            CP_UTF8, WC_ERR_INVALID_CHARS, start, units, text.data(), size, nullptr, nullptr)) {
        return WindowsStatusError(GetLastError());
    }
    return std::optional<std::string>(std::move(text));
}

/**
 * @brief Publishes a movable UTF-16 buffer owned by the Windows clipboard after success.
 * @param text Validated UTF-8 contents.
 * @return Publication result from the current window station.
 */
ActionResult WriteNativeClipboardText(std::string_view text) {
    const auto length = static_cast<int>(text.size());
    const int  units =
        text.empty()
             ? 0
             : MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, nullptr, 0);
    if (!text.empty() && units == 0) {
        return WindowsStatusError(GetLastError());
    }
    const auto memory =
        GlobalAlloc(GMEM_MOVEABLE, (static_cast<std::size_t>(units) + 1) * sizeof(wchar_t));
    if (!memory) {
        return WindowsStatusError(GetLastError());
    }
    XOS::Common::ScopeExit freeMemory([&]() noexcept { GlobalFree(memory); });
    auto*             buffer = static_cast<wchar_t*>(GlobalLock(memory));
    if (!buffer) {
        return WindowsStatusError(GetLastError());
    }
    const bool encoded =
        !units || MultiByteToWideChar(
                      CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, buffer, units) == units;
    buffer[units] = L'\0';
    GlobalUnlock(memory);
    if (!encoded) {
        return Unavailable("Could not encode Windows clipboard text");
    }

    // EmptyClipboard requires a real owner window before SetClipboardData can transfer ownership.
    const auto window = CreateWindowExW(
        0,
        L"STATIC",
        L"",
        0,
        0,
        0,
        0,
        0,
        HWND_MESSAGE,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr);
    if (!window) {
        return WindowsStatusError(GetLastError());
    }
    const XOS::Common::ScopeExit destroy([&]() noexcept { DestroyWindow(window); });
    const ClipboardAccess   clipboard(window);
    if (!clipboard.opened_ || !EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, memory)) {
        return WindowsStatusError(GetLastError());
    }
    freeMemory.Release();
    return std::monostate{};
}

}  // namespace XOS::Platform::Internal
