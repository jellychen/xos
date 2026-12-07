/**
 * @file surface.cc
 * @brief Wraps borrowed or retained native presentation handles.
 */

#include "surface.h"

#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Store the validated native pointer and optional retention token.
 * @param kind Kind of resource or operation selected by the caller.
 * @param handle Backend or scene handle for the selected resource.
 * @param owner Owner keeping the borrowed native surface alive.
 */
Surface::Surface(SurfaceKind kind, void* handle, std::shared_ptr<void> owner) noexcept
    : kind_(kind), handle_(handle), owner_(std::move(owner)) {
}

/**
 * @brief Validate and wrap a handle whose lifetime remains with the host.
 * @param kind Kind of resource or operation selected by the caller.
 * @param handle Backend or scene handle for the selected resource.
 * @return Surface configuration returned by the operation.
 */
Surface Surface::Borrow(SurfaceKind kind, void* handle) {
    if (!handle) {
        throw std::invalid_argument("A surface requires a native handle");
    }
    return Surface{kind, handle, {}};
}

/**
 * @brief Capture the raw pointer before transferring the shared ownership token.
 * @param kind Kind of resource or operation selected by the caller.
 * @param handle Backend or scene handle for the selected resource.
 * @return Surface configuration returned by the operation.
 */
Surface Surface::Retain(SurfaceKind kind, std::shared_ptr<void> handle) {
    if (!handle) {
        throw std::invalid_argument("A surface requires a native handle");
    }
    // Borrowed address read before moving the retained token.
    auto* nativeHandle = handle.get();
    return Surface{kind, nativeHandle, std::move(handle)};
}

}  // namespace XOS::Nerion
