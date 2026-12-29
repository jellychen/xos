/**
 * @file maker.cc
 * @brief Edits one compact project and generates its selected desktop packages.
 */

#include "maker.h"

#include "artwork.h"
#include "editor.h"
#include "language.h"
#include "shell.h"
#include "../quick.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <memory>
#include <thread>

#include <commctrl.h>
#include <commdlg.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shlobj.h>

#if defined(_MSC_VER)
/*
 * Native edit cue banners require the version 6 common controls activation context.
 */
#pragma comment( \
    linker,      \
    "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Project field order shared by the editors and the compact file format.
 */
constexpr const char* kFields[] =
    {"windows", "macos", "linux", "icon", "output", "name", "directory", "version"};

/**
 * @brief Worker completion message sent after the last requested platform.
 */
constexpr UINT kBuilt = WM_APP + 10;

/**
 * @brief Own the editor and the single worker until the message loop exits.
 */
struct Maker {
    /**
     * @brief Native window, editor font and device scale.
     */
    HWND  window_ = nullptr;
    HFONT font_   = nullptr;
    float scale_  = 1;

    /**
     * @brief Installer template, currently open project and relative path base.
     */
    fs::path wizard_;
    fs::path project_;
    fs::path base_ = fs::current_path();

    /**
     * @brief Original settings preserve advanced fields and localized captions on save.
     */
    std::string extra_;

    /**
     * @brief Shortcut, inclusion and theme choices indexed by control identifier.
     */
    std::map<int, bool> choices_ = {
        {kInclude, false},
        {  kTheme, false},
        {kDesktop,  true},
        {   kMenu,  true}
    };

    /**
     * @brief The worker owns result paths and the diagnostic until joined.
     */
    std::thread worker_;
    fs::path    result_;
    std::string error_;
};

/**
 * @brief Convert one logical distance to pixels.
 * @param maker Active project editor.
 * @param value Logical pixels.
 * @return Rounded physical pixels.
 */
int Pixels(const Maker& maker, int value) noexcept {
    return static_cast<int>(std::lround(maker.scale_ * value));
}

/**
 * @brief Read a Unicode project field.
 * @param maker Active editor.
 * @param index Position in the compact field table.
 * @return Owned text without the Win32 null terminator.
 */
std::wstring Field(const Maker& maker, int index) {
    /*
     * No MAX_PATH truncation for file names or localized application titles.
     */
    const auto   edit = GetDlgItem(maker.window_, kFirstField + index);
    std::wstring value(GetWindowTextLengthW(edit) + 1, L'\0');
    const auto   count = GetWindowTextW(edit, value.data(), static_cast<int>(value.size()));
    value.resize(count);
    return value;
}

/**
 * @brief Serialize only the populated fields and non-default choices.
 * @param maker Stable editor state on the window thread.
 * @return UTF-8 compact project suitable for command-line builds.
 * @throws std::exception For missing inputs or invalid text.
 */
std::string ProjectText(const Maker& maker) {
    /*
     * Store only explicit user choices so compact defaults can evolve independently.
     */
    std::string text;
    for (int index = 0; index < static_cast<int>(std::size(kFields)); ++index) {
        /*
         * One Unicode edit maps to one key without quotes or escape processing.
         */
        const auto value = Field(maker, index);
        if (!value.empty()) {
            Require(value.find_first_of(L"\r\n") == value.npos, "Invalid line break");
            const auto bytes = std::filesystem::path(value).u8string();
            text +=
                std::string(kFields[index]) + "=" + std::string(bytes.begin(), bytes.end()) + "\n";
        }
        if (index == 2) {
            Require(!text.empty(), Localize("请先选择一个主程序。", "Select a program first."));
        }
    }
    if (maker.choices_.at(kInclude)) {
        text += "files=directory\n";
    }
    if (maker.choices_.at(kTheme)) {
        text += "theme=dark\n";
    }
    if (!maker.choices_.at(kDesktop)) {
        text += "desktop=false\n";
    }
    if (!maker.choices_.at(kMenu)) {
        text += "start_menu=false\n";
    }
    return text + maker.extra_;
}

/**
 * @brief Load compact editor settings, retaining optional fields and text overrides.
 * @param maker UI state receiving the selected project.
 * @param path Existing configuration file.
 * @throws std::exception For malformed or noncompact projects.
 */
