/**
 * @file video-decode-options.h
 * @brief Selects video decoding policy and hardware backend.
 */

#ifndef XOS_AV_VIDEO_DECODE_OPTIONS_H
#define XOS_AV_VIDEO_DECODE_OPTIONS_H

#include "../async.h"
#include "../error.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

struct AVBufferRef;

namespace XOS::AV {

/**
 * @brief Governs initialization of hardware-accelerated codecs.
 */
enum class Acceleration {
    AUTO,      ///< Prefer hardware and fall back to software when it cannot initialize.
    SOFTWARE,  ///< Use the software implementation even if hardware is available.
    REQUIRED,  ///< Return an error when hardware cannot be used.
};

/**
 * @brief Output preference independent of the decoder device.
 */
enum class FrameOutput {
    RGBA,          ///< Always deliver packed pixels for CPU processing.
    YUV_PLANES,    ///< Prefer CPU YUV planes for GPU upload, falling back to RGBA.
    PRESENTATION,  ///< Prefer native handles, then compact CPU planes, then RGBA.
    NATIVE,        ///< Retain the decoder's hardware frame without mapping it to another API.
    SHARED_RGBA,   ///< Prefer a GPU-converted RGBA texture for devices without YUV interop.
    DIRECT,        ///< Require hardware storage. Permit only a direct mapping of decoder memory.
};

/**
 * @brief Input track and decoder acceleration settings.
 */
struct VideoDecodeOptions {
    std::optional<int> track_;                             ///< Absolute input stream index.
    Acceleration       acceleration_{Acceleration::AUTO};  ///< Device negotiation policy.
    std::string        device_;  ///< FFmpeg device type, e.g. videotoolbox or vaapi.
#if XOS_AV_HAS_ASYNC
    Common::StopToken stop_;  ///< Optional cancellation for input I/O.
#endif
    FrameOutput output_{FrameOutput::RGBA};  ///< Desired representation for new images.
    std::shared_ptr<const AVBufferRef>
        device_context_;  ///< Optional device retained by UseHardwareDevice.
    /**
     * @brief Reader-thread notification for video range waits, including retries.
     * @details True on entry and false on exit. Cache hits do not notify the observer.
     * Do not reenter the decoder. Inspect the operation result for success or failure.
     */
    std::function<void(bool)> on_network_wait_;

    /**
     * @brief Reuse an initialized FFmpeg AVHWDeviceContext owned by the rendering application.
     * @param device Reference from av_hwdevice_ctx_create or av_hwdevice_ctx_init, or null to
     * reset.
     * @return Success when retained. The caller keeps its own reference.
     */
    [[nodiscard]] Result<> UseHardwareDevice(const AVBufferRef* device);
};

}  // namespace XOS::AV

#endif
