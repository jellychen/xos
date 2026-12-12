/**
 * @file d3d12-host.cc
 * @brief Direct3D 12 borrowed queue and offscreen drawing regression.
 */

#include "pixel-tests.h"

#include <cstdio>
#include <exception>

#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>

/**
 * @brief Run the shared suite while the host retains the direct queue.
 * @return Nonzero when creation or rendering fails.
 */
int main() {
    using namespace XOS::Picasso;
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D12Device>       device;
    ComPtr<ID3D12CommandQueue> queue;
    D3D12_COMMAND_QUEUE_DESC   desc{};
    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))) ||
        FAILED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)))) {
        return 1;
    }
    try {
        Benchmark::CheckDevice({Xpu::Backend::D3D12, nullptr, device.Get(), queue.Get()});
        return queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
