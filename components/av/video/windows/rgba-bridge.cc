/**
 * @file rgba-bridge.cc
 * @brief Produce immutable, shareable SDR textures on the D3D11 decoder's GPU.
 */

#include "shared-picture.h"

#include <d3d11_3.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
}

namespace XOS::AV::Detail {
using Microsoft::WRL::ComPtr;

/** @brief Reuse the video processor across pictures from the same decoder and extent. */
class RgbaBridge {
public:

    /** @brief Validate both ends of the hardware color conversion before issuing any work. */
    bool Initialize(
        const AVD3D11VADeviceContext& device,
        const AVFrame&                frame,
        DXGI_FORMAT                   format,
        int                           rotation) {
        if (!device.device || !device.device_context ||
            FAILED(device.device->QueryInterface(IID_PPV_ARGS(&video_))) ||
            FAILED(device.device_context->QueryInterface(IID_PPV_ARGS(&commands_))) ||
            FAILED(device.device_context->QueryInterface(IID_PPV_ARGS(&context_)))) {
            return false;
        }
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
        content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        content.InputFrameRate = content.OutputFrameRate = {60, 1};
        const bool swap                                  = rotation == 90 || rotation == 270;
        content.InputWidth                               = frame.width;
        content.InputHeight                              = frame.height;
        content.OutputWidth                              = swap ? frame.height : frame.width;
        content.OutputHeight                             = swap ? frame.width : frame.height;
        content.Usage                                    = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        UINT input{}, output{};
        if (FAILED(video_->CreateVideoProcessorEnumerator(&content, &formats_)) ||
            FAILED(formats_->CheckVideoProcessorFormat(format, &input)) ||
            !(input & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT) ||
            FAILED(formats_->CheckVideoProcessorFormat(DXGI_FORMAT_R8G8B8A8_UNORM, &output)) ||
            !(output & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT) ||
            FAILED(video_->CreateVideoProcessor(formats_.Get(), 0, &processor_))) {
            return false;
        }
        if (rotation) {
            D3D11_VIDEO_PROCESSOR_CAPS caps{};
            if (FAILED(formats_->GetVideoProcessorCaps(&caps)) ||
                !(caps.FeatureCaps & D3D11_VIDEO_PROCESSOR_FEATURE_CAPS_ROTATION)) {
                return false;
            }
        }
        device_   = device.device;
        format_   = format;
        rotation_ = rotation;
        width_    = content.OutputWidth;
        height_   = content.OutputHeight;
        return true;
    }

    /** @brief Keep adapter and resolution changes out of the cached processor. */
    bool Matches(
        const AVD3D11VADeviceContext& device,
        const AVFrame&                frame,
        DXGI_FORMAT                   format,
        int                           rotation) const {
        const bool swap = rotation == 90 || rotation == 270;
        return device_ == device.device && format_ == format && rotation_ == rotation &&
               width_ == (swap ? frame.height : frame.width) &&
               height_ == (swap ? frame.width : frame.height);
    }

