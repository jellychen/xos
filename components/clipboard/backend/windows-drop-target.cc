/**
 * @file windows-drop-target.cc
 * @brief Receives native OLE drops on an application's Win32 window.
 */

#include "../win32-drag.h"
#include "windows-data.h"

#include "common/functional/scope-exit.h"

#include <commctrl.h>
#include <ole2.h>

#include <atomic>

namespace XOS::Clipboard {
namespace {

/**
 * @brief Allow OLE iteration to inspect and read the available portable representations.
 * @param item Borrowed active OLE offer.
 * @param read Whether to retrieve the payload or inspect formats only.
 * @return Supported formats when inspecting, or owned representations when reading.
 */
ReadResult ReadOffer(IDataObject* item, bool read) {
    IEnumFORMATETC* formats = nullptr;
    if (!item || FAILED(item->EnumFormatEtc(DATADIR_GET, &formats)) || !formats) {
        return ReadResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const Common::ScopeExit release([formats]() noexcept { formats->Release(); });
    Data                    data;
    FORMATETC               format{};
    while (formats->Next(1, &format, nullptr) == S_OK) {
        const Common::ScopeExit freeTarget([&format]() noexcept { CoTaskMemFree(format.ptd); });
        if ((format.tymed & TYMED_HGLOBAL) == 0 || format.dwAspect != DVASPECT_CONTENT ||
            format.lindex != -1) {
            continue;
        }
        const auto mime = Detail::WindowsMime(format.cfFormat);
        if (mime.empty() || data.Get(mime)) {
            continue;
        }
        if (!read) {
            return ReadResult::Success(Data{});
        }
        format.tymed = TYMED_HGLOBAL;
        STGMEDIUM medium{};
        if (FAILED(item->GetData(&format, &medium))) {
            continue;
        }
        const Common::ScopeExit releaseMedium([&medium]() noexcept { ReleaseStgMedium(&medium); });
        if (medium.tymed == TYMED_HGLOBAL && medium.hGlobal) {
            const auto error =
                Detail::ReadWindowsFormat(format.cfFormat, medium.hGlobal, mime, data);
            if (error == std::errc::message_size) {
                return ReadResult::Failure(error);
            }
        }
    }
    if (data.GetRepresentations().empty()) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    return ReadResult::Success(std::move(data));
}

/**
 * @brief Choose an allowed effect using the system drag modifier convention.
 * @param effects Offered actions from the source.
 * @param keys Native modifier state.
 * @return One negotiated effect, or DROPEFFECT_NONE.
 */
DWORD DropEffect(DWORD effects, DWORD keys) noexcept {
    if ((keys & MK_CONTROL) && (keys & MK_SHIFT) && (effects & DROPEFFECT_LINK)) {
        return DROPEFFECT_LINK;
    }
    if ((keys & MK_SHIFT) && (effects & DROPEFFECT_MOVE)) {
        return DROPEFFECT_MOVE;
    }
    if (effects & DROPEFFECT_COPY) {
        return DROPEFFECT_COPY;
    }
    if (effects & DROPEFFECT_MOVE) {
        return DROPEFFECT_MOVE;
    }
    return effects & DROPEFFECT_LINK;
}

class DropTarget;

/**
 * @brief Shared registration state retained by both the lease and the native window.
 */
struct Registration {
    /**
     * @brief Dispatch window, cleared by the window thread during cleanup.
     */
    std::atomic<HWND> window_{};

    /**
     * @brief Whether OLE callbacks may start delivering new drops to the application.
     */
    std::atomic_bool enabled_{true};

    /**
     * @brief Window thread ID and its owned initial receiver reference.
     */
    DWORD       thread_{};
    DropTarget* receiver_{};
};

/**
 * @brief OLE drop receiver registered with one Win32 window.
 */
class DropTarget final : public IDropTarget {
public:

    /**
     * @brief Take ownership of the window's drop handler.
     * @param registration Shared process registration state.
     * @param handler Handler moved into the registration.
     */
    DropTarget(const std::shared_ptr<Registration>& registration, DropHandler&& handler)
        : registration_(registration), handler_(std::move(handler)) {
    }

    /**
     * @brief Request a COM interface implemented by the drop receiver.
     * @param id Requested interface identifier.
     * @param object Receives a retained interface pointer.
     * @return COM interface lookup status.
     */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) {
            return E_POINTER;
        }
        *object = nullptr;
        if (!IsEqualIID(id, IID_IUnknown) && !IsEqualIID(id, IID_IDropTarget)) {
            return E_NOINTERFACE;
        }
        *object = static_cast<IDropTarget*>(this);
        AddRef();
        return S_OK;
    }

