/**
 * @file windows-drag-data.h
 * @brief Implements the OLE representation provider for an outgoing drag.
 */

#ifndef XOS_CLIPBOARD_WINDOWS_DRAG_DATA_H
#define XOS_CLIPBOARD_WINDOWS_DRAG_DATA_H

#include "windows-data.h"

#include <objidl.h>

#include <atomic>

namespace XOS::Clipboard::Detail {

/**
 * @brief COM data object retaining the native formats advertised during a drag session.
 */
class DragData final : public IDataObject {
public:

    /**
     * @brief Take ownership of the native representations.
     * @param formats Prepared Windows memory objects to move into the data provider.
     */
    explicit DragData(WindowsFormats&& formats) noexcept;

    /**
     * @brief Request one of this object's COM interfaces.
     */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** result) override;

    /**
     * @brief Retain the object while an OLE caller holds it.
     */
    ULONG STDMETHODCALLTYPE AddRef() override;

    /**
     * @brief Destroy the object after the final OLE reference is released.
     */
    ULONG STDMETHODCALLTYPE Release() override;

    /**
     * @brief Supply a native storage medium owned by the drop target.
     */
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* format, STGMEDIUM* medium) override;

    /**
     * @brief Report that caller-allocated storage is unavailable.
     */
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override;

    /**
     * @brief Check whether the requested format and storage type are offered.
     */
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* format) override;

    /**
     * @brief Report that the supplied format is already canonical.
     */
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override;

    /**
     * @brief Reject modification of a drag payload after publication.
     */
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override;

    /**
     * @brief Enumerate the supported read formats for the drop target.
     */
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) override;

    /**
     * @brief Report that the immutable payload does not offer change notifications.
     */
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override;

    /**
     * @brief Report the absence of a native advisory subscription.
     */
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override;

    /**
     * @brief Report that the immutable payload has no advisory subscriptions.
     */
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override;

private:

    /**
     * @brief Number of active COM references, including the creator's initial reference.
     */
    std::atomic<ULONG> references_{1};

    /**
     * @brief Native storage retained until the OLE transfer finishes.
     */
    WindowsFormats formats_;
};

}  // namespace XOS::Clipboard::Detail

#endif  // XOS_CLIPBOARD_WINDOWS_DRAG_DATA_H
