/**
 * @file trace-denoise.cc
 * @brief Apply Intel Open Image Denoise to the final linear radiance image.
 */

#include "trace-denoise.h"

#ifdef NXR_TRACER_HAS_OIDN
#include <OpenImageDenoise/oidn.hpp>

#include <cmath>
#endif

namespace XOS::Nerion::Detail {

/**
 * @brief Filter a copy so an unavailable or failed filter leaves a usable render.
 * @param pixels Top-down linear HDR pixels and unchanged alpha.
 * @param size Image dimensions.
 * @param guides First-hit albedo and normal guides aligned with the color buffer.
 * @param quality Configured filter quality and latency trade-off.
 * @param stop Token consulted by OIDN's progress callback.
 * @param error Diagnostic if filtering does not complete.
 * @return True when the filter updates the output RGB channels.
 */
bool DenoiseTraceImage(
    std::vector<Color>&   pixels,
    PixelSize             size,
    const TraceGuides&    guides,
    TraceDenoiseQuality   quality,
    const TraceStopToken& stop,
    std::string&          error) {
#ifdef NXR_TRACER_HAS_OIDN
    if (stop.stop_requested()) {
        return false;
    }
#if OIDN_VERSION < 20300
    if (quality == TraceDenoiseQuality::FAST) {
        error = "Fast denoising requires Open Image Denoise 2.3 or newer";
        return false;
    }
#endif
    auto        device  = oidn::newDevice(oidn::DeviceType::CPU);
    const char* message = nullptr;
    if (!device) {
        (void)oidn::getError(message);
        error = message ? message : "Cannot create the OIDN CPU device";
        return false;
    }
    device.commit();
    if (device.getError(message) != oidn::Error::None) {
        error = message ? message : "Cannot initialize the OIDN CPU device";
        return false;
    }
    auto filter = device.newFilter("RT");
    if (!filter) {
        device.getError(message);
        error = message ? message : "Cannot create the OIDN RT filter";
        return false;
    }
    std::vector<Color> output(pixels.begin(), pixels.end());
    filter.setImage(
        "color", pixels.data(), oidn::Format::Float3, size.width_, size.height_, 0, sizeof(Color));
    filter.setImage(
        "output", output.data(), oidn::Format::Float3, size.width_, size.height_, 0, sizeof(Color));
    if (guides.albedo_.size() == pixels.size() && guides.normal_.size() == pixels.size()) {
        filter.setImage(
            "albedo",
            const_cast<Color*>(guides.albedo_.data()),
            oidn::Format::Float3,
            size.width_,
            size.height_,
            0,
            sizeof(Color));
        filter.setImage(
            "normal",
            const_cast<Color*>(guides.normal_.data()),
            oidn::Format::Float3,
            size.width_,
            size.height_,
            0,
            sizeof(Color));
    }
    filter.set("hdr", true);
    if (quality == TraceDenoiseQuality::BALANCED) {
        filter.set("quality", oidn::Quality::Balanced);
    }
#if OIDN_VERSION >= 20300
    if (quality == TraceDenoiseQuality::FAST) {
        filter.set("quality", oidn::Quality::Fast);
    }
#endif
    filter.setProgressMonitorFunction(
        [](void* user, double) {
            return !static_cast<const TraceStopToken*>(user)->stop_requested();
        },
        const_cast<TraceStopToken*>(&stop));
    filter.commit();
    filter.execute();
    if (stop.stop_requested()) {
        return false;
    }
    if (device.getError(message) != oidn::Error::None) {
        error = message ? message : "OIDN RT filtering failed";
        return false;
    }
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        if ((i & 1023u) == 0 && stop.stop_requested()) {
            return false;
        }
        const auto& pixel = output[i];
        if (!std::isfinite(pixel.r_) || !std::isfinite(pixel.g_) || !std::isfinite(pixel.b_)) {
            error = "OIDN returned non-finite radiance";
            return false;
        }
    }
    pixels.swap(output);
    return true;
#else
    (void)pixels;
    (void)size;
    (void)guides;
    (void)quality;
    (void)stop;
    error = "Nerion was built without Open Image Denoise";
    return false;
#endif
}

}  // namespace XOS::Nerion::Detail