    /**
     * @brief Retain an additional COM reference.
     * @return Updated reference count.
     */
    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++references_;
    }

    /**
     * @brief Release a COM reference and destroy the receiver on the final release.
     * @return Remaining references.
     */
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --references_;
        if (remaining == 0) {
            delete this;
        }
        return remaining;
    }

    /**
     * @brief Inspect the formats once as a drag enters the target window.
     * @param item Borrowed data offer.
     * @param keys Modifier state.
     * @param position Unused entry point in screen coordinates.
     * @param effect Offered actions updated to the proposed effect.
     * @return Native drag notification status.
     */
    HRESULT STDMETHODCALLTYPE
    DragEnter(IDataObject* item, DWORD keys, POINTL /*position*/, DWORD* effect) override {
        if (!effect) {
            return E_POINTER;
        }
        try {
            has_formats_ =
                registration_->enabled_.load() && static_cast<bool>(ReadOffer(item, false));
        } catch (...) {
            has_formats_ = false;
        }
        *effect = has_formats_ && registration_->enabled_.load() ? DropEffect(*effect, keys)
                                                                 : DROPEFFECT_NONE;
        return S_OK;
    }

    /**
     * @brief Update the cursor effect without reading the offer again.
     * @param keys Modifier state.
     * @param position Unused position in screen coordinates.
     * @param effect Offered actions updated to the proposed effect.
     * @return Native drag notification status.
     */
    HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL /*position*/, DWORD* effect) override {
        if (!effect) {
            return E_POINTER;
        }
        *effect = has_formats_ && registration_->enabled_.load() ? DropEffect(*effect, keys)
                                                                 : DROPEFFECT_NONE;
        return S_OK;
    }

    /**
     * @brief Clear the cached offer when the drag leaves the window.
     * @return S_OK.
     */
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        has_formats_ = false;
        return S_OK;
    }

    /**
     * @brief Deliver transferred data to the application during the OLE drop callback.
     * @param item Borrowed active data offer.
     * @param keys Modifier state.
     * @param point Drop position in screen coordinates.
     * @param effect Offered actions updated to the completed operation.
     * @return Native drop notification status.
     */
    HRESULT STDMETHODCALLTYPE
    Drop(IDataObject* item, DWORD keys, POINTL point, DWORD* effect) override {
        if (!effect) {
            return E_POINTER;
        }
        const DWORD offered = *effect;
        *effect             = DROPEFFECT_NONE;
        if (!std::exchange(has_formats_, false) || !registration_->enabled_.load()) {
            return S_OK;
        }
        // Keep the receiver alive if its handler unregisters the window during dispatch.
        AddRef();
        const Common::ScopeExit release([this]() noexcept { Release(); });
        try {
            const auto  data   = ReadOffer(item, true);
            const DWORD action = DropEffect(offered, keys);
            if (action && data && registration_->enabled_.load() &&
                handler_(data.GetValue(), point, action)) {
                *effect = action;
            }
        } catch (...) {
            return E_FAIL;
        }
        return S_OK;
    }

