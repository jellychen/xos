/**
 * @file identity.h
 * @brief Retains a Windows certificate and the store backing its private key.
 */

#ifndef XOS_SERVICE_BACKEND_WINDOWS_IDENTITY_H
#define XOS_SERVICE_BACKEND_WINDOWS_IDENTITY_H

#include "../../service.h"

#include <windows.h>
#include <wincrypt.h>

namespace XOS::Service::Detail {

/**
 * @brief Owns the selected certificate and its Windows certificate store.
 */
struct WindowsIdentity {
    /**
     * @brief Adopt a Windows certificate store and selected certificate.
     * @param store Open Windows certificate store.
     * @param certificate Selected certificate context.
     */
    WindowsIdentity(HCERTSTORE store, PCCERT_CONTEXT certificate);

    WindowsIdentity(const WindowsIdentity&)            = delete;
    WindowsIdentity& operator=(const WindowsIdentity&) = delete;

    /**
     * @brief Release the selected certificate before closing its store.
     */
    ~WindowsIdentity();

    /**
     * @brief Certificate store retaining any in-memory private key.
     */
    HCERTSTORE store_;

    /**
     * @brief Selected certificate context.
     */
    PCCERT_CONTEXT certificate_;
};

/**
 * @brief Select an identity from a PKCS#12 bundle or the current user store.
 * @param options Requested identity source.
 * @param error Receives the setup failure.
 * @return Owned certificate and store on success.
 */
std::unique_ptr<WindowsIdentity> LoadWindowsIdentity(
    const TlsOptions& options,
    std::error_code&  error);

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_WINDOWS_IDENTITY_H