void LoadProject(Maker& maker, const fs::path& path) {
    /*
     * Validate an independent snapshot before replacing the current selection.
     * The compact editor cannot represent nested entry points from full projects.
     */
    Ini input;
    Require(
        input.LoadFile(path) == Ini::LoadStatus::LOADED &&
            (input.Get("windows") || input.Get("macos") || input.Get("linux")),
        Localize(
            "请选择简版配置。分平台配置请用 setupman build 生成。",
            "Choose a compact project. Use setupman build for full projects."));
    maker.project_ = path;
    maker.base_    = path.parent_path();
    maker.extra_.clear();
    for (const auto* key : {"id", "architecture", "format", "maintainer", "wizard"}) {
        if (const auto value = input.Get(key)) {
            maker.extra_ += std::string(key) + "=" + std::string(*value) + "\n";
        }
    }

    /*
     * Retain the original localized sections including any comments.
     */
    std::ifstream file(path);
    std::string   line;
    bool          section = false;
    while (std::getline(file, line)) {
        const auto first = line.find_first_not_of(" \t");
        section |= first != line.npos && line[first] == '[';
        if (section) {
            maker.extra_ += line + "\n";
        }
    }
    for (int index = 0; index < static_cast<int>(std::size(kFields)); ++index) {
        const auto value = input.Get(kFields[index]).value_or(index == 7 ? "1.0.0" : "");
        SetDlgItemTextW(maker.window_, kFirstField + index, Path(value).c_str());
    }
    maker.choices_[kTheme]   = input.Get("theme").value_or("light") == "dark";
    maker.choices_[kInclude] = input.Get("files").value_or("entry") == "directory";
    maker.choices_[kDesktop] = input.Get("desktop", true);
    maker.choices_[kMenu]    = input.Get("start_menu", true);
    RedrawWindow(maker.window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

/**
 * @brief Save a reusable compact INI after the native save dialog.
 * @param maker Current project editor.
 * @throws std::exception If validation or file publication fails.
 */
void SaveProject(Maker& maker) {
    /*
     * Validate the form before showing the native overwrite confirmation.
     * Keep the filename buffer alive for the entire dialog call.
     */
    const auto   text = ProjectText(maker);
    std::wstring name = maker.project_.empty() ? L"setupman.ini" : maker.project_.wstring();
    name.resize(32768, L'\0');
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner   = maker.window_;
    dialog.lpstrFilter = L"SetupMan (*.ini)\0*.ini\0";
    dialog.lpstrDefExt = L"ini";
    dialog.lpstrFile   = name.data();
    dialog.nMaxFile    = static_cast<DWORD>(name.size());
    dialog.Flags       = OFN_NOCHANGEDIR | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&dialog)) {
        return;
    }

    /*
     * Only replace the file after successfully writing every byte on the same volume.
     */
    const fs::path path(name.c_str());
    Workspace      stage(path.parent_path());
    WriteText(stage.Root() / "project.ini", text);
    fs::rename(stage.Root() / "project.ini", path);
    maker.project_ = path;
    maker.base_    = path.parent_path();
}

/**
 * @brief Select one executable, icon or output directory using a shell picker.
 * @param maker Current project state.
 * @param index Field to populate.
 * @throws std::exception For unavailable files or shell errors.
 */
void Choose(Maker& maker, int index) {
    /*
     * Each selector requests paths for a single platform or a shared image.
     */
    const wchar_t* filters[] = {L"*.exe", L"*", L"*", L"*.png", nullptr};
    const wchar_t* titles[]  = {
        Localize(L"选择 Windows 主程序", L"Select Windows executable"),
        Localize(L"选择 macOS 主程序", L"Select macOS executable"),
        Localize(L"选择 Linux 主程序", L"Select Linux executable"),
        Localize(L"选择 PNG 图标", L"Select a PNG icon"),
        Localize(L"选择保存目录", L"Select output folder")};
    const auto path = Pick(
        maker.window_,
        maker.base_ / Field(maker, index),
        titles[index],
        Localize(L"选择", L"Select"),
        filters[index]);
    if (path.empty()) {
        return;
    }
    SetDlgItemTextW(maker.window_, kFirstField + index, path.c_str());
    if (index < 3 && Field(maker, 5).empty()) {
        SetDlgItemTextW(maker.window_, kFirstField + 5, path.stem().c_str());
    }
}

