/**
 * @file report-events.cc
 * @brief Implements bounded Win32 location notifications without sharing reports across apartments.
 */

#include "report-events.h"

#if __has_include(<locationapi.h>)

namespace XOS::Location::Detail {

/**
 * @brief Close the notification handle after callbacks have released their COM references.
 */
ReportEvents::~ReportEvents() {
    if (event_) {
        CloseHandle(event_);
    }
}

/**
 * @brief Return the canonical IUnknown or the location event sink.
 * @param id Requested interface ID.
 * @param value Receives the requested owned reference.
 * @return Standard COM interface lookup status.
 */
HRESULT STDMETHODCALLTYPE ReportEvents::QueryInterface(REFIID id, void** value) {
    if (!value) {
        return E_POINTER;
    }
    *value = nullptr;
    if (id != __uuidof(IUnknown) && id != __uuidof(ILocationEvents)) {
        return E_NOINTERFACE;
    }
    *value = static_cast<ILocationEvents*>(this);
    AddRef();
    return S_OK;
}

/**
 * @brief Retain the listener while the caller or COM is using it.
 * @return Updated reference count.
 */
ULONG STDMETHODCALLTYPE ReportEvents::AddRef() {
    return owners_.fetch_add(1, std::memory_order_relaxed) + 1;
}

/**
 * @brief Release the listener, closing its event after the final reference.
 * @return Updated reference count.
 */
ULONG STDMETHODCALLTYPE ReportEvents::Release() {
    const auto remaining = owners_.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (remaining == 0) {
        delete this;
    }
    return remaining;
}

/**
 * @brief Notify the caller that the provider produced a report.
 * @param type Report type associated with this listener.
 * @param report Borrowed report already available through the locator.
 * @return S_OK after signaling.
 */
HRESULT STDMETHODCALLTYPE ReportEvents::OnLocationChanged(REFIID type, ILocationReport* report) {
    static_cast<void>(type);
    static_cast<void>(report);
    SetEvent(event_);
    return S_OK;
}

/**
 * @brief Notify the caller of a change in permission or sensor availability.
 * @param type Report type associated with this listener.
 * @param status New provider status.
 * @return S_OK after signaling.
 */
HRESULT STDMETHODCALLTYPE
ReportEvents::OnStatusChanged(REFIID type, LOCATION_REPORT_STATUS status) {
    static_cast<void>(type);
    status_.store(status, std::memory_order_relaxed);
    SetEvent(event_);
    return S_OK;
}

std::optional<Error> ReportEvents::Failure() const noexcept {
    switch (status_.load(std::memory_order_relaxed)) {
    case REPORT_ACCESS_DENIED: return Error::PERMISSION_DENIED;
    case REPORT_NOT_SUPPORTED: return Error::UNSUPPORTED;
    case REPORT_ERROR:         return Error::PROVIDER_UNAVAILABLE;
    default:                   return std::nullopt;
    }
}

/**
 * @brief Check whether the notification event was allocated.
 * @return True when the provider can safely use this listener.
 */
bool ReportEvents::IsReady() const noexcept {
    return event_ != nullptr;
}

/**
 * @brief Wait for a report while processing apartment callbacks when required by COM.
 * @param duration Maximum wait in milliseconds.
 */
void ReportEvents::Wait(std::chrono::milliseconds duration) const noexcept {
    if (duration.count() > 0) {
        DWORD  index = 0;
        HANDLE event = event_;
        CoWaitForMultipleHandles(
            COWAIT_DISPATCH_CALLS, static_cast<DWORD>(duration.count()), 1, &event, &index);
    }
}

}  // namespace XOS::Location::Detail

#endif
