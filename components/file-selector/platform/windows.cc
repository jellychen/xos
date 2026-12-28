/**
 * @file windows.cc
 * @brief Uses the Windows Common Item Dialog without fixed-size path buffers.
 */

/*
 * Preserve the application's SDK level when it targets a newer Windows version.
 */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include "native.h"

#include <memory>
#include <utility>

#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>

namespace XOS::FileSelector::Detail {
namespace {

/**
 * @brief Balance every successful STA initialization, including an existing apartment.
 */
class Apartment final {
public:

    /**
     * @brief Enter the caller's UI apartment for the duration of one modal picker.
     */
    Apartment() noexcept : status_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {
    }

    /**
     * @brief Release this initialization after all dialog interfaces have been released.
     */
    ~Apartment() {
        if (SUCCEEDED(status_)) {
            CoUninitialize();
        }
    }

    /**
     * @brief Keep the initialization count bound to one scope.
     * @param other Nontransferable apartment.
     */
    Apartment(const Apartment& other) = delete;

    /**
     * @brief Prevent replacing a live apartment.
     * @param other Nontransferable apartment.
     * @return Assignment is disabled.
     */
    Apartment& operator=(const Apartment& other) = delete;

    /**
     * @brief Inspect initialization before creating any COM objects.
     * @return Success or the apartment error, including an incompatible threading model.
     */
    [[nodiscard]] HRESULT Status() const noexcept {
        return status_;
    }

private:

    /**
     * @brief Result of the matching CoInitializeEx call.
     */
    HRESULT status_;
};

/**
 * @brief Release a single acquired interface reference.
 * @param object Non-null COM interface owned by a unique pointer.
 */
void Release(IUnknown* object) noexcept {
    object->Release();
}

/**
 * @brief Preserve native failures while making user cancellation portable.
 * @param status Failed COM result.
 * @return Selection failure with a generic or Windows error.
 */
Selection Failure(HRESULT status) noexcept {
    if (status == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        return Fail(std::errc::operation_canceled);
    }

    /*
     * Preserve non-Win32 HRESULTs instead of truncating their facility and severity.
     */
    const auto code = HRESULT_FACILITY(status) == FACILITY_WIN32 ? HRESULT_CODE(status) : status;
    return Selection::Failure(std::error_code(static_cast<int>(code), std::system_category()));
}

/**
 * @brief Configure the shell before displaying the picker.
 * @param dialog Borrowed COM dialog.
 * @param mode Validated item type and count.
 * @param options Settings borrowed through dismissal.
 * @return First COM error or success.
 * @throws std::bad_alloc If the filter pattern or title cannot be allocated.
 */
HRESULT Configure(IFileOpenDialog& dialog, Mode mode, const Options& options) {
    /*
     * Preserve shell defaults while excluding virtual items and working-directory changes.
     */
    FILEOPENDIALOGOPTIONS flags  = 0;
    HRESULT               status = dialog.GetOptions(&flags);
    if (FAILED(status)) {
        return status;
    }
    flags |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST;
    flags |= mode == Mode::FOLDER ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST;
    if (mode == Mode::FILES) {
        flags |= FOS_ALLOWMULTISELECT;
    }
    status = dialog.SetOptions(flags);
    if (FAILED(status)) {
        return status;
    }

    if (!options.title_.empty()) {
        /*
         * Only the UTF-8 title needs conversion. Native filesystem paths stay UTF-16.
         */
        const auto* title = options.title_.c_str();
        const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title, -1, nullptr, 0);
        if (!size) {
            return HRESULT_FROM_WIN32(GetLastError());
        }

        /*
         * Include the terminator in the destination size required by the Win32 API.
         */
        std::wstring wide(size, L'\0');
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title, -1, wide.data(), size)) {
            return HRESULT_FROM_WIN32(GetLastError());
        }
        status = dialog.SetTitle(wide.c_str());
        if (FAILED(status)) {
            return status;
        }
    }

    if (!options.initial_directory_.empty()) {
        /*
         * SetFolder takes its own reference to the shell item.
         */
        IShellItem* raw = nullptr;
        status          = SHCreateItemFromParsingName(
            options.initial_directory_.c_str(), nullptr, IID_PPV_ARGS(&raw));
        if (FAILED(status)) {
            return status;
        }

        /*
         * Keep the parsing reference until the dialog has accepted the folder.
         */
        std::unique_ptr<IShellItem, decltype(&Release)> folder(raw, Release);
        status = dialog.SetFolder(folder.get());
        if (FAILED(status)) {
            return status;
        }
    }

    if (!options.extensions_.empty()) {
        /*
         * A single union filter keeps all allowed types visible at the same time.
         */
        std::wstring patterns;
        for (const auto& extension : options.extensions_) {
            /*
             * The validated ASCII body widens directly without a code page conversion.
             */
            const auto suffix = Suffix(extension);
            patterns += patterns.empty() ? L"*." : L";*.";
            patterns.append(suffix.begin(), suffix.end());
        }

        /*
         * SetFileTypes copies the pattern and its display label.
         */
        const COMDLG_FILTERSPEC filter{patterns.c_str(), patterns.c_str()};
        return dialog.SetFileTypes(1, &filter);
    }
    return S_OK;
}