/**
 * @brief Build all selected targets off the UI thread from a frozen configuration.
 * @param maker Stable owner retained through the completion notification.
 * @param text Owned UTF-8 project transferred into the worker.
 */
void Generate(Maker& maker, std::string text) {
    try {
        Ini input;
        Require(input.Load(text) == Ini::LoadStatus::LOADED, "Invalid project");
        ExpandProject(input, maker.base_);
        for (const auto* target : {"windows", "macos", "linux"}) {
            if (input.Get(target, "source")) {
                maker.result_ = Build(input, maker.base_, target, maker.wizard_);
            }
        }
        Require(!maker.result_.empty(), "Select at least one executable");
    } catch (const std::exception& error) {
        maker.error_ = error.what();
    }
    PostMessageW(maker.window_, kBuilt, 0, 0);
}

/**
 * @brief Dispatch project operations without changing an active build's inputs.
 * @param maker Editor state.
 * @param id Activated button.
 * @throws std::exception On invalid input or a dialog failure.
 */
void Command(Maker& maker, int id) {
    if (id == kMinimize) {
        ShowWindow(maker.window_, SW_MINIMIZE);
        return;
    }
    if (maker.worker_.joinable()) {
        return;
    }
    if (id == kClose) {
        DestroyWindow(maker.window_);
    } else if (id >= kFirstPicker && id < kFirstPicker + 5) {
        Choose(maker, id - kFirstPicker);
    } else if (maker.choices_.contains(id)) {
        maker.choices_[id] = !maker.choices_[id];
        InvalidateRect(GetDlgItem(maker.window_, id), nullptr, FALSE);
    } else if (id == kOpen) {
        /*
         * The editor accepts compact INI files and keeps their relative base directory.
         */
        const auto path = Pick(
            maker.window_,
            maker.project_,
            L"SetupMan (*.ini)",
            Localize(L"打开", L"Open"),
            L"*.ini");
        if (!path.empty()) {
            LoadProject(maker, path);
        }
    } else if (id == kSave) {
        SaveProject(maker);
    } else if (id == kGenerate) {
        maker.result_.clear();
        maker.error_.clear();
        maker.worker_ = std::thread(Generate, std::ref(maker), ProjectText(maker));
        SetDlgItemTextW(maker.window_, kGenerate, Localize(L"正在生成…", L"Building…"));
    }
}

/**
 * @brief Process native control messages and build completion on the UI thread.
 * @param window Project editor.
 * @param message Windows message code.
 * @param word Message-specific value.
 * @param data Message-specific pointer or value.
 * @return Windows dispatch result.
 */