    /** @brief Submit one video pass. No view, decoder array slice or event escapes this call. */
    std::shared_ptr<void>
    Convert(const AVD3D11VADeviceContext& device, const AVFrame& frame, bool& busy) {
        auto*      texture = reinterpret_cast<ID3D11Texture2D*>(frame.data[0]);
        const auto slice   = reinterpret_cast<std::uintptr_t>(frame.data[1]);
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC view{};
        view.ViewDimension        = D3D11_VPIV_DIMENSION_TEXTURE2D;
        view.Texture2D.ArraySlice = static_cast<UINT>(slice);
        ComPtr<ID3D11VideoProcessorInputView> input;
        if (FAILED(video_->CreateVideoProcessorInputView(texture, formats_.Get(), &view, &input))) {
            return {};
        }
        // D3D12 and Vulkan import a dedicated NT handle. Never overwrite a texture still in use.
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width     = width_;
        desc.Height    = height_;
        desc.Format    = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.ArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
        ComPtr<ID3D11Texture2D>                result;
        ComPtr<IDXGIResource1>                 resource;
        ComPtr<ID3D11VideoProcessorOutputView> output;
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC target{};
        target.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        HANDLE handle{};
        if (FAILED(device_->CreateTexture2D(&desc, nullptr, &result)) ||
            FAILED(video_->CreateVideoProcessorOutputView(
                result.Get(), formats_.Get(), &target, &output)) ||
            FAILED(result.As(&resource)) ||
            FAILED(resource->CreateSharedHandle(
                nullptr,
                DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                nullptr,
                &handle))) {
            return {};
        }
        std::shared_ptr<void> shared(handle, CloseHandle);
        const auto            ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!ready) {
            return {};
        }
        const RECT                        source{0, 0, frame.width, frame.height};
        const RECT                        destination{0, 0, width_, height_};
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE color{};
        color.YCbCr_Matrix  = frame.colorspace == AVCOL_SPC_BT709;
        color.Nominal_Range = frame.color_range == AVCOL_RANGE_JPEG
                                  ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255
                                  : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb{};
        rgb.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable        = TRUE;
        stream.pInputSurface = input.Get();
        auto* processor      = processor_.Get();
        device.lock(device.lock_ctx);
        context_->VideoProcessorSetStreamFrameFormat(
            processor, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        context_->VideoProcessorSetStreamAutoProcessingMode(processor, 0, FALSE);
        context_->VideoProcessorSetStreamSourceRect(processor, 0, TRUE, &source);
        context_->VideoProcessorSetStreamDestRect(processor, 0, TRUE, &destination);
        if (rotation_) {
            // The display matrix is counterclockwise. The D3D11 processor rotates clockwise.
            const auto turn = rotation_ == 90    ? D3D11_VIDEO_PROCESSOR_ROTATION_270
                              : rotation_ == 180 ? D3D11_VIDEO_PROCESSOR_ROTATION_180
                                                 : D3D11_VIDEO_PROCESSOR_ROTATION_90;
            context_->VideoProcessorSetStreamRotation(processor, 0, TRUE, turn);
        }
        context_->VideoProcessorSetStreamColorSpace(processor, 0, &color);
        context_->VideoProcessorSetOutputColorSpace(processor, &rgb);
        const auto status = context_->VideoProcessorBlt(processor, output.Get(), 0, 1, &stream);
        if (SUCCEEDED(status)) {
            commands_->Flush1(D3D11_CONTEXT_TYPE_ALL, ready);
        }
        device.unlock(device.lock_ctx);
        // Only the decoder worker can wait. A slow or lost GPU cannot stall the paint thread.
        const auto wait = SUCCEEDED(status) ? WaitForSingleObject(ready, 50) : WAIT_FAILED;
        busy            = wait == WAIT_TIMEOUT;
        CloseHandle(ready);
        return wait == WAIT_OBJECT_0 && SUCCEEDED(device_->GetDeviceRemovedReason()) ? shared
                                                                                     : nullptr;
    }

private:

    ID3D11Device*                          device_{};  ///< Kept alive by the cached device context.
    DXGI_FORMAT                            format_{DXGI_FORMAT_UNKNOWN};
    int                                    rotation_{};
    int                                    width_{};
    int                                    height_{};
    ComPtr<ID3D11DeviceContext3>           commands_;
    ComPtr<ID3D11VideoDevice>              video_;
    ComPtr<ID3D11VideoContext>             context_;
    ComPtr<ID3D11VideoProcessorEnumerator> formats_;
    ComPtr<ID3D11VideoProcessor>           processor_;
};

/** @brief Reject unsupported matrices and interlaced input before changing decoder state. */
std::shared_ptr<void> ShareRgbaPicture(
    std::shared_ptr<RgbaBridge>& bridge,
    const AVFrame&               frame,
    int                          rotation,
    bool&                        busy) {
    const auto* device = PictureDevice(frame);
    if (!device ||
        (frame.colorspace != AVCOL_SPC_UNSPECIFIED && frame.colorspace != AVCOL_SPC_BT709 &&
         frame.colorspace != AVCOL_SPC_BT470BG && frame.colorspace != AVCOL_SPC_SMPTE170M) ||
        frame.color_trc == AVCOL_TRC_SMPTE2084 || frame.color_trc == AVCOL_TRC_ARIB_STD_B67) {
        return {};
    }
#ifdef AV_FRAME_FLAG_INTERLACED
    if (frame.flags & AV_FRAME_FLAG_INTERLACED) {
        return {};
    }
#endif
    const auto* frames = reinterpret_cast<const AVHWFramesContext*>(frame.hw_frames_ctx->data);
    const auto  format = frames->sw_format == AV_PIX_FMT_P010 ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
    if (!bridge || !bridge->Matches(*device, frame, format, rotation)) {
        auto processor = std::make_shared<RgbaBridge>();
        if (!processor->Initialize(*device, frame, format, rotation)) {
            return {};
        }
        bridge = std::move(processor);
    }
    return bridge->Convert(*device, frame, busy);
}
}  // namespace XOS::AV::Detail
