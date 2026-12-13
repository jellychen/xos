/**
 * @file host-context.h
 * @brief Optional initialized graphics objects supplied by an embedding application.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_HOST_CONTEXT_H
#define XOS_PICASSO_XPU_BACKEND_HOST_CONTEXT_H

#include "backend.h"

#include <cstdint>
#include <memory>

namespace XOS::Picasso::Xpu {

namespace Detail {
struct PipelineStore;
}

class PipelineCache;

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
     * @brief Optional pipeline owner for successive canvases on one borrowed device.
     * @details Consulted during construction only. Use one cache per current GL context.
     */
    PipelineCache* pipeline_cache_ = nullptr;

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

/**
 * @brief Retain compiled pipelines across canvases on a single external graphics device.
 * @details Confine access to the recording thread. Reset or destroy before releasing the
 * native device. For GLES, keep the original context current during use and teardown.
 * Existing canvases retain their own references after the cache is cleared.
 */
class PipelineCache {
public:

    /**
     * @brief Create an empty cache without allocating native resources.
     */
    PipelineCache() = default;

    /**
     * @brief Keep the owner local to one recording thread.
     * @param other Cache whose native resources cannot be copied.
     */
    PipelineCache(const PipelineCache& other) = delete;

    /**
     * @brief Prevent replacing a live device association by assignment.
     * @param other Cache associated with a separate lifetime.
     * @return Assignment is unavailable.
     */
    PipelineCache& operator=(const PipelineCache& other) = delete;

    /**
     * @brief Drop the retained pipeline set and allow binding a new device.
     */
    void Reset() noexcept {
        states_.reset();
        backend_  = Backend::AUTOMATIC;
        device_   = nullptr;
        resolver_ = nullptr;
        hits_     = 0;
    }

    /**
     * @brief Query reuse by independent root canvases since the last reset.
     * @return Number of constructions that skipped building the pipeline set.
     */
    [[nodiscard]] std::uint64_t Hits() const noexcept {
        return hits_;
    }

private:

    friend struct Detail::PipelineStore;

    /**
     * @brief Exactly one type of native pipeline set per compiled backend.
     */
    std::shared_ptr<void> states_;

    /**
     * @brief Concrete API identifying the stored type.
     */
    Backend backend_ = Backend::AUTOMATIC;

    /**
     * @brief Logical device identity or opaque callback data for the current GL context.
     */
    void* device_ = nullptr;

    /**
     * @brief GLES provider identity, null for explicit devices.
     */
    HostContext::Resolver resolver_ = nullptr;

    /**
     * @brief Successful lookups on the recording thread.
     */
    std::uint64_t hits_ = 0;
};

}

#endif
