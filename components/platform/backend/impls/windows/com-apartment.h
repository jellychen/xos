/**
 * @file com-apartment.h
 * @brief Balances the thread’s COM apartment initialization.
 */

#ifndef NXR_PLATFORM_BACKEND_WINDOWS_COM_APARTMENT_H
#define NXR_PLATFORM_BACKEND_WINDOWS_COM_APARTMENT_H

#include <windows.h>
#include <objbase.h>

namespace XOS::Platform::Internal {

/**
 * @brief Balances the thread’s COM apartment initialization.
 */
struct ComApartment {
    /**
     * @brief Initializes the current thread for COM and retains the result for balanced cleanup.
     * @param model Apartment and initialization flags to pass to COM.
     */
    explicit ComApartment(DWORD model = COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)
        : initialized_(CoInitializeEx(nullptr, model)) {
    }

    /**
     * @brief Prevents acquiring cleanup ownership by copying an initialized apartment.
     */
    ComApartment(const ComApartment&) = delete;

    /**
     * @brief Disallows replacing the thread-local COM initialization by copy.
     */
    ComApartment& operator=(const ComApartment&) = delete;

    /**
     * @brief HRESULT indicating whether this scope must uninitialize COM.
     */
    const HRESULT initialized_;

    /**
     * @brief Releases the native resource acquired by this scope.
     */
    ~ComApartment() {
        if (SUCCEEDED(initialized_)) {
            CoUninitialize();
        }
    }
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_WINDOWS_COM_APARTMENT_H
