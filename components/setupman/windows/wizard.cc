/**
 * @file wizard.cc
 * @brief Hosts the GDI+ installer and its current-user folder picker.
 */

#include "artwork.h"

#include "editor.h"
#include "language.h"
#include "shell.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <thread>

#include <commctrl.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Private worker notifications delivered to the UI thread.
 */
constexpr UINT kProgress = WM_APP + 1;
constexpr UINT kFinished = WM_APP + 2;

/**
 * @brief Track controls and the single active operation for the window lifetime.
 */
struct Wizard {
    /**
     * @brief Editable settings, immutable while the installer thread is running.
     */
    Installation plan_;

    /**
     * @brief Main window, directory editor, action button and owned editor font.
     */
    HWND  window_ = nullptr;
    HWND  editor_ = nullptr;
    HWND  action_ = nullptr;
    HFONT font_   = nullptr;

    /**
     * @brief Logical scale and stage, from -1 for editing through 100 for completion.
     */
    float scale_    = 1;
    int   progress_ = -1;

    /**
     * @brief Worker joined before reading its error or destroying the window.
     */
    std::thread worker_;
    std::string error_;
};

/**
 * @brief Convert a layout coordinate to a physical pixel.
 * @param wizard Window state.
 * @param value Logical distance.
 * @return Rounded device distance.
 */
int Pixels(const Wizard& wizard, int value) noexcept {
    return static_cast<int>(std::lround(value * wizard.scale_));
}

/**
 * @brief Obtain the complete directory editor text without a fixed MAX_PATH buffer.
 * @param editor Native Unicode edit control.
 * @return Owned native path.
 */
fs::path Directory(HWND editor) {
    /*
     * Reserve one additional character for the Win32 terminator.
     */
    std::wstring text(GetWindowTextLengthW(editor) + 1, L'\0');
    const int    length = GetWindowTextW(editor, text.data(), static_cast<int>(text.size()));
    text.resize(length);
    return text;
}

/**
 * @brief Open the system folder dialog and keep the previous edit on cancellation.
 * @param wizard Window owning the modal dialog.
 * @throws std::exception If the shell cannot provide a filesystem folder.
 */
void Browse(Wizard& wizard) {
    const auto path = Pick(
        wizard.window_,
        Directory(wizard.editor_),
        wizard.plan_.labels_.at("pick_folder").c_str(),
        wizard.plan_.labels_.at("select").c_str(),
        nullptr);
    if (path.empty()) {
        return;
    }
    SetWindowTextW(wizard.editor_, path.c_str());
    SetFocus(wizard.editor_);
    SendMessageW(wizard.editor_, EM_SETSEL, 0, -1);
}

/**
 * @brief Create a tab-accessible control at scaled coordinates.
 * @param wizard Parent window state.
 * @param id Control identifier, zero for the directory input.
 * @param caption Initial display text.
 * @param x Left coordinate.
 * @param y Top coordinate.
 * @param width Logical width.
 * @param height Logical height.
 * @return Borrowed child window owned by the parent.
 * @throws std::exception On control creation failure.
 */
HWND Control(
    const Wizard&  wizard,
    int            id,
    const wchar_t* caption,
    int            x,
    int            y,
    int            width,
    int            height) {
    /*
     * Place body controls below the inset reserved for the custom window commands.
     */
    const auto child = CreateWindowExW(
        0,
        id ? L"BUTTON" : L"EDIT",
        caption,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | (id ? BS_OWNERDRAW : ES_AUTOHSCROLL),
        Pixels(wizard, x),
        Pixels(wizard, y + kInset),
        Pixels(wizard, width),
        Pixels(wizard, height),
        wizard.window_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr),
        nullptr);
    Require(child != nullptr, Localize("无法创建安装控件。", "Cannot create installer controls."));
    return child;
}

/**
 * @brief Show the controls for the current wizard stage.
 * @param wizard UI state owned by the message loop.
 */
void Refresh(Wizard& wizard) {
    /*
     * Only the configuration stage accepts edits to the worker's inputs.
     */
    const bool editing = wizard.progress_ < 0;
    const bool done    = wizard.progress_ == 100;
    for (const auto control :
         {wizard.editor_,
          GetDlgItem(wizard.window_, kBrowse),
          GetDlgItem(wizard.window_, kDesktop),
          GetDlgItem(wizard.window_, kMenu)}) {
        ShowWindow(control, editing ? SW_SHOW : SW_HIDE);
    }
    SetWindowTextW(wizard.action_, wizard.plan_.labels_.at(done ? "launch" : "install").c_str());
    ShowWindow(wizard.action_, editing || done ? SW_SHOW : SW_HIDE);
    const auto cancel = GetDlgItem(wizard.window_, kCancel);
    SetWindowTextW(cancel, wizard.plan_.labels_.at(done ? "close" : "cancel").c_str());
    ShowWindow(cancel, editing || done ? SW_SHOW : SW_HIDE);
    if (editing || done) {
        SetFocus(wizard.action_);
    }
    InvalidateRect(wizard.window_, nullptr, FALSE);
}