LRESULT CALLBACK Dispatch(HWND window, UINT message, WPARAM word, LPARAM data) {
    if (message == WM_NCCREATE) {
        SetWindowLongPtrW(
            window,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(data)->lpCreateParams));
    }

    /*
     * Messages received before instance binding belong to the default handler.
     */
    auto* maker = reinterpret_cast<Maker*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!maker) {
        return DefWindowProcW(window, message, word, data);
    }
    try {
        switch (message) {
        case WM_NCCALCSIZE:
        case WM_NCPAINT:    return 0;
        case WM_NCACTIVATE: return DefWindowProcW(window, message, word, -1);
        case WM_NCHITTEST:  {
            /*
             * Map the screen-space hit test to the draggable header minus the two commands.
             */
            POINT point{static_cast<short>(LOWORD(data)), static_cast<short>(HIWORD(data))};
            ScreenToClient(window, &point);
            if (point.y < Pixels(*maker, kCommandHeight) &&
                point.x >= Pixels(*maker, kWidth - 2 * kCommandWidth)) {
                return HTCLIENT;
            }
            return point.y < Pixels(*maker, 92) ? HTCAPTION : HTCLIENT;
        }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT:      {
            /*
             * Exclude the native editor windows when painting the surrounding form.
             */
            PAINTSTRUCT paint{};
            const auto  dc = BeginPaint(window, &paint);
            PaintMaker(dc, maker->scale_, GetDlgCtrlID(GetFocus()));
            EndPaint(window, &paint);
            return 0;
        }
        case WM_DRAWITEM: {
            /*
             * A missing choice means that this is a momentary command button.
             */
            const auto& item   = *reinterpret_cast<DRAWITEMSTRUCT*>(data);
            const auto  choice = maker->choices_.find(item.CtlID);
            PaintButton(
                item,
                maker->scale_,
                false,
                choice != maker->choices_.end() && choice->second,
                false);
            return TRUE;
        }
        case WM_COMMAND:
            if (HIWORD(word) == BN_CLICKED) {
                Command(*maker, LOWORD(word));
            } else if (HIWORD(word) == EN_SETFOCUS || HIWORD(word) == EN_KILLFOCUS) {
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        case kBuilt:
            maker->worker_.join();
            SetDlgItemTextW(window, kGenerate, Localize(L"生成安装包", L"Build packages"));
            if (!maker->error_.empty()) {
                MessageBoxW(
                    window,
                    Path(maker->error_).c_str(),
                    Localize(L"生成失败", L"Build failed"),
                    MB_ICONERROR);
            } else {
                const auto output  = maker->result_.parent_path();
                const auto message = std::wstring(Localize(
                                         L"安装包已生成，是否打开输出目录？\n\n",
                                         L"Packages created. Open the output folder?\n\n")) +
                                     output.wstring();
                if (MessageBoxW(
                        window, message.c_str(), L"SetupMan", MB_YESNO | MB_ICONINFORMATION) ==
                    IDYES) {
                    ShellExecuteW(window, L"open", output.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
            }
            return 0;
        case WM_CLOSE:   Command(*maker, kClose); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        }
    } catch (const std::exception& error) {
        MessageBoxW(window, Path(error.what()).c_str(), L"SetupMan", MB_ICONERROR);
        return 0;
    }
    return DefWindowProcW(window, message, word, data);
}

/**
 * @brief Create one native field or owner-drawn button.
 * @param maker Editor state.
 * @param id Control identifier.
 * @param title Button caption or edit placeholder.
 * @param x Left edge in logical pixels.
 * @param y Top edge in logical pixels.
 * @param width Logical width.
 * @param height Logical height.
 * @throws std::exception For failed control creation.
 */
void Add(Maker& maker, int id, const wchar_t* title, int x, int y, int width, int height) {
    /*
     * Consecutive field identifiers share the same Unicode editor setup.
     */
    const bool edit    = id >= kFirstField && id < kFirstField + 8;
    const auto control = CreateWindowExW(
        0,
        edit ? L"EDIT" : L"BUTTON",
        edit ? L"" : title,
        WS_VISIBLE | WS_CHILD | WS_TABSTOP | (edit ? ES_AUTOHSCROLL : BS_OWNERDRAW),
        Pixels(maker, x),
        Pixels(maker, y),
        Pixels(maker, width),
        Pixels(maker, height),
        maker.window_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr),
        nullptr);
    Require(control != nullptr, "Cannot create a project control");
    if (edit) {
        ObserveEditor(control);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(maker.font_), TRUE);
        SendMessageW(control, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(title));
    } else if (id == kMinimize || id == kClose) {
        SetWindowSubclass(control, TrackCaption, 1, 0);
    }
}

/**
 * @brief Populate the compact project with editable defaults.
 * @param maker Window that owns the controls.
 * @throws std::exception If controls cannot be initialized.
 */
