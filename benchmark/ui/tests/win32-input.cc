/**
 * @file win32-input.cc
 * @brief Verifies Win32 character input across logical and native focus changes.
 */

#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/text-field.h"

#include "../../../common/functional/scope-exit.h"

#include <windows.h>

namespace XOS::UI {

/**
 * @brief Send UTF-16 character messages through the production Win32 window procedure.
 * @param app Current Win32 test application.
 * @return True when partial characters stay within their original focus session.
 */
bool CheckWin32Input(Application& app) {
    using namespace std::chrono_literals;
    auto window = app.OpenWindow({.title_ = "NXR native text focus check"});
    if (!window) {
        return false;
    }
    const XOS::Common::ScopeExit closeWindow([&]() noexcept { window->Close(); });
    const auto native = FindWindowW(nullptr, L"NXR native text focus check");
    if (!native) {
        return false;
    }
    auto root   = std::make_shared<ElementGroup>();
    auto first  = std::make_shared<TextField>();
    auto second = std::make_shared<TextField>();
    if (!root->AddChild(first) || !root->AddChild(second)) {
        return false;
    }
    auto host = ElementHost::Attach(window, root);
    window->SetVSyncEnabled(false);
    const auto deadline = Window::Clock::now() + 2s;
    while (first->GetBounds().isEmpty() && Window::Clock::now() < deadline && app.Pump(20ms)) {
    }
    SetFocus(native);
    if (GetFocus() != native || first->GetBounds().isEmpty() || !first->RequestFocus()) {
        return false;
    }

    // The two WM_CHAR messages that form U+1F600 must reach the same logical editor.
    constexpr WPARAM kHigh = 0xd83d;
    constexpr WPARAM kLow  = 0xde00;
    SendMessageW(native, WM_CHAR, kHigh, 0);
    if (!second->RequestFocus()) {
        return false;
    }
    SendMessageW(native, WM_CHAR, kLow, 0);
    if (!first->GetText().empty() || !second->GetText().empty()) {
        return false;
    }

    // Losing HWND focus must also discard a partial character in the retained editor.
    SendMessageW(native, WM_CHAR, kHigh, 0);
    SetFocus(nullptr);
    SetFocus(native);
    SendMessageW(native, WM_CHAR, kLow, 0);
    if (GetFocus() != native || !second->GetText().empty()) {
        return false;
    }

    SendMessageW(native, WM_CHAR, kHigh, 0);
    SendMessageW(native, WM_CHAR, kLow, 0);
    if (second->GetText() != "\xf0\x9f\x98\x80") {
        return false;
    }
    SendMessageW(native, WM_KEYDOWN, VK_BACK, 0);
    return second->GetText().empty();
}

}
