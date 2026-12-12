/**
 * @file host-context.h
 * @brief Optional initialized graphics objects supplied by an embedding application.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_HOST_CONTEXT_H
#define XOS_PICASSO_XPU_BACKEND_HOST_CONTEXT_H

#include "backend.h"

#include <cstdint>

namespace XOS::Picasso::Xpu {

/**
 * @brief Borrow native handles from one API until canvas destruction on its recording thread.
 * @details Serialize all host queue access. Keep a borrowed GL context current through destruction.
 */
struct HostContext {
    /**
     * @brief Select one concrete API for borrowed handles. Automatic allows internal creation only.
     */
    Backend backend_ = Backend::AUTOMATIC;

    /**
     * @brief Vulkan physical device or optional GLES resolver data. Null for other APIs.
     */
    void* context_ = nullptr;

    /**
     * @brief VkDevice, ID3D12Device or bridged MTLDevice. Null for GLES or internal creation.
     */
    void* device_ = nullptr;

    /**
     * @brief VkQueue, direct ID3D12CommandQueue or bridged MTLCommandQueue. Null for GLES.
     */
    void* queue_ = nullptr;

    /**
     * @brief Graphics queue family of a borrowed Vulkan queue, ignored elsewhere.
     */
    std::uint32_t queue_family_ = 0;

    /**
     * @brief Untyped GL entry point, cast back to its native ABI before calling.
     */
    using Proc = void (*)();

    /**
     * @brief Resolve a null-terminated GL function name with optional host data.
     */
    using Resolver = Proc (*)(void*, const char*);

    /**
     * @brief Required for GLES, null for explicit APIs. Only used during construction.
     */
    Resolver get_proc_ = nullptr;

    /**
     * @brief Borrow a current GLES 3 context without linking or loading a driver.
     * @param resolver Supplies every entry point. The provider must outlive the canvas.
     * @param data Optional resolver argument borrowed during initialization.
     * @return Context descriptor for the current thread.
     */
    [[nodiscard]] static HostContext ForGles(Resolver resolver, void* data = nullptr) noexcept {
        HostContext host;
        host.backend_  = Backend::GLES;
        host.context_  = data;
        host.get_proc_ = resolver;
        return host;
    }

    /**
     * @brief Determine whether native objects were supplied.
     * @return True when the host selects an external environment.
     */
    [[nodiscard]] bool IsExternal() const noexcept {
        return context_ || device_ || queue_ || get_proc_;
    }
};

}

#endif
