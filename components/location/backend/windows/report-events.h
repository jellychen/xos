/**
 * @file report-events.h
 * @brief Declares the COM listener that activates Win32 positioning and signals readiness.
 */

#ifndef XOS_LOCATION_BACKEND_WINDOWS_REPORT_EVENTS_H
#define XOS_LOCATION_BACKEND_WINDOWS_REPORT_EVENTS_H

#if __has_include(<locationapi.h>)

#include "../../error.h"

#include <atomic>
#include <chrono>
#include <optional>

#include <windows.h>
#include <locationapi.h>

namespace XOS::Location::Detail {

/**
 * @brief Keeps the Win32 location provider active while a one-shot request is waiting.
 * @details COM owns references while a listener is registered or a callback is active.
 */
class ReportEvents final : public ILocationEvents {
public:

    /**
     * @brief Close the event after the last COM owner releases the listener.
     */
    ~ReportEvents();

    /**
     * @brief Get either COM interface supported by the listener.
     * @param id Requested interface ID.
     * @param value Receives an owned interface pointer on success.
     * @return Standard COM interface lookup status.
     */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** value) override;

    /**
     * @brief Retain a COM reference.
     * @return Updated reference count.
     */
    ULONG STDMETHODCALLTYPE AddRef() override;

    /**
     * @brief Release a COM reference and destroy the listener at zero.
     * @return Updated reference count.
     */
    ULONG STDMETHODCALLTYPE Release() override;

    /**
     * @brief Wake the request so it can fetch the current report in its own apartment.
     * @param type Report type for this registration.
     * @param report Borrowed report delivered by COM.
     * @return S_OK after acknowledging the event.
     */
    HRESULT STDMETHODCALLTYPE OnLocationChanged(REFIID type, ILocationReport* report) override;

    /**
     * @brief Wake the request when the provider status changes.
     * @param type Report type for this registration.
     * @param status New provider status.
     * @return S_OK after acknowledging the event.
     */
    HRESULT STDMETHODCALLTYPE OnStatusChanged(REFIID type, LOCATION_REPORT_STATUS status) override;

    /**
     * @brief Check whether the event needed by the request was allocated.
     * @return True when the listener can wake its owner.
     */
    [[nodiscard]] bool IsReady() const noexcept;

    /** @brief Return a provider failure reported while waiting for a fix. */
    [[nodiscard]] std::optional<Error> Failure() const noexcept;

    /**
     * @brief Wait for an update or a bounded timeout while allowing COM dispatch.
     * @param duration Maximum wait in milliseconds, bounded by the enclosing request.
     */
    void Wait(std::chrono::milliseconds duration) const noexcept;

private:

    /**
     * @brief COM ownership count and auto-reset notification event.
     */
    std::atomic<ULONG> owners_{1};
    std::atomic<LOCATION_REPORT_STATUS> status_{REPORT_INITIALIZING};
    HANDLE             event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
};

}  // namespace XOS::Location::Detail

#endif
#endif  // XOS_LOCATION_BACKEND_WINDOWS_REPORT_EVENTS_H
