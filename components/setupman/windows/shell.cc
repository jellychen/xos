/**
 * @file shell.cc
 * @brief Shares frame handling and shell pickers between creation and installation.
 */

#include "shell.h"

#include "language.h"

#include <memory>

#include <commctrl.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <wrl/client.h>

namespace XOS::SetupMan::Detail {

/**
 * @brief Repaint custom frame buttons when the pointer enters or leaves.
 * @param window Caption button.
 * @param message Windows message.
 * @param word First message parameter.
 * @param data Second message parameter.
 * @param id Subclass identifier.
 * @param reference Nonzero while a leave notification is pending.
 * @return Default button result after hover tracking.
 */
LRESULT CALLBACK TrackCaption(
    HWND      window,
    UINT      message,
    WPARAM    word,
    LPARAM    data,
    UINT_PTR  id,
    DWORD_PTR reference) {
    if (message == WM_MOUSEMOVE && !reference) {
        TRACKMOUSEEVENT event{sizeof(event), TME_LEAVE, window, 0};
        if (TrackMouseEvent(&event)) {
            SetWindowSubclass(window, TrackCaption, id, 1);
            InvalidateRect(window, nullptr, FALSE);
        }
    } else if (message == WM_MOUSELEAVE) {
        SetWindowSubclass(window, TrackCaption, id, 0);
        InvalidateRect(window, nullptr, FALSE);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, TrackCaption, id);
    }
    return DefSubclassProc(window, message, word, data);
}

/**
 * @brief Choose a file or directory with the native shell dialog.
 * @param parent Owning window.
 * @param initial Initial folder or file.
 * @param title Localized title.
 * @param label Localized confirmation label.
 * @param pattern File filter, null to select directories.
 * @return Selected path, empty on cancellation.
 * @throws std::exception On shell errors.
 */
fs::path Pick(
    HWND            parent,
    const fs::path& initial,
    const wchar_t*  title,
    const wchar_t*  label,
    const wchar_t*  pattern) {
    /*
     * The dialog and its selected shell items remain on the UI apartment.
     */
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileOpenDialog> dialog;
    Require(
        SUCCEEDED(CoCreateInstance(
            CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) &&
            SUCCEEDED(dialog->SetOptions(
                (pattern ? FOS_FILEMUSTEXIST : FOS_PICKFOLDERS) | FOS_FORCEFILESYSTEM |
                FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR)),
        Localize("无法打开文件夹选择器。", "Cannot open the system folder picker."));
    if (pattern) {
        const COMDLG_FILTERSPEC filter{title, pattern};
        dialog->SetFileTypes(1, &filter);
    }
    dialog->SetTitle(title);
    dialog->SetOkButtonLabel(label);

    /*
     * A fresh default path often has no application directory yet.
     */
    auto current = initial;
    while (!current.empty() && !fs::is_directory(current) && current != current.parent_path()) {
        current = current.parent_path();
    }
    ComPtr<IShellItem> folder;
    if (SUCCEEDED(SHCreateItemFromParsingName(current.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        dialog->SetFolder(folder.Get());
    }
    const auto result = dialog->Show(parent);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        return {};
    }

    /*
     * Copy the selected path into the editor before releasing the shell allocation.
     */
    ComPtr<IShellItem> selected;
    PWSTR              raw = nullptr;
    Require(
        SUCCEEDED(result) && SUCCEEDED(dialog->GetResult(&selected)) &&
            SUCCEEDED(selected->GetDisplayName(SIGDN_FILESYSPATH, &raw)),
        Localize("无法读取所选目录。", "Cannot read the selected folder."));
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);

    return fs::path(path.get());
}

/**
 * @brief Retain system shadows while replacing the non-client surface.
 * @param window Owning window.
 * @param useDark Request dark borders.
 */
void StyleFrame(HWND window, bool useDark) {
    /*
     * Let the desktop compositor supply the outer shadow and corner clipping.
     */
    const MARGINS margins{1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(window, &margins);
    constexpr DWORD kCornerPreference = 33;
    constexpr DWORD kRoundCorners     = 2;
    DwmSetWindowAttribute(window, kCornerPreference, &kRoundCorners, sizeof(kRoundCorners));
    constexpr DWORD kImmersiveDarkMode = 20;
    const BOOL      dark               = useDark;
    DwmSetWindowAttribute(window, kImmersiveDarkMode, &dark, sizeof(dark));
}

}