void Form(Maker& maker) {
    /*
     * Cue banners document fields without inserting placeholder values into the project.
     */
    const wchar_t* hints[] = {
        Localize(L"选择 .exe 主程序", L"Choose an .exe"),
        Localize(L"选择 macOS 主程序", L"Choose a macOS executable"),
        Localize(L"选择 Linux 主程序", L"Choose a Linux executable"),
        Localize(L"可选，三个平台共用一张 PNG", L"Optional shared PNG"),
        L"dist",
        Localize(L"自动使用程序名", L"Use executable name"),
        L"%LOCALAPPDATA%\\Programs\\…",
        L"1.0.0"};
    for (int index = 0; index < 8; ++index) {
        const int y     = 105 + 39 * (index == 7 ? 5 : index);
        const int x     = index == 7 ? 424 : 117;
        const int width = index == 7 ? 108 : index == 5 ? 228 : index == 6 ? 260 : 326;
        Add(maker, kFirstField + index, hints[index], x + 9, y + 6, width - 18, 21);
        if (index < 5) {
            Add(maker, kFirstPicker + index, Localize(L"选择", L"Select"), 449, y - 4, 81, 40);
        }
    }
    SetDlgItemTextW(maker.window_, kFirstField + 7, L"1.0.0");

    /*
     * Start outside the source tree, using the current user's Downloads directory.
     */
    PWSTR folder = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &folder))) {
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owner(folder, CoTaskMemFree);
        SetDlgItemTextW(maker.window_, kFirstField + 4, (fs::path(folder) / "SetupMan").c_str());
    }
    Add(maker, kTheme, Localize(L"深色向导", L"Dark setup"), 391, 339, 155, 32);
    Add(maker, kInclude, Localize(L"包含整个程序目录", L"Include folder"), 27, 378, 200, 32);
    Add(maker, kDesktop, Localize(L"桌面快捷方式", L"Desktop link"), 225, 378, 168, 32);
    Add(maker, kMenu, Localize(L"开始菜单", L"Start menu"), 399, 378, 154, 32);
    Add(maker, kOpen, Localize(L"打开配置", L"Open"), 26, 431, 113, 44);
    Add(maker, kSave, Localize(L"保存配置", L"Save"), 146, 431, 113, 44);
    Add(maker, kGenerate, Localize(L"生成安装包", L"Build packages"), 357, 431, 175, 44);
    Add(maker,
        kMinimize,
        Localize(L"最小化", L"Minimize"),
        kWidth - 2 * kCommandWidth,
        0,
        kCommandWidth,
        kCommandHeight);
    Add(maker,
        kClose,
        Localize(L"关闭", L"Close"),
        kWidth - kCommandWidth,
        0,
        kCommandWidth,
        kCommandHeight);
}

}

/**
 * @brief Start a centered project editor with native text input and GDI+ rendering.
 * @param wizard Windows installer template path.
 * @return Zero on close, one on failure.
 */
int ShowMaker(const fs::path& wizard) {
    FreeConsole();
    SetProcessDPIAware();

    /*
     * Keep the GDI+ runtime and shell apartment alive through all child controls.
     */
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR                    token  = 0;
    const auto                   status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Maker                        maker;
    int                          result = 1;
    try {
        Require(
            SUCCEEDED(status) && Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok,
            "Cannot initialize SetupMan");
        maker.wizard_ = wizard;
        WNDCLASSW type{};
        type.lpszClassName = L"XOSSetupManMaker";
        type.lpfnWndProc   = Dispatch;
        type.hInstance     = GetModuleHandleW(nullptr);
        type.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        Require(RegisterClassW(&type) != 0, "Cannot register SetupMan");

        /*
         * Fit the complete form on small work areas with no scrolling.
         */
        RECT screen{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &screen, 0);
        maker.scale_ = std::min(
            GetDpiForSystem() / 96.0f, (screen.bottom - screen.top - 12) / float(kMakerHeight));
        const int width  = Pixels(maker, kWidth);
        const int height = Pixels(maker, kMakerHeight);
        maker.window_    = CreateWindowExW(
            0,
            type.lpszClassName,
            L"SetupMan",
            WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
            (screen.right + screen.left - width) / 2,
            (screen.bottom + screen.top - height) / 2,
            width,
            height,
            nullptr,
            nullptr,
            type.hInstance,
            &maker);
        Require(maker.window_ != nullptr, "Cannot open SetupMan");
        StyleFrame(maker.window_, false);
        maker.font_ = CreateFontW(
            -Pixels(maker, 14),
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
        Form(maker);
        SendMessageW(maker.window_, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        ShowWindow(maker.window_, SW_SHOWNORMAL);
        SetFocus(GetDlgItem(maker.window_, kFirstField));

        /*
         * Dispatch IME keys to the native editor before dialog keyboard navigation.
         */
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (IsInputMethodKey(message) || !IsDialogMessageW(maker.window_, &message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        result = 0;
    } catch (const std::exception& error) {
        MessageBoxW(nullptr, Path(error.what()).c_str(), L"SetupMan", MB_ICONERROR);
    }
    DeleteObject(maker.font_);
    if (token) {
        Gdiplus::GdiplusShutdown(token);
    }
    if (SUCCEEDED(status)) {
        CoUninitialize();
    }
    return result;
}

}