/**
 * @brief Run the filesystem work off the UI thread and notify after COM cleanup.
 * @param wizard Stable state owned by the window until this thread is joined.
 */
void RunWorker(Wizard& wizard) {
    /*
     * Shortcut creation requires COM on the worker, independent of the UI apartment.
     */
    const auto status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    try {
        Require(
            SUCCEEDED(status),
            Localize("无法初始化系统组件。", "Cannot initialize shell components."));
        Install(wizard.plan_, [window = wizard.window_](int percent) {
            PostMessageW(window, kProgress, percent, 0);
        });
    } catch (const std::exception& error) {
        wizard.error_ = error.what();
    }
    if (SUCCEEDED(status)) {
        CoUninitialize();
    }
    PostMessageW(wizard.window_, kFinished, 0, 0);
}

/**
 * @brief Process button activation without blocking repaints during installation.
 * @param wizard Active window state.
 * @param id Button identifier.
 * @throws std::exception On invalid folders, thread startup or application launch failure.
 */
void Activate(Wizard& wizard, int id) {
    /*
     * Do not mutate setup options while extraction uses the same plan.
     */
    auto& plan = wizard.plan_;
    if (id == kMinimize) {
        ShowWindow(wizard.window_, SW_MINIMIZE);
        return;
    }
    if (id == kCancel || id == kClose) {
        SendMessageW(wizard.window_, WM_CLOSE, 0, 0);
        return;
    }
    if (wizard.worker_.joinable()) {
        return;
    }
    if (id == kInstall && wizard.progress_ == 100) {
        const auto target = plan.directory_ / plan.entry_;
        Require(
            reinterpret_cast<INT_PTR>(ShellExecuteW(
                wizard.window_,
                L"open",
                target.c_str(),
                nullptr,
                target.parent_path().c_str(),
                SW_SHOWNORMAL)) > 32,
            Localize("无法启动应用。", "Cannot open the application."));
        DestroyWindow(wizard.window_);
    } else if (id == kInstall) {
        plan.directory_ = Directory(wizard.editor_).lexically_normal();
        wizard.error_.clear();
        wizard.worker_   = std::thread(RunWorker, std::ref(wizard));
        wizard.progress_ = 0;
        Refresh(wizard);
    } else if (id == kBrowse) {
        Browse(wizard);
    } else if (id == kDesktop || id == kMenu) {
        auto& choice = id == kDesktop ? plan.desktop_ : plan.menu_;
        choice       = !choice;
        InvalidateRect(GetDlgItem(wizard.window_, id), nullptr, FALSE);
    }
}

/**
 * @brief Dispatch system messages and serialize UI updates on the window thread.
 * @param window Native wizard handle.
 * @param message Windows message code.
 * @param word Message-specific value.
 * @param data Message-specific pointer or value.
 * @return Windows message result.
 */
