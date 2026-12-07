/**
 * @file win32-accessibility.cc
 * @brief Exercises the Skia scene from a separate Windows UI Automation client apartment.
 */

#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/base/element-group.h"
#include "ui/view/container/list-view.h"
#include "ui/view/controller/button.h"
#include "ui/view/controller/label.h"
#include "ui/view/controller/text-field.h"

#include <windows.h>
#include <uiautomation.h>
#include <wrl/client.h>

#include <chrono>
#include <future>
#include <string_view>
#include <thread>

namespace XOS::UI {
namespace {

using Microsoft::WRL::ComPtr;

/**
 * @brief Read the current name through the UI Automation client interface.
 * @param element Retained native client element.
 * @param name Expected UI Automation name.
 * @return True when the server publishes the expected name.
 */
bool HasName(IUIAutomationElement& element, std::wstring_view name) {
    BSTR       actual = nullptr;
    const auto status = element.get_CurrentName(&actual);
    const bool matches =
        SUCCEEDED(status) && actual && std::wstring_view(actual, SysStringLen(actual)) == name;
    SysFreeString(actual);
    return matches;
}

/**
 * @brief Locate a direct child by name in the native raw-view tree.
 * @param root Native client representation of the fixture window.
 * @param walker Client walker for the raw accessibility tree.
 * @param name Expected child name.
 * @return Matching element or an empty COM pointer.
 */
ComPtr<IUIAutomationElement>
FindChild(IUIAutomationElement& root, IUIAutomationTreeWalker& walker, std::wstring_view name) {
    ComPtr<IUIAutomationElement> child;
    if (FAILED(walker.GetFirstChildElement(&root, child.GetAddressOf()))) {
        return {};
    }
    while (child) {
        if (HasName(*child.Get(), name)) {
            return child;
        }
        ComPtr<IUIAutomationElement> next;
        if (FAILED(walker.GetNextSiblingElement(child.Get(), next.GetAddressOf()))) {
            return {};
        }
        child = std::move(next);
    }
    return {};
}

/**
 * @brief Inspect the native window and invoke a control and an offscreen logical row.
 * @param handle Fixture window owned by a different application thread.
 * @return True when native navigation, actions and password privacy work.
 */
bool CheckProvider(HWND handle) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IUIAutomation2> client;
    if (FAILED(CoCreateInstance(
            __uuidof(CUIAutomation),
            nullptr,
            CLSCTX_INPROC_SERVER,
            __uuidof(IUIAutomation2),
            reinterpret_cast<void**>(client.GetAddressOf()))) ||
        FAILED(client->put_ConnectionTimeout(2000)) ||
        FAILED(client->put_TransactionTimeout(2000))) {
        return false;
    }
    ComPtr<IUIAutomationElement>    root;
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(client->ElementFromHandle(handle, root.GetAddressOf())) || !root ||
        FAILED(client->get_RawViewWalker(walker.GetAddressOf())) || !walker) {
        return false;
    }
    const auto label    = FindChild(*root.Get(), *walker.Get(), L"Heading");
    const auto button   = FindChild(*root.Get(), *walker.Get(), L"Apply");
    const auto password = FindChild(*root.Get(), *walker.Get(), L"Secret");
    const auto list     = FindChild(*root.Get(), *walker.Get(), L"Rows");
    if (!label || !button || !password || !list) {
        return false;
    }
    BOOL             isPassword = FALSE;
    ComPtr<IUnknown> privateValue;
    password->GetCurrentPattern(UIA_ValuePatternId, privateValue.GetAddressOf());
    if (FAILED(password->get_CurrentIsPassword(&isPassword)) || !isPassword || privateValue) {
        return false;
    }
    ComPtr<IUIAutomationInvokePattern> invoke;
    if (FAILED(button->GetCurrentPatternAs(
            UIA_InvokePatternId,
            __uuidof(IUIAutomationInvokePattern),
            reinterpret_cast<void**>(invoke.GetAddressOf()))) ||
        !invoke || FAILED(invoke->Invoke())) {
        return false;
    }
    ComPtr<IUIAutomationElement> row;
    if (FAILED(walker->GetLastChildElement(list.Get(), row.GetAddressOf())) || !row ||
        !HasName(*row.Get(), L"Row 49999")) {
        return false;
    }
    BOOL                                   offscreen = FALSE;
    ComPtr<IUIAutomationScrollItemPattern> scroll;
    return SUCCEEDED(row->get_CurrentIsOffscreen(&offscreen)) && offscreen &&
           SUCCEEDED(row->GetCurrentPatternAs(
               UIA_ScrollItemPatternId,
               __uuidof(IUIAutomationScrollItemPattern),
               reinterpret_cast<void**>(scroll.GetAddressOf()))) &&
           scroll && SUCCEEDED(scroll->ScrollIntoView()) &&
           SUCCEEDED(row->get_CurrentIsOffscreen(&offscreen)) && !offscreen;
}

}

/**
 * @brief Run a native UI Automation client while the window thread pumps provider callbacks.
 * @param app Native Win32 application hosting the fixture.
 * @return True when the window exposes live controls and virtual rows to Windows.
 */
bool CheckWin32Accessibility(Application& app) {
    using namespace std::chrono_literals;
    auto window = app.OpenWindow(
        {.title_       = "NXR Win32 accessibility",
         .width_       = 420,
         .height_      = 260,
         .render_mode_ = RenderMode::CPU});
    auto root     = std::make_shared<ElementGroup>();
    auto label    = std::make_shared<Label>("Heading");
    auto button   = std::make_shared<Button>("Apply");
    auto password = std::make_shared<TextField>();
    auto list     = std::make_shared<ListView>();
    if (!window || !label->SetSize({120, 28}) || !button->SetSize({120, 28}) ||
        !password->SetSize({120, 28}) || !list->SetSize({200, 100}) ||
        !password->SetInputType(TextField::InputType::PASSWORD) || !password->SetText("private") ||
        !password->SetAttribute("accessibility-label", "Secret") ||
        !list->SetAttribute("accessibility-label", "Rows") ||
        !list->SetItems(
            50000, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {}) ||
        !root->AddChild(label) || !root->AddChild(button) || !root->AddChild(password) ||
        !root->AddChild(list)) {
        return false;
    }
    list->SetAccessibleRows([](std::size_t index) { return "Row " + std::to_string(index); });
    unsigned clicks = 0;
    button->SetOnClick([&] { ++clicks; });
    const auto host    = ElementHost::Attach(window, root);
    auto*      handle  = FindWindowW(nullptr, L"NXR Win32 accessibility");
    DWORD      process = 0;
    if (!host || !handle || !GetWindowThreadProcessId(handle, &process) ||
        process != GetCurrentProcessId()) {
        return false;
    }
    const auto deadline = Window::Clock::now() + 2s;
    while (list->GetBounds().isEmpty() && Window::Clock::now() < deadline && app.Pump(15ms)) {
    }
    if (list->GetBounds().isEmpty()) {
        return false;
    }
    std::packaged_task<bool()> test([handle] {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
            return false;
        }
        bool passed = false;
        try {
            passed = CheckProvider(handle);
        } catch (...) {
        }
        CoUninitialize();
        return passed;
    });
    auto                       result = test.get_future();
    std::jthread               client(std::move(test));
    while (result.wait_for(0ms) != std::future_status::ready && app.Pump(15ms)) {
    }
    const bool passed = result.get() && clicks == 1 && list->GetRealizedCount() < 18;
    window->Close();
    return passed;
}

}
