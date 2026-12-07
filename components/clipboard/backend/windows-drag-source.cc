/**
 * @file windows-drag-source.cc
 * @brief Runs a native outgoing Win32 drag with an owned OLE data source.
 */

#include "../win32-drag.h"
#include "windows-drag-data.h"

#include <common/functional/scope-exit.h>

#include <ole2.h>

namespace XOS::Clipboard {
namespace {

/**
 * @brief Uses normal mouse and Escape behavior while OLE tracks the drag.
 */
class DragSource final : public IDropSource {
public:

    /**
     * @brief Expose the control interface for this native drag session.
     * @param id Requested COM interface.
     * @param object Receives the retained interface.
     * @return Native interface lookup status.
     */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) {
            return E_POINTER;
        }
        *object = nullptr;
        if (!IsEqualIID(id, IID_IUnknown) && !IsEqualIID(id, IID_IDropSource)) {
            return E_NOINTERFACE;
        }
        *object = static_cast<IDropSource*>(this);
        AddRef();
        return S_OK;
    }

    /**
     * @brief Retain the OLE drag source.
     * @return Updated reference count.
     */
    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++references_;
    }

    /**
     * @brief Release the OLE drag source.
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
     * @brief Cancel on Escape and drop on release of the left button.
     * @param escape Whether OLE observed Escape.
     * @param keys Mouse button and modifier state.
     * @return OLE continuation, cancellation, or drop status.
     */
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
        if (escape) {
            return DRAGDROP_S_CANCEL;
        }
        return (keys & MK_LBUTTON) ? S_OK : DRAGDROP_S_DROP;
    }

    /**
     * @brief Let OLE render its standard drag cursor.
     * @param effect Unused negotiated effect.
     * @return Native default-cursor status.
     */
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD /*effect*/) override {
        return DRAGDROP_S_USEDEFAULTCURSORS;
    }

private:

    /**
     * @brief COM references held by the caller and OLE.
     */
    std::atomic<ULONG> references_{1};
};

}  // namespace

/**
 * @brief Carry native clipboard formats through a user-initiated OLE drag.
 * @param data Borrowed portable representations.
 * @param effects Allowed drop actions.
 * @return The selected action, or no action if the drag was cancelled or failed.
 */
DWORD BeginDrag(const Data& data, DWORD effects) {
    if (!effects || data.GetRepresentations().empty() || FAILED(OleInitialize(nullptr))) {
        return DROPEFFECT_NONE;
    }
    const Common::ScopeExit uninitialize([]() noexcept { OleUninitialize(); });
    auto                    formats = Detail::PrepareWindowsFormats(data);
    if (!formats) {
        return DROPEFFECT_NONE;
    }
    auto*                   source = new DragSource;
    const Common::ScopeExit releaseSource([source]() noexcept { source->Release(); });
    auto*                   item = new Detail::DragData(std::move(formats.GetValue()));
    const Common::ScopeExit releaseItem([item]() noexcept { item->Release(); });
    DWORD                   effect = DROPEFFECT_NONE;
    return DoDragDrop(item, source, effects, &effect) == DRAGDROP_S_DROP ? effect : DROPEFFECT_NONE;
}

}  // namespace XOS::Clipboard
