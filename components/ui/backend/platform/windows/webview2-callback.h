/**
 * @file webview2-callback.h
 * @brief Owns one WebView2 asynchronous completion callable through COM.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_WEBVIEW2_CALLBACK_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_WEBVIEW2_CALLBACK_H

#include <atomic>
#include <utility>
#include <windows.h>
#include <unknwn.h>

namespace XOS::UI::Detail {

/**
 * @brief Implements a WebView2 completion interface with one result object argument.
 * @tparam Interface WebView2 completion interface.
 * @tparam Result Native result interface passed to Invoke.
 * @tparam Handler Owned completion callable.
 * @tparam First First argument used by the native callback interface.
 */
template <typename Interface, typename Result, typename Handler, typename First = HRESULT>
class WebView2Callback final : public Interface {
public:

    /**
     * @brief Store the completion callable with an initial reference count of one.
     * @param iid Static interface ID supplied by the WebView2 SDK.
     * @param handler Completion callable.
     */
    WebView2Callback(REFIID iid, Handler handler) : iid_(iid), handler_(std::move(handler)) {
    }

    /**
     * @brief Expose IUnknown and the implemented browser completion interface.
     * @param iid Requested COM interface.
     * @param output Result slot receiving the referenced interface.
     * @return COM query result.
     */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = nullptr;
        if (iid != iid_ && iid != __uuidof(IUnknown)) {
            return E_NOINTERFACE;
        }
        *output = static_cast<Interface*>(this);
        AddRef();
        return S_OK;
    }

    /**
     * @brief Retain the callback for the next caller.
     * @return Updated reference count.
     */
    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++refs_;
    }

    /**
     * @brief Destroy the callback after its last COM owner releases it.
     * @return Remaining reference count.
     */
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --refs_;
        if (!remaining) {
            delete this;
        }
        return remaining;
    }

    /**
     * @brief Deliver the initialization result without unwinding through the COM boundary.
     * @param status Native result code.
     * @param object Borrowed result object.
     * @return COM notification result.
     */
    HRESULT STDMETHODCALLTYPE Invoke(First status, Result* object) override {
        try {
            handler_(status, object);
            return S_OK;
        } catch (...) {
            return E_FAIL;
        }
    }

private:

    /**
     * @brief References held by the caller and the WebView2 runtime.
     */
    std::atomic<ULONG> refs_{1};

    /**
     * @brief Static ID of the supported browser callback interface.
     */
    REFIID iid_;

    /**
     * @brief User-thread completion, typically capturing a weak browser instance.
     */
    Handler handler_;
};

}

#endif
