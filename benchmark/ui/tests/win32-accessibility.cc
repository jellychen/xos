/**
 * @file win32-accessibility.cc
 * @brief Exercises the Skia scene from a separate Windows UI Automation client apartment.
 */

#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/base/element-group.h"
#include "ui/view/controller/container/list-view.h"
#include "ui/view/controller/basic/button.h"
#include "ui/view/controller/basic/combo-box.h"
#include "ui/view/controller/basic/image.h"
#include "ui/view/controller/basic/label.h"
#include "ui/view/controller/basic/slider.h"
#include "ui/view/controller/basic/text-field.h"

#include "../../../common/functional/scope-exit.h"

#include <windows.h>
#include <ole2.h>
#include <uiautomation.h>
#include <wrl/client.h>

#include <atomic>
#include <chrono>
#include <future>
#include <string_view>
#include <thread>

namespace XOS::UI {
namespace {

using Microsoft::WRL::ComPtr;

/**
 * @brief Records native fragment updates reported to the automation client.
 */
class StructureObserver final : public IUIAutomationStructureChangedEventHandler {
public:

    /**
     * @brief Return a retained interface for COM registration.
     * @param iid Requested interface identifier.
     * @param result Output interface pointer.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (!result) {
            return E_POINTER;
        }
        *result = nullptr;
        if (iid != __uuidof(IUnknown) &&
            iid != __uuidof(IUIAutomationStructureChangedEventHandler)) {
            return E_NOINTERFACE;
        }
        *result = static_cast<IUIAutomationStructureChangedEventHandler*>(this);
        AddRef();
        return S_OK;
    }

    /** @brief Retain the observer. @return Updated reference count. */
    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++references_;
    }

    /** @brief Release the observer. @return Updated reference count. */
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --references_;
        if (!remaining) {
            delete this;
        }
        return remaining;
    }

    /**
     * @brief Observe a native invalidation of the fragment's children.
     * @param sender Native event source.
     * @param changeType Type of structure update.
     * @param runtimeId Optional affected child identifier.
     * @return COM success.
     */
    HRESULT STDMETHODCALLTYPE HandleStructureChangedEvent(
        IUIAutomationElement* sender,
        StructureChangeType   changeType,
        SAFEARRAY*            runtimeId) override {
        static_cast<void>(sender);
        static_cast<void>(runtimeId);
        if (changeType == StructureChangeType_ChildrenInvalidated) {
            received_ = true;
        }
        return S_OK;
    }

    /**
     * @brief Give the UI thread time to commit the changed model and send its notification.
     * @return True when the native callback arrived before the fixture deadline.
     */
    [[nodiscard]] bool Wait() const {
        using namespace std::chrono_literals;
        const auto deadline = Window::Clock::now() + 2s;
        while (!received_ && Window::Clock::now() < deadline) {
            std::this_thread::sleep_for(5ms);
        }
        return received_;
    }

private:

    /**
     * @brief COM references shared across the UI Automation client and callback threads.
     */
    std::atomic<ULONG> references_{1};