/**
 * @brief Transfer a successful shell selection in display order.
 * @param dialog Borrowed dialog after successful dismissal.
 * @return All native paths or the first shell failure.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
Selection ReadPaths(IFileOpenDialog& dialog) {
    /*
     * GetResults supports both single and multiple selection.
     */
    IShellItemArray* raw    = nullptr;
    HRESULT          status = dialog.GetResults(&raw);
    if (FAILED(status)) {
        return Failure(status);
    }

    /*
     * Retain the array until all items have been converted to owned paths.
     */
    std::unique_ptr<IShellItemArray, decltype(&Release)> items(raw, Release);
    DWORD                                                count = 0;
    status                                                     = items->GetCount(&count);
    if (FAILED(status)) {
        return Failure(status);
    }

    /*
     * Reserve once and release each shell item before fetching the next.
     */
    std::vector<std::filesystem::path> paths;
    paths.reserve(count);
    for (DWORD index = 0; index < count; ++index) {
        /*
         * Only filesystem names can be consumed by ordinary file APIs.
         */
        IShellItem* entry = nullptr;
        status            = items->GetItemAt(index, &entry);
        if (FAILED(status)) {
            return Failure(status);
        }

        /*
         * Both the interface and its separately allocated path need independent cleanup.
         */
        std::unique_ptr<IShellItem, decltype(&Release)> item(entry, Release);
        PWSTR                                           name = nullptr;
        status = item->GetDisplayName(SIGDN_FILESYSPATH, &name);
        if (FAILED(status)) {
            return Failure(status);
        }

        /*
         * Retain the COM allocation until the native path has copied its code units.
         */
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(name, CoTaskMemFree);
        paths.emplace_back(path.get());
    }
    return Selection::Success(std::move(paths));
}

}

/**
 * @brief Display the common item dialog owned by the calling thread's active window.
 * @param mode Validated item type and count.
 * @param options Settings borrowed until dismissal.
 * @return Native paths, cancellation or an initialization or dialog error.
 * @throws std::bad_alloc If shell arguments or paths cannot be allocated.
 */
Selection SelectNative(Mode mode, const Options& options) {
    /*
     * Never uninitialize a caller's incompatible multithreaded apartment.
     */
    Apartment apartment;
    if (FAILED(apartment.Status())) {
        return Failure(apartment.Status());
    }

    /*
     * Use explicit interface IDs for both MSVC and MinGW.
     */
    IFileOpenDialog* raw    = nullptr;
    HRESULT          status = CoCreateInstance(
        CLSID_FileOpenDialog,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IFileOpenDialog,
        reinterpret_cast<void**>(&raw));
    if (FAILED(status)) {
        return Failure(status);
    }

    /*
     * A failed configuration must never show an unrestricted dialog.
     */
    std::unique_ptr<IFileOpenDialog, decltype(&Release)> dialog(raw, Release);
    status = Configure(*dialog, mode, options);
    if (SUCCEEDED(status)) {
        status = dialog->Show(GetActiveWindow());
    }
    return FAILED(status) ? Failure(status) : ReadPaths(*dialog);
}

}
