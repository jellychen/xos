/**
 * @file shared-picture.cc
 * @brief Isolates D3D11 decoder synchronization and inter-device sharing.
 */

#include "shared-picture.h"

#include <d3d11.h>
#include <wrl/client.h>

extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
}

namespace XOS::AV::Detail {

/**
 * @brief Reject foreign device pointers before handing the texture to the immediate context.
 * @param frame Borrowed decoder frame.
 * @return Its verified D3D11 device or null.
 */
const AVD3D11VADeviceContext* PictureDevice(const AVFrame& frame) noexcept {
    const auto* ref = frame.hw_frames_ctx;
    if (!ref || !ref->data || ref->size < sizeof(AVHWFramesContext) ||
        frame.format != AV_PIX_FMT_D3D11 || !frame.data[0] || frame.width <= 0 ||
        frame.height <= 0 || (frame.width & 1) || (frame.height & 1)) {
        return nullptr;
    }
    const auto* frames = reinterpret_cast<const AVHWFramesContext*>(ref->data);
    if (!frames->device_ctx || frames->device_ctx->type != AV_HWDEVICE_TYPE_D3D11VA) {
        return nullptr;
    }
    const auto* device = static_cast<const AVD3D11VADeviceContext*>(frames->device_ctx->hwctx);
    if (!device || !device->device || !device->device_context || !device->lock || !device->unlock) {
        return nullptr;
    }
    auto*                texture = reinterpret_cast<ID3D11Texture2D*>(frame.data[0]);
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    const auto expected = frames->sw_format == AV_PIX_FMT_NV12   ? DXGI_FORMAT_NV12
                          : frames->sw_format == AV_PIX_FMT_P010 ? DXGI_FORMAT_P010
                                                                 : DXGI_FORMAT_UNKNOWN;
    if (expected == DXGI_FORMAT_UNKNOWN || desc.Format != expected || desc.MipLevels != 1 ||
        desc.SampleDesc.Count != 1 ||
        reinterpret_cast<uintptr_t>(frame.data[1]) >= desc.ArraySize ||
        desc.Width < UINT(frame.width) || desc.Height < UINT(frame.height)) {
        return nullptr;
    }
    Microsoft::WRL::ComPtr<ID3D11Device> owner;
    texture->GetDevice(&owner);
    return owner.Get() == device->device ? device : nullptr;
}

/** @brief A decoder texture array cannot in general be sampled on ANGLE's separate device. */
std::shared_ptr<void> ShareD3D11Picture(SharedPictures& pool, const AVFrame& frame, bool& busy) {
    using Microsoft::WRL::ComPtr;
    const auto* device = PictureDevice(frame);
    if (!device) {
        return {};
    }
    auto*                source = reinterpret_cast<ID3D11Texture2D*>(frame.data[0]);
    const auto           slice  = reinterpret_cast<uintptr_t>(frame.data[1]);
    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    desc.ArraySize      = 1;
    desc.Width          = frame.width;
    desc.Height         = frame.height;
    desc.Usage          = D3D11_USAGE_DEFAULT;
    desc.CPUAccessFlags = 0;
    desc.BindFlags      = D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags      = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    // Only reuse a slot when its last surface and the previous consumer are both finished.
    std::shared_ptr<ID3D11Texture2D> texture;
    ComPtr<IDXGIKeyedMutex>          mutex;
    for (auto& slot : pool) {
        if (slot.use_count() > 1) {
            continue;
        }
        if (slot) {
            D3D11_TEXTURE2D_DESC existing{};
            slot->GetDesc(&existing);
            ComPtr<ID3D11Device> owner;
            slot->GetDevice(&owner);
            if (existing.Width != desc.Width || existing.Height != desc.Height ||
                existing.Format != desc.Format || owner.Get() != device->device) {
                slot.reset();
            }
        }
        const bool fresh = !slot;
        if (fresh) {
            ID3D11Texture2D* created = nullptr;
            if (FAILED(device->device->CreateTexture2D(&desc, nullptr, &created))) {
                return {};
            }
            slot.reset(created, [](ID3D11Texture2D* object) { object->Release(); });
        }
        mutex.Reset();
        if (FAILED(slot->QueryInterface(IID_PPV_ARGS(&mutex)))) {
            slot.reset();
            return {};
        }
        const auto status = mutex->AcquireSync(fresh ? 0 : 1, 0);
        if (status == S_OK) {
            texture = slot;
            break;
        }
        if (status != WAIT_TIMEOUT) {
            slot.reset();
            return {};
        }
    }
    if (!texture) {
        busy = true;
        return {};
    }
    // FFmpeg serializes access to its immediate context using these callbacks.
    const D3D11_BOX visible{0, 0, 0, desc.Width, desc.Height, 1};
    device->lock(device->lock_ctx);
    device->device_context->CopySubresourceRegion(
        texture.get(), 0, 0, 0, 0, source, static_cast<UINT>(slice), &visible);
    device->device_context->Flush();
    device->unlock(device->lock_ctx);
    if (FAILED(mutex->ReleaseSync(1)) || FAILED(device->device->GetDeviceRemovedReason())) {
        for (auto& slot : pool) {
            if (slot == texture) {
                slot.reset();
                break;
            }
        }
        return {};
    }
    // This legacy handle is valid only while its producing texture is retained.
    ComPtr<IDXGIResource> resource;
    HANDLE                handle = nullptr;
    if (FAILED(texture->QueryInterface(IID_PPV_ARGS(&resource))) ||
        FAILED(resource->GetSharedHandle(&handle)) || !handle) {
        return {};
    }
    return std::shared_ptr<void>(std::move(texture), handle);
}

}  // namespace XOS::AV::Detail
