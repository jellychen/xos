/**
 * @file av-capabilities.cc
 * @brief Queries registered FFmpeg features and the compiled audio output backend.
 */

#include "av-capabilities.h"
#include "video-encoder.h"
#include "../audio/system-support.h"

extern "C" {
#include <libavutil/hwcontext.h>
}

namespace XOS::AV {

/**
 * @brief Report video, muxing, audio, and accelerator availability in the linked SDK.
 * @return Build capabilities without initializing physical devices.
 */
Capabilities QueryCapabilities() {
    Capabilities support;
    const auto*  mp4    = av_guess_format("mp4", nullptr, nullptr);
    void*        cursor = nullptr;  // FFmpeg's opaque codec iterator.
    while (const auto* codec = av_codec_iterate(&cursor)) {
        support.video_decode_ |= codec->type == AVMEDIA_TYPE_VIDEO && av_codec_is_decoder(codec);
    }
    support.mp4_export_          = mp4 && Detail::HasVideoEncoder(*mp4);
    support.aac_export_          = avcodec_find_encoder(AV_CODEC_ID_AAC) != nullptr;
    support.native_audio_output_ = Audio::IsCurrentSystemSupported() == SystemSupport::SUPPORTED;
    auto type                    = AV_HWDEVICE_TYPE_NONE;
    while ((type = av_hwdevice_iterate_types(type)) != AV_HWDEVICE_TYPE_NONE) {
        if (const auto* name = av_hwdevice_get_type_name(type)) {
            support.hardware_devices_.emplace_back(name);
        }
    }
    return support;
}

}  // namespace XOS::AV
