/**
 * @file win32-file-drop.cc
 * @brief Receives local Explorer file paths from IDropTarget.
 */

#include "win32-file-drop.h"

#include "common/functional/scope-exit.h"
#include "../../window.h"

#include <ole2.h>
#include <shellapi.h>

#include <new>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Request the standard Windows shell representation of dropped local files.
 * @return Format for a borrowed CF_HDROP global-memory medium.
 */
FORMATETC FileFormat() noexcept {
    return {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
}

}

/**
 * @brief Adapts a native drag sequence to the same hit test and dispatch used by other backends.
 */
class Win32FileDrop::Target final : public IDropTarget {
public:

    /**
     * @brief Store the lifetime of a window that can be detached during a drop callback.
     * @param handle HWND for client coordinate conversion.
     * @param window Borrowed UI facade.
     */
    Target(HWND handle, Window& window) noexcept : handle_(handle), window_(&window) {
    }

    /**
     * @brief Prevent a pending COM callback from reaching a destroyed window.
     */
    void Detach() noexcept {
        window_ = nullptr;
    }

    /**
     * @brief Expose the native drop-target interface to OLE.
     * @param iid Requested COM interface.
     * @param result Receives a retained interface on success.
     * @return Native status code.
     */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) noexcept override {
        if (!result) {
            return E_POINTER;
        }
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IDropTarget)) {
            *result = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *result = nullptr;
        return E_NOINTERFACE;
    }

    /**
     * @brief Retain the object for another COM owner.
     * @return Current reference count.
     */
    ULONG STDMETHODCALLTYPE AddRef() noexcept override {
        return InterlockedIncrement(&references_);
    }

    /**
     * @brief Release one COM owner and destroy the target at zero references.
     * @return Remaining reference count.
     */
    ULONG STDMETHODCALLTYPE Release() noexcept override {
        const auto count = InterlockedDecrement(&references_);
        if (count == 0) {
            delete this;
        }
        return count;
    }

    /**
     * @brief Cache the source's supported formats and resolve the initial feedback.
     * @param data Borrowed OLE source data.
     * @param keys Modifier keys supplied by OLE.
     * @param point Current physical screen point.
     * @param effect Available effects on entry and the selected effect on return.
     * @return Native status code.
     */
    HRESULT STDMETHODCALLTYPE
    DragEnter(IDataObject* data, DWORD keys, POINTL point, DWORD* effect) noexcept override {
        auto format = FileFormat();
        has_files_  = data && data->QueryGetData(&format) == S_OK;
        return DragOver(keys, point, effect);
    }

    /**
     * @brief Update copy feedback for the component at the latest position.
     * @param point Current physical screen point.
     * @param effect Offered operations replaced by copy or none.
     * @return Native status code.
     */
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL point, DWORD* effect) noexcept override {
        if (!effect) {
            return E_POINTER;
        }
        auto window = window_ ? window_->weak_from_this().lock() : nullptr;
        *effect     = has_files_ && window && (*effect & DROPEFFECT_COPY) &&
                          window->CanDropFiles(ClientPoint(*window, point))
                          ? DROPEFFECT_COPY
                          : DROPEFFECT_NONE;
        return S_OK;
    }

    /**
     * @brief Forget the advertised formats when the drag leaves the client.
     * @return Success for the native callback.
     */
    HRESULT STDMETHODCALLTYPE DragLeave() noexcept override {
        has_files_ = false;
        return S_OK;
    }

    /**
     * @brief Read local paths and hand them off through the host's semantic event route.
     * @param data Borrowed IDataObject providing CF_HDROP.
     * @param point Final physical screen point.
     * @param effect Offered operations replaced by the actual drop decision.
     * @return Native status code.
     */
    HRESULT STDMETHODCALLTYPE
    Drop(IDataObject* data, DWORD, POINTL point, DWORD* effect) noexcept override {
        if (!effect) {
            return E_POINTER;
        }
        const bool canCopy = (*effect & DROPEFFECT_COPY) != 0;
        *effect            = DROPEFFECT_NONE;
        has_files_         = false;
        auto window        = window_ ? window_->weak_from_this().lock() : nullptr;
        if (!canCopy || !window || !data) {
            return S_OK;
        }
        FileDropEvent event{.position_ = ClientPoint(*window, point), .paths_ = {}};
        if (!window->CanDropFiles(event.position_)) {
            return S_OK;
        }
        auto      format = FileFormat();
        STGMEDIUM medium{};
        if (FAILED(data->GetData(&format, &medium))) {
            return S_OK;
        }
        const Common::ScopeExit release([&]() noexcept { ReleaseStgMedium(&medium); });
        if (medium.tymed != TYMED_HGLOBAL || !medium.hGlobal) {
            return S_OK;
        }
        const auto drop  = reinterpret_cast<HDROP>(medium.hGlobal);
        const auto count = DragQueryFileW(drop, UINT_MAX, nullptr, 0);
        try {
            for (UINT index = 0; index < count; ++index) {
                const auto length = DragQueryFileW(drop, index, nullptr, 0);
                if (!length || length >= 32768) {
                    continue;
                }
                std::wstring path(length + 1, L'\0');
                if (DragQueryFileW(drop, index, path.data(), length + 1) == length) {
                    path.resize(length);
                    std::filesystem::path file(std::move(path));
                    if (file.is_absolute()) {
                        event.paths_.push_back(std::move(file));
                    }
                }
            }
        } catch (...) {
            return E_OUTOFMEMORY;
        }
        if (window->DispatchFileDrop(std::move(event))) {
            *effect = DROPEFFECT_COPY;
        }
        return S_OK;
    }

private:

    /**
     * @brief Convert OLE's screen pixels using the window's current monitor scale.
     * @param window Retained target window.
     * @param point Physical screen position.
     * @return Logical client point, or an invalid position on conversion failure.
     */
    SkPoint ClientPoint(const Window& window, POINTL point) const noexcept {
        POINT client{point.x, point.y};
        if (!ScreenToClient(handle_, &client)) {
            return SkPoint::Make(-1, -1);
        }
        const auto scale = window.GetMetrics().scale_;
        return scale > 0 ? SkPoint::Make(client.x / scale, client.y / scale)
                         : SkPoint::Make(-1, -1);
    }

    /**
     * @brief COM ownership count shared with OLE registration.
     */
    long references_ = 1;

    /**
     * @brief Native window used for coordinate conversion.
     */
    HWND handle_;

    /**
     * @brief Backend that can be retained during event delivery.
     */
    Window* window_;

    /**
     * @brief Whether the current drag advertises the local file format.
     */
    bool has_files_ = false;
};

/**
 * @brief Initialize OLE, then install the target if the UI thread supports it.
 * @param handle Window accepting native drag feedback.
 * @param window Backend receiving the final drop.
 */
Win32FileDrop::Win32FileDrop(HWND handle, Window& window) : handle_(handle) {
    initialized_ = SUCCEEDED(OleInitialize(nullptr));
    if (initialized_) {
        auto* target = new (std::nothrow) Target(handle, window);
        if (target && SUCCEEDED(RegisterDragDrop(handle, target))) {
            target_ = target;
        } else if (target) {
            target->Release();
        }
    }
}

/**
 * @brief Detach before revoking so even reentrant callbacks see a retired target.
 */
Win32FileDrop::~Win32FileDrop() {
    if (target_) {
        target_->Detach();
        RevokeDragDrop(handle_);
        target_->Release();
    }
    if (initialized_) {
        OleUninitialize();
    }
}

}
