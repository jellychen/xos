/**
 * @file monitor-provider.h
 * @brief Opens the Windows WMI monitor namespace for structured queries.
 */

#ifndef NXR_PLATFORM_BACKEND_WINDOWS_MONITOR_PROVIDER_H
#define NXR_PLATFORM_BACKEND_WINDOWS_MONITOR_PROVIDER_H

#include "com-pointer.h"

#include <objbase.h>
#include <oleauto.h>
#include <wbemidl.h>

namespace XOS::Platform::Internal {

/**
 * @brief Owns a BSTR argument for a WMI call.
 */
struct AutomationString {
    /**
     * @brief Allocated string, or null when allocation failed.
     */
    BSTR value_;

    /**
     * @brief Copies a wide string into an Automation string owned by this scope.
     * @param text Null-terminated string read by SysAllocString.
     */
    explicit AutomationString(const wchar_t* text) : value_(SysAllocString(text)) {
    }

    /**
     * @brief Frees the Automation string using its matching allocator.
     */
    ~AutomationString() {
        SysFreeString(value_);
    }
};

/**
 * @brief Opens an apartment-local connection to the WMI monitor namespace.
 */
class MonitorProvider final {
public:

    /**
     * @brief Initializes COM and opens an authenticated WMI monitor connection on this thread.
     */
    MonitorProvider() {
        if (FAILED(apartment_) && apartment_ != RPC_E_CHANGED_MODE) {
            return;
        }
        ComPointer<IWbemLocator> locator;
        if (FAILED(CoCreateInstance(
                CLSID_WbemLocator,
                nullptr,
                CLSCTX_INPROC_SERVER,
                IID_IWbemLocator,
                reinterpret_cast<void**>(&locator.value_)))) {
            return;
        }
        AutomationString name(L"ROOT\\WMI");
        if (!name.value_ || FAILED(locator.value_->ConnectServer(
                                name.value_,
                                nullptr,
                                nullptr,
                                nullptr,
                                WBEM_FLAG_CONNECT_USE_MAX_WAIT,
                                nullptr,
                                nullptr,
                                &service_))) {
            return;
        }
        if (FAILED(CoSetProxyBlanket(
                service_,
                RPC_C_AUTHN_WINNT,
                RPC_C_AUTHZ_NONE,
                nullptr,
                RPC_C_AUTHN_LEVEL_CALL,
                RPC_C_IMP_LEVEL_IMPERSONATE,
                nullptr,
                EOAC_NONE))) {
            service_->Release();
            service_ = nullptr;
        }
    }

    /**
     * @brief Releases the WMI proxy before balancing COM initialization on the same thread.
     */
    ~MonitorProvider() {
        if (service_) {
            service_->Release();
        }
        if (SUCCEEDED(apartment_)) {
            CoUninitialize();
        }
    }

    /**
     * @brief Starts a forward-only WMI query or event stream on the apartment-local proxy.
     * @param query Null-terminated WQL statement.
     * @param result Receives the caller-owned COM enumerator on success.
     * @param events Whether to open an event stream instead of reading current instances.
     * @return True if WMI returned a usable enumerator.
     */
    bool Query(const wchar_t* query, IEnumWbemClassObject** result, bool events) const {
        if (!service_) {
            return false;
        }
        const AutomationString language(L"WQL");
        const AutomationString statement(query);
        if (!language.value_ || !statement.value_) {
            return false;
        }
        constexpr LONG flags = WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY;
        const HRESULT  status =
            events ? service_->ExecNotificationQuery(
                         language.value_, statement.value_, flags, nullptr, result)
                    : service_->ExecQuery(language.value_, statement.value_, flags, nullptr, result);
        return SUCCEEDED(status) && *result;
    }

private:

    // Only a successful initialization increments the current thread's COM initialization count.
    HRESULT apartment_ = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    // Used and released in the same apartment as it was obtained.
    IWbemServices* service_ = nullptr;
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_WINDOWS_MONITOR_PROVIDER_H