LRESULT CALLBACK Dispatch(HWND window, UINT message, WPARAM word, LPARAM data) {
    if (message == WM_NCCREATE) {
        SetWindowLongPtrW(
            window,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(data)->lpCreateParams));
    }

    /*
     * Messages sent before WM_NCCREATE have no associated application state.
     */
    auto* wizard = reinterpret_cast<Wizard*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!wizard) {
        return DefWindowProcW(window, message, word, data);
    }
    try {
        switch (message) {
        /*
         * Claim the entire frame. Return HTCAPTION only over the non-interactive
         * header so Windows still handles dragging and the caption context menu.
         */
        case WM_NCCALCSIZE:
        case WM_NCPAINT:    return 0;
        case WM_NCACTIVATE: return DefWindowProcW(window, message, word, -1);
        case WM_NCHITTEST:  {
            POINT point{static_cast<short>(LOWORD(data)), static_cast<short>(HIWORD(data))};
            ScreenToClient(window, &point);
            if (point.y < Pixels(*wizard, kCommandHeight) &&
                point.x >= Pixels(*wizard, kWidth - 2 * kCommandWidth)) {
                return HTCLIENT;
            }
            return point.y < Pixels(*wizard, kHeaderHeight) ? HTCAPTION : HTCLIENT;
        }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT:      {
            /*
             * Draw into the invalid region, excluding native child controls.
             */
            PAINTSTRUCT paint{};
            const auto  dc = BeginPaint(window, &paint);
            PaintPage(
                dc,
                wizard->scale_,
                wizard->plan_,
                wizard->progress_,
                GetFocus() == wizard->editor_);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_DRAWITEM: {
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(data);
            PaintButton(
                item,
                wizard->scale_,
                wizard->plan_.dark_,
                item.CtlID == kDesktop ? wizard->plan_.desktop_ : wizard->plan_.menu_,
                wizard->progress_ == 100);
            return TRUE;
        }
        case WM_CTLCOLOREDIT:
            SetTextColor(
                reinterpret_cast<HDC>(word),
                wizard->plan_.dark_ ? RGB(250, 250, 250) : RGB(35, 35, 38));
            SetBkColor(
                reinterpret_cast<HDC>(word),
                wizard->plan_.dark_ ? RGB(51, 51, 51) : RGB(255, 255, 255));
            SetDCBrushColor(reinterpret_cast<HDC>(word), GetBkColor(reinterpret_cast<HDC>(word)));
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        case WM_COMMAND:
            if (HIWORD(word) == BN_CLICKED) {
                Activate(*wizard, LOWORD(word));
            } else if (HIWORD(word) == EN_SETFOCUS || HIWORD(word) == EN_KILLFOCUS) {
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        case kProgress:
            if (static_cast<int>(word) != wizard->progress_) {
                wizard->progress_ = static_cast<int>(word);
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        case kFinished:
            wizard->worker_.join();
            wizard->progress_ = wizard->error_.empty() ? 100 : -1;
            Refresh(*wizard);
            if (!wizard->error_.empty()) {
                MessageBoxW(
                    window,
                    Path(wizard->error_).c_str(),
                    wizard->plan_.labels_.at("failure").c_str(),
                    MB_ICONERROR);
            }
            return 0;
        case WM_CLOSE:
            if (!wizard->worker_.joinable()) {
                DestroyWindow(window);
            }
            return 0;
        case WM_DESTROY: PostQuitMessage(wizard->progress_ == 100 ? 0 : 2); return 0;
        }
    } catch (const std::exception& error) {
        MessageBoxW(
            window, Path(error.what()).c_str(), Localize(L"安装向导", L"Setup"), MB_ICONERROR);
        return 0;
    }
    return DefWindowProcW(window, message, word, data);
}

/**
 * @brief Create a centered wizard with a native editor and owner-drawn controls.
 * @param instance Running installer module.
 * @param plan Settings transferred into the message loop.
 * @return Zero after installation or two after cancellation.
 * @throws std::exception On initialization failure.
 */
int ShowWizard(HINSTANCE instance, Installation&& plan) {
    /*
     * The stack owns all window state until the worker and message loop finish.
     */
    Wizard wizard;
    wizard.plan_   = std::move(plan);
    const auto dpi = GetDpiForSystem();
    wizard.scale_  = dpi / 96.0f;
    WNDCLASSW type{};
    type.hInstance     = instance;
    type.lpfnWndProc   = Dispatch;
    type.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    type.hIcon         = LoadIconW(instance, MAKEINTRESOURCEW(1));
    type.lpszClassName = L"XOSSetupMan";
    Require(
        RegisterClassW(&type) != 0,
        Localize("无法注册安装窗口。", "Cannot register the installer window."));

    /*
     * Keep system commands and the DWM shadow while replacing the non-client area.
     */
    constexpr DWORD kStyle =
        WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT screen{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &screen, 0);
    const int   width  = Pixels(wizard, kWidth);
    const int   height = Pixels(wizard, kHeight);
    const auto& labels = wizard.plan_.labels_;
    wizard.window_     = CreateWindowExW(
        0,
        type.lpszClassName,
        labels.at("caption").c_str(),
        kStyle,
        (screen.left + screen.right - width) / 2,
        (screen.top + screen.bottom - height) / 2,
        width,
        height,
        nullptr,
        nullptr,
        instance,
        &wizard);
    Require(
        wizard.window_ != nullptr,
        Localize("无法创建安装窗口。", "Cannot create the installer window."));

    StyleFrame(wizard.window_, wizard.plan_.dark_);

    /*
     * Use a native editor for text selection, clipboard support and IME input.
     */
    wizard.editor_ = Control(wizard, 0, wizard.plan_.directory_.c_str(), 72, 167, 344, 23);
    ObserveEditor(wizard.editor_);
    wizard.font_ = CreateFontW(
        -Pixels(wizard, 14),
        0,
        0,
        0,
        FW_NORMAL,
        FALSE,
        FALSE,
        FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH,
        Localize(L"Microsoft YaHei UI", L"Segoe UI"));
    SendMessageW(wizard.editor_, WM_SETFONT, reinterpret_cast<WPARAM>(wizard.font_), TRUE);
    Control(wizard, kBrowse, labels.at("browse").c_str(), 438, 156, 92, 44);
    Control(wizard, kDesktop, labels.at("desktop").c_str(), 30, 215, 494, 32);
    Control(wizard, kMenu, labels.at("start_menu").c_str(), 30, 254, 494, 32);
    wizard.action_ = Control(wizard, kInstall, labels.at("install").c_str(), 288, 336, 120, 44);
    Control(wizard, kCancel, labels.at("cancel").c_str(), 414, 336, 116, 44);
    /*
     * Caption commands occupy the leading strip above the page's logical origin.
     */
    for (const int id : {kMinimize, kClose}) {
        const int  x       = kWidth - (id == kClose ? 1 : 2) * kCommandWidth;
        const auto command = Control(
            wizard,
            id,
            labels.at(id == kClose ? "close" : "minimize").c_str(),
            x,
            -kInset,
            kCommandWidth,
            kCommandHeight);
        SetWindowSubclass(command, TrackCaption, 1, 0);
    }
    SendMessageW(wizard.window_, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
    ShowWindow(wizard.window_, SW_SHOWNORMAL);
    Refresh(wizard);

    /*
     * Keep Enter, Escape and Tab consistent with standard Windows dialogs.
     */
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (IsInputMethodKey(message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        } else if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) {
            SendMessageW(wizard.window_, WM_CLOSE, 0, 0);
        } else if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN) {
            const auto id = GetDlgCtrlID(GetFocus());
            if (GetFocus() == wizard.editor_) {
                SetFocus(wizard.action_);
            } else if (!(message.lParam & (1LL << 30))) {
                SendMessageW(wizard.window_, WM_COMMAND, id > 0 ? id : kInstall, 0);
            }
        } else if (!IsDialogMessageW(wizard.window_, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    DeleteObject(wizard.font_);
    return static_cast<int>(message.wParam);
}

}

}

/**
 * @brief Initialize native drawing and run either interactive or unattended installation.
 * @param instance Installer module.
 * @param previous Reserved by Windows.
 * @param command Raw command tail supplied by Windows.
 * @param show Requested initial window state.
 * @return Zero for success, one for failure or two for cancellation.
 */
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command, int show) {
    using namespace XOS::SetupMan::Detail;
    SetProcessDPIAware();
    int                                                 count = 0;
    const std::unique_ptr<LPWSTR, decltype(&LocalFree)> arguments(
        CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    const bool silent = count >= 2 && std::wstring_view(arguments.get()[1]) == L"--silent";
    const auto status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ULONG_PTR  token  = 0;
    int        result = 1;
    try {
        Require(
            SUCCEEDED(status),
            Localize("无法初始化 Windows 组件。", "Cannot initialize Windows components."));
        auto plan = ReadInstallation();
        if (silent) {
            for (int index = 2; index < count; ++index) {
                const std::wstring_view option(arguments.get()[index]);
                if (option == L"--dir" && index + 1 < count) {
                    plan.directory_ = arguments.get()[++index];
                } else if (option == L"--no-desktop") {
                    plan.desktop_ = false;
                } else if (option == L"--no-start-menu") {
                    plan.menu_ = false;
                } else {
                    Require(false, "Invalid installation option");
                }
            }
            Install(plan, {});
            result = 0;
        } else {
            Gdiplus::GdiplusStartupInput input;
            Require(
                Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok,
                Localize("无法启动 GDI+。", "Cannot initialize GDI+."));
            result = ShowWizard(instance, std::move(plan));
        }
    } catch (const std::exception& error) {
        if (!silent) {
            MessageBoxW(
                nullptr,
                Path(error.what()).c_str(),
                Localize(L"安装失败", L"Installation failed"),
                MB_ICONERROR);
        } else {
            OutputDebugStringA(error.what());
        }
    }
    if (token) {
        Gdiplus::GdiplusShutdown(token);
    }
    if (SUCCEEDED(status)) {
        CoUninitialize();
    }
    return result;
}