    /**
     * @brief Whether the callback observed the expected invalidation event.
     */
    std::atomic_bool received_ = false;
};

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
    for (std::size_t index = 0; child && index < 64; ++index) {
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
    ComPtr<IUIAutomation2> client;
    if (FAILED(CoCreateInstance(
            __uuidof(CUIAutomation8),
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
    const auto note     = FindChild(*root.Get(), *walker.Get(), L"Note");
    const auto list     = FindChild(*root.Get(), *walker.Get(), L"Rows");
    if (!label || !button || !password || !note || !list) {
        return false;
    }
    const auto image = FindChild(*root.Get(), *walker.Get(), L"Logo");
    const auto combo = FindChild(*root.Get(), *walker.Get(), L"Theme");
    CONTROLTYPEID role = 0;
    BOOL canFocus = TRUE, readOnlyChoice = FALSE;
    ComPtr<IUIAutomationExpandCollapsePattern> popup;
    ComPtr<IUIAutomationValuePattern> choice;
    if (!image || FAILED(image->get_CurrentControlType(&role)) || role != UIA_ImageControlTypeId ||
        FAILED(image->get_CurrentIsKeyboardFocusable(&canFocus)) || canFocus ||
        !combo || FAILED(combo->get_CurrentControlType(&role)) || role != UIA_ComboBoxControlTypeId ||
        FAILED(combo->GetCurrentPatternAs(UIA_ExpandCollapsePatternId,
            __uuidof(IUIAutomationExpandCollapsePattern), reinterpret_cast<void**>(popup.GetAddressOf()))) ||
        FAILED(combo->GetCurrentPatternAs(UIA_ValuePatternId,
            __uuidof(IUIAutomationValuePattern), reinterpret_cast<void**>(choice.GetAddressOf()))) ||
        !popup || !choice || FAILED(choice->get_CurrentIsReadOnly(&readOnlyChoice)) || !readOnlyChoice) return false;
    const auto hasChoice = [&] {
        BSTR value = nullptr;
        const auto status = choice->get_CurrentValue(&value);
        const bool ok = SUCCEEDED(status) && value && std::wstring_view(value, SysStringLen(value)) == L"Dark";
        SysFreeString(value);
        return ok;
    };
    ExpandCollapseState state{};
    if (!hasChoice() || FAILED(popup->get_CurrentExpandCollapseState(&state)) ||
        state != ExpandCollapseState_Collapsed || FAILED(popup->Expand()) || FAILED(popup->Expand()) ||
        FAILED(popup->get_CurrentExpandCollapseState(&state)) || state != ExpandCollapseState_Expanded ||
        FAILED(popup->Collapse()) || FAILED(popup->Collapse()) ||
        FAILED(popup->get_CurrentExpandCollapseState(&state)) || state != ExpandCollapseState_Collapsed ||
        !hasChoice()) return false;
    for (const auto* name : {L"Volume", L"Transfer", L"Locked"}) {
        const auto control = FindChild(*root.Get(), *walker.Get(), name);
        const bool progress = std::wstring_view(name) == L"Transfer";
        const bool disabled = std::wstring_view(name) == L"Locked";
        ComPtr<IUIAutomationRangeValuePattern> range;
        CONTROLTYPEID type = 0;
        BOOL readOnly = FALSE, focusable = FALSE, enabled = FALSE;
        double current = 0, minimum = -1, maximum = -1;
        if (!control || FAILED(control->get_CurrentControlType(&type)) ||
            type != (progress ? UIA_ProgressBarControlTypeId : UIA_SliderControlTypeId) ||
            FAILED(control->get_CurrentIsKeyboardFocusable(&focusable)) ||
            !!focusable != (!progress && !disabled) ||
            FAILED(control->get_CurrentIsEnabled(&enabled)) || !!enabled == disabled ||
            FAILED(control->GetCurrentPatternAs(UIA_RangeValuePatternId,
                __uuidof(IUIAutomationRangeValuePattern), reinterpret_cast<void**>(range.GetAddressOf()))) ||
            !range || FAILED(range->get_CurrentValue(&current)) || current != .25 ||
            FAILED(range->get_CurrentMinimum(&minimum)) || minimum != 0 ||
            FAILED(range->get_CurrentMaximum(&maximum)) || maximum != 1 ||
            FAILED(range->get_CurrentIsReadOnly(&readOnly)) || !!readOnly != (progress || disabled)) {
            return false;
        }
        if (readOnly) {
            if (SUCCEEDED(range->SetValue(.75))) return false;
        } else {
            double smallStep = 0, largeStep = 0;
            if (FAILED(range->get_CurrentSmallChange(&smallStep)) || smallStep != .01 ||
                FAILED(range->get_CurrentLargeChange(&largeStep)) || largeStep != .1 ||
                SUCCEEDED(range->SetValue(1.5)) || FAILED(range->SetValue(.75))) return false;
        }
        if (FAILED(range->get_CurrentValue(&current)) || current != (readOnly ? .25 : .75)) return false;
    }
    BOOL buttonEnabled = FALSE, buttonFocusable = TRUE;
    if (FAILED(button->get_CurrentIsEnabled(&buttonEnabled)) || !buttonEnabled ||
        FAILED(button->get_CurrentIsKeyboardFocusable(&buttonFocusable)) || buttonFocusable) return false;
    BOOL             isPassword = FALSE;
    ComPtr<IUnknown> privateValue;
    password->GetCurrentPattern(UIA_ValuePatternId, privateValue.GetAddressOf());
    if (FAILED(password->get_CurrentIsPassword(&isPassword)) || !isPassword || privateValue) {
        return false;
    }
    ComPtr<IUIAutomationValuePattern> value;
    if (FAILED(note->GetCurrentPatternAs(
            UIA_ValuePatternId,
            __uuidof(IUIAutomationValuePattern),
            reinterpret_cast<void**>(value.GetAddressOf()))) ||
        !value) {
        return false;
    }
    const auto replacement = SysAllocString(L"Edited");
    if (!replacement) {
        return false;
    }
    const auto editResult = value->SetValue(replacement);
    SysFreeString(replacement);
    if (FAILED(editResult)) {
        return false;
    }
    ComPtr<IUIAutomationElement> oldRow;
    if (FAILED(walker->GetLastChildElement(list.Get(), oldRow.GetAddressOf())) || !oldRow ||
        !HasName(*oldRow.Get(), L"Row 49999")) {
        return false;
    }
    ComPtr<StructureObserver> observer;
    observer.Attach(new StructureObserver());
    if (FAILED(client->AddStructureChangedEventHandler(
            root.Get(), TreeScope_Subtree, nullptr, observer.Get()))) {
        return false;
    }
    const Common::ScopeExit removeObserver(
        [&]() noexcept { client->RemoveStructureChangedEventHandler(root.Get(), observer.Get()); });
    ComPtr<IUIAutomationInvokePattern> invoke;
    if (FAILED(button->GetCurrentPatternAs(
            UIA_InvokePatternId,
            __uuidof(IUIAutomationInvokePattern),
            reinterpret_cast<void**>(invoke.GetAddressOf()))) ||
        !invoke || FAILED(invoke->Invoke()) || !observer->Wait()) {
        return false;
    }
    BSTR       staleName   = nullptr;
    const auto staleResult = oldRow->get_CurrentName(&staleName);
    const bool staleNameExposed =
        SUCCEEDED(staleResult) && staleName && SysStringLen(staleName) != 0;
    SysFreeString(staleName);
    if (staleNameExposed) {
        return false;
    }
    ComPtr<IUIAutomationElement> row;
    if (FAILED(walker->GetLastChildElement(list.Get(), row.GetAddressOf())) || !row ||
        !HasName(*row.Get(), L"Row 50000")) {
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
         .height_      = 440,
         .render_mode_ = RenderMode::CPU});
    auto root     = std::make_shared<ElementGroup>();
    auto label    = std::make_shared<Label>("Heading");
    auto button   = std::make_shared<Button>("Apply");
    auto password = std::make_shared<TextField>();
    auto note     = std::make_shared<TextField>();
    auto list     = std::make_shared<ListView>();
    auto combo    = std::make_shared<ComboBox>();
    auto image    = std::make_shared<ImageView>();
    auto slider   = std::make_shared<Slider>();
    auto locked   = std::make_shared<Slider>();
    auto progress = std::make_shared<ProgressBar>();
    locked->SetEnabled(false);
    button->SetFocusable(false);
    for (ProgressBar* control : {static_cast<ProgressBar*>(slider.get()), progress.get(),
                                 static_cast<ProgressBar*>(locked.get())}) {
        if (!control->SetSize({160, 28})) return false;
        control->SetValue(.25f);
    }
    unsigned changes = 0;
    slider->SetOnValueChanged([&](float) { ++changes; });
    if (!window || !label->SetSize({120, 28}) || !button->SetSize({120, 28}) ||
        !password->SetSize({120, 28}) || !note->SetSize({120, 28}) || !list->SetSize({200, 100}) ||
        !password->SetInputType(TextField::InputType::PASSWORD) || !password->SetText("private") ||
        !password->SetAttribute("accessibility-label", "Secret") ||
        !note->SetAttribute("accessibility-label", "Note") || !note->SetText("Before") ||
        !list->SetAttribute("accessibility-label", "Rows") ||
        !list->SetItems(
            50000, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {}) ||
        !root->AddChild(label) || !root->AddChild(button) || !root->AddChild(password) ||
        !slider->SetAttribute("accessibility-label", "Volume") ||
        !locked->SetAttribute("accessibility-label", "Locked") ||
        !progress->SetAttribute("accessibility-label", "Transfer") ||
        !root->AddChild(note) || !root->AddChild(slider) || !root->AddChild(progress) ||
        !root->AddChild(locked) || !root->AddChild(list) ||
        !combo->SetSize({180, 32}) || !combo->SetItems({"Light", "Dark"}) ||
        !combo->SetSelectedIndex(1) || !combo->SetAttribute("accessibility-label", "Theme") ||
        !image->SetSize({48, 32}) || !image->SetAttribute("accessibility-label", "Logo") ||
        !root->AddChild(combo) || !root->AddChild(image)) {
        return false;
    }
    list->SetAccessibleRows([](std::size_t index) { return "Row " + std::to_string(index); });
    unsigned clicks = 0;
    button->SetOnClick([&] {
        if (list->SetItems(
                50001, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {})) {
            ++clicks;
        }
    });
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
    const bool passed = result.get() && clicks == 1 && changes == 1 && slider->GetValue() == .75f &&
                        progress->GetValue() == .25f && locked->GetValue() == .25f && note->GetText() == "Edited" &&
                        note->RequestFocus() && host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                        note->GetText() == "Before" && list->GetRealizedCount() < 18;
    window->Close();
    return passed;
}

}
