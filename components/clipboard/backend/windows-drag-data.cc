/**
 * @file windows-drag-data.cc
 * @brief Publishes prepared representations through OLE IDataObject.
 */

#include "windows-drag-data.h"

#include <ole2.h>
#include <shlobj.h>

#include <algorithm>
#include <array>

namespace XOS::Clipboard::Detail {

/**
 * @brief Retain formats prepared by the clipboard backend.
 * @param formats Native memory objects moved into the drag source.
 */
DragData::DragData(WindowsFormats&& formats) noexcept : formats_(std::move(formats)) {
}

/**
 * @brief Provide the IUnknown or IDataObject interface.
 * @param id Requested COM interface identifier.
 * @param result Receives an owned interface reference.
 * @return COM status for the interface lookup.
 */
HRESULT STDMETHODCALLTYPE DragData::QueryInterface(REFIID id, void** result) {
    if (!result) {
        return E_POINTER;
    }
    *result = nullptr;
    if (!IsEqualIID(id, IID_IUnknown) && !IsEqualIID(id, IID_IDataObject)) {
        return E_NOINTERFACE;
    }
    *result = static_cast<IDataObject*>(this);
    AddRef();
    return S_OK;
}

/**
 * @brief Retain this COM object.
 * @return Updated reference count.
 */
ULONG STDMETHODCALLTYPE DragData::AddRef() {
    return ++references_;
}

/**
 * @brief Release a COM reference and delete after the last release.
 * @return Remaining references.
 */
ULONG STDMETHODCALLTYPE DragData::Release() {
    const auto remaining = --references_;
    if (remaining == 0) {
        delete this;
    }
    return remaining;
}

/**
 * @brief Return a copy of native data for an OLE consumer.
 * @param format Borrowed requested format.
 * @param medium Receives owned native storage.
 * @return Success or the native error.
 */
HRESULT STDMETHODCALLTYPE DragData::GetData(FORMATETC* format, STGMEDIUM* medium) {
    if (!medium) {
        return E_POINTER;
    }
    const auto status = QueryGetData(format);
    if (FAILED(status)) {
        return status;
    }
    const auto match = std::ranges::find_if(
        formats_, [&](const auto& entry) { return entry.first == format->cfFormat; });
    const auto copy = OleDuplicateData(match->second.get(), format->cfFormat, GMEM_MOVEABLE);
    if (!copy) {
        return E_OUTOFMEMORY;
    }
    *medium         = {};
    medium->tymed   = TYMED_HGLOBAL;
    medium->hGlobal = static_cast<HGLOBAL>(copy);
    return S_OK;
}

/**
 * @brief Decline requests using caller-allocated output storage.
 * @return E_NOTIMPL.
 */
HRESULT STDMETHODCALLTYPE DragData::GetDataHere(FORMATETC*, STGMEDIUM*) {
    return E_NOTIMPL;
}

/**
 * @brief Check for one advertised native format.
 * @param format Borrowed format and storage request.
 * @return Success or an OLE format, target, or allocation error.
 */
HRESULT STDMETHODCALLTYPE DragData::QueryGetData(FORMATETC* format) {
    if (!format) {
        return E_POINTER;
    }
    if ((format->tymed & TYMED_HGLOBAL) == 0) {
        return DV_E_TYMED;
    }
    if (format->dwAspect != DVASPECT_CONTENT || format->lindex != -1) {
        return DV_E_FORMATETC;
    }
    return std::ranges::any_of(
               formats_, [&](const auto& entry) { return entry.first == format->cfFormat; })
               ? S_OK
               : DV_E_FORMATETC;
}

/**
 * @brief Report that the request is already canonical.
 * @param out Output with no device-specific target allocated.
 * @return OLE same-format status.
 */
HRESULT STDMETHODCALLTYPE DragData::GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) {
    if (!out) {
        return E_POINTER;
    }
    out->ptd = nullptr;
    return DATA_S_SAMEFORMATETC;
}

/**
 * @brief Decline mutations of the transferred data.
 * @return E_NOTIMPL.
 */
HRESULT STDMETHODCALLTYPE DragData::SetData(FORMATETC*, STGMEDIUM*, BOOL) {
    return E_NOTIMPL;
}

/**
 * @brief Enumerate native formats available for reading from the drag offer.
 * @param direction DATADIR_GET for reads.
 * @param out Receives an owned COM enumerator.
 * @return COM result of creating the enumerator.
 */
HRESULT STDMETHODCALLTYPE DragData::EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    if (direction != DATADIR_GET) {
        return E_NOTIMPL;
    }
    std::array<FORMATETC, Data::kMaxFormats + 1> formats{};
    UINT                                         count = 0;
    for (const auto& entry : formats_) {
        formats[count++] = {
            static_cast<CLIPFORMAT>(entry.first), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    }
    return SHCreateStdEnumFmtEtc(count, formats.data(), out);
}

/**
 * @brief Decline an advisory subscription on the immutable item.
 * @return OLE_E_ADVISENOTSUPPORTED.
 */
HRESULT STDMETHODCALLTYPE DragData::DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) {
    return OLE_E_ADVISENOTSUPPORTED;
}

/**
 * @brief Report that advisory subscriptions are unavailable.
 * @return OLE_E_ADVISENOTSUPPORTED.
 */
HRESULT STDMETHODCALLTYPE DragData::DUnadvise(DWORD) {
    return OLE_E_ADVISENOTSUPPORTED;
}

/**
 * @brief Report that no advisory subscriptions can be enumerated.
 * @return OLE_E_ADVISENOTSUPPORTED.
 */
HRESULT STDMETHODCALLTYPE DragData::EnumDAdvise(IEnumSTATDATA**) {
    return OLE_E_ADVISENOTSUPPORTED;
}

}  // namespace XOS::Clipboard::Detail
