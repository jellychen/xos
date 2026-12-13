/**
 * @file pipeline-store.h
 * @brief Device-scoped reuse of compiled single-sample pipeline sets.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_PIPELINE_STORE_H
#define XOS_PICASSO_XPU_BACKEND_PIPELINE_STORE_H

#include "host-context.h"

#include <stdexcept>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Associate each backend with its native pipeline set on the recording thread.
 * @details All render targets use the same format and sample count within an API.
 * Dimensions, queue storage and dynamic uniforms never belong to the cache.
 */
struct PipelineStore {
    /**
     * @brief Publish a set only after successful construction of every required state.
     * @tparam States Native set selected by the backend.
     * @tparam Factory Callable returning a shared owner of a complete set.
     * @param host Borrowed host handles and optional cache.
     * @param api Concrete backend after automatic selection.
     * @param device Logical device or current GLES resolver data.
     * @param create Compiler invoked only on a miss.
     * @return Shared set owned by the canvas and optionally the host.
     * @throws std::invalid_argument On reuse across native devices or providers.
     * @throws std::runtime_error When native compilation fails.
     */
    template <typename States, typename Factory>
    [[nodiscard]] static std::shared_ptr<States>
    Acquire(const HostContext& host, Backend api, void* device, Factory create) {
        auto* cache = host.pipeline_cache_;
        if (!host.IsExternal()) {
            /*
             * Metal and D3D12 pipeline objects retain their devices. Keep at
             * most one device per API and thread. An owned Vulkan device
             * dies with its root. A linked GLES context has no identity.
             */
            if (api != Backend::METAL && api != Backend::D3D12) {
                return create();
            }
            static thread_local PipelineCache local;
            if (local.device_ != device) {
                local.Reset();
            }
            cache = &local;
        }
        if (!cache) {
            return create();
        }
        if (cache->states_) {
            if (cache->backend_ != api || cache->device_ != device ||
                cache->resolver_ != host.get_proc_) {
                throw std::invalid_argument("Pipeline cache belongs to a different GPU context");
            }
            ++cache->hits_;
            return std::static_pointer_cast<States>(cache->states_);
        }
        auto states      = create();
        cache->states_   = states;
        cache->backend_  = api;
        cache->device_   = device;
        cache->resolver_ = host.get_proc_;
        return states;
    }
};

}

#endif