private:

    /**
     * @brief COM owners of this receiver.
     */
    std::atomic<ULONG> references_{1};

    /**
     * @brief Shared state used to disable delivery from any thread.
     */
    std::shared_ptr<Registration> registration_;

    /**
     * @brief Application callback receiving accepted drops.
     */
    DropHandler handler_;

    /**
     * @brief Whether a readable format was advertised at drag entry.
     */
    bool has_formats_ = false;
};

/**
 * @brief Identify the window message used for invoking OLE cleanup on its owning thread.
 * @return Registered Win32 message or zero if it could not be allocated.
 */
UINT RemoveMessage() noexcept {
    static const UINT message = RegisterWindowMessageW(L"XOS.Clipboard.RemoveDropTarget");
    return message;
}

/**
 * @brief Revoke OLE when the registration is released or the window is destroyed.
 * @param window Native destination window on its owning thread.
 * @param message Native notification or removal request.
 * @param word Native word argument, carrying the registration identity for removal.
 * @param value Native long argument forwarded to the window chain.
 * @param id Identity of this window's registration.
 * @param reference The window's owned reference to the registration state.
 * @return Native message handling result.
 */
LRESULT CALLBACK DropWindowProc(
    HWND      window,
    UINT      message,
    WPARAM    word,
    LPARAM    value,
    UINT_PTR  id,
    DWORD_PTR reference) {
    const bool removal = message == RemoveMessage() && word == id;
    if (removal || message == WM_NCDESTROY) {
        std::unique_ptr<std::shared_ptr<Registration>> owner(
            reinterpret_cast<std::shared_ptr<Registration>*>(reference));
        auto& registration = **owner;
        registration.enabled_.store(false);
        registration.window_.store(nullptr);
        RemoveWindowSubclass(window, DropWindowProc, id);
        RevokeDragDrop(window);
        registration.receiver_->Release();
        OleUninitialize();
        if (removal) {
            return 0;
        }
    }
    return DefSubclassProc(window, message, word, value);
}

}  // namespace

/**
 * @brief Register the OLE receiver and bind its lifetime to the returned lease.
 * @param window Target window owned by the current UI thread.
 * @param handler Application callback moved into the receiver.
 * @return Lease that disables the receiver when released and queues cleanup on the window thread.
 */
std::shared_ptr<void> RegisterDropTarget(HWND window, DropHandler handler) {
    const auto thread = GetCurrentThreadId();
    if (!window || !handler || !RemoveMessage() ||
        GetWindowThreadProcessId(window, nullptr) != thread || FAILED(OleInitialize(nullptr))) {
        return {};
    }
    Common::ScopeExit uninitialize([]() noexcept { OleUninitialize(); });
    auto              registration = std::make_shared<Registration>();
    registration->window_.store(window);
    registration->thread_   = thread;
    auto  owner             = std::make_unique<std::shared_ptr<Registration>>(registration);
    auto* receiver          = new DropTarget(registration, std::move(handler));
    registration->receiver_ = receiver;
    Common::ScopeExit release([receiver]() noexcept { receiver->Release(); });
    if (FAILED(RegisterDragDrop(window, receiver))) {
        return {};
    }
    const auto id = reinterpret_cast<UINT_PTR>(registration.get());
    if (!SetWindowSubclass(window, DropWindowProc, id, reinterpret_cast<DWORD_PTR>(owner.get()))) {
        RevokeDragDrop(window);
        return {};
    }
    static_cast<void>(owner.release());
    uninitialize.Release();
    release.Release();
    return std::shared_ptr<void>(receiver, [registration, id](void*) noexcept {
        registration->enabled_.store(false);
        const auto destination = registration->window_.load();
        if (!destination) {
            return;
        }
        if (GetCurrentThreadId() == registration->thread_) {
            SendMessageW(destination, RemoveMessage(), id, 0);
        } else {
            PostMessageW(destination, RemoveMessage(), id, 0);
        }
    });
}

}  // namespace XOS::Clipboard
