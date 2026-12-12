/**
 * @file d3d12-context.cc
 * @brief Select or borrow a D3D12 graphics queue.
 */

#include "d3d12-context.h"

#include <stdexcept>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Adopt a validated host pair or open a private graphics queue.
 * @param host Native handles or an empty selection for discovery.
 * @throws std::runtime_error If no compatible queue is available.
 */
D3D12Context::D3D12Context(const HostContext& host) {
    if (host.IsExternal()) {
        gpu_   = static_cast<ID3D12Device*>(host.device_);
        queue_ = static_cast<ID3D12CommandQueue*>(host.queue_);
        Microsoft::WRL::ComPtr<ID3D12Device> owner;
        CheckD3D12(queue_->GetDevice(IID_PPV_ARGS(&owner)));
        if (owner.Get() != gpu_.Get() || queue_->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) {
            throw std::runtime_error("Expected a matching direct queue");
        }
    } else {
        CheckD3D12(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&gpu_)));
        D3D12_COMMAND_QUEUE_DESC desc{};
        CheckD3D12(gpu_->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue_)));
    }
}

}
