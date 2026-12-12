/**
 * @file d3d12-context.h
 * @brief Initialize native D3D12 queues independently of render targets.
 */

#ifndef XOS_PICASSO_XPU_PLATFORM_D3D12_CONTEXT_H
#define XOS_PICASSO_XPU_PLATFORM_D3D12_CONTEXT_H

#include "../backend/host-context.h"

#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <stdexcept>
#include <string>

namespace XOS::Picasso::Xpu::Detail {
/**
 * @brief Check each fallible native operation.
 * @param result HRESULT from the driver.
 * @throws std::runtime_error On failure.
 */
inline void CheckD3D12(HRESULT result) {
    if (FAILED(result)) {
        throw std::runtime_error("D3D12 failure " + std::to_string(result));
    }
}

/**
 * @brief Keep the D3D12 device and graphics queue alive together.
 */
struct D3D12Context {
    /**
     * @brief Adopt a validated host pair or open a private graphics queue.
     * @param host Native handles or an empty selection for discovery.
     * @throws std::runtime_error If no compatible queue is available.
     */
    explicit D3D12Context(const HostContext& host);

    /**
     * @brief Retained device used for private resource and pipeline creation.
     */
    Microsoft::WRL::ComPtr<ID3D12Device> gpu_;

    /**
     * @brief Retained graphics queue on which each batch signals its fence.
     */
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue_;
};

}

#endif
