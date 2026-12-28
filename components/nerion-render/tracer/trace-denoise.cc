/**
 * @file trace-denoise.cc
 * @brief Apply Intel Open Image Denoise to the final linear radiance image.
 */

#include "trace-denoise.h"

#ifdef NXR_RENDER_TRACER_HAS_OIDN
#include <OpenImageDenoise/oidn.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>
#endif

namespace XOS::Nerion::Detail {

#ifdef NXR_RENDER_TRACER_HAS_OIDN
namespace {

/**
 * @brief Find the tracing adapter in OIDN's independent device enumeration.
 * @param trace Device which integrated the submitted paths.
 * @return Physical OIDN index or -1 for an unavailable or ambiguous match.
 */
int FilterAdapter(const TraceDeviceInfo& trace) {
    int match = -1;
    for (int index = 0, count = oidn::getNumPhysicalDevices(); index < count; ++index) {
        const oidn::PhysicalDeviceRef device{index};
        const auto                    type = device.get<oidn::DeviceType>("type");
        if (trace.backend_ == TraceBackend::CPU) {
            if (type == oidn::DeviceType::CPU) {
                return index;
            }
            continue;
        }
        if (type == oidn::DeviceType::CPU || type == oidn::DeviceType::Default) {
            continue;
        }

        /*
         * Never guess using a backend-local ordinal. Identical boards in one
         * machine must remain distinct even if a driver reorders its list.
         */
        if (trace.uuid_ && device.get<bool>("uuidSupported")) {
            const auto [bytes, size] = device.getData("uuid");
            if (bytes && size == trace.uuid_->size() &&
                std::memcmp(bytes, trace.uuid_->data(), size) == 0) {
                return index;
            }
            continue;
        }
        if (trace.luid_ && device.get<bool>("luidSupported")) {
            const auto [bytes, size] = device.getData("luid");
            if (bytes && size == trace.luid_->size()) {
                if (std::memcmp(bytes, trace.luid_->data(), size) == 0) {
                    return index;
                }
#if defined(__APPLE__) && OIDN_VERSION >= 20300
                /*
                 * MoltenVK and Metal OIDN can serialize the same registry
                 * identifier in opposite byte orders. Require the entire
                 * identifier and the integrated Apple adapter name to match.
                 */
                const bool vulkan = trace.backend_ == TraceBackend::VULKAN_COMPUTE ||
                                    trace.backend_ == TraceBackend::VULKAN_RAY_TRACING;
                if (vulkan && trace.vendor_id_ == 0x106b &&
                    trace.type_ == TraceDeviceType::INTEGRATED_GPU &&
                    type == oidn::DeviceType::Metal &&
                    device.get<std::string>("name") == trace.name_ &&
                    std::equal(
                        trace.luid_->rbegin(),
                        trace.luid_->rend(),
                        static_cast<const unsigned char*>(bytes))) {
                    return index;
                }
#endif
            }
            continue;
        }
#if defined(__APPLE__) && OIDN_VERSION >= 20300
        /*
         * When the tracing API and OIDN share no identifier, accept
         * only a unique integrated Metal adapter for the named SoC.
         */
        if (type == oidn::DeviceType::Metal && trace.type_ == TraceDeviceType::INTEGRATED_GPU &&
            device.get<std::string>("name") == trace.name_) {
            if (match >= 0) {
                return -1;
            }
            match = index;
        }
#endif
    }
    return match;
}

/**
 * @brief Own a complete OIDN job so cached filters never point into a caller's image.
 * @details A worker has exclusive ownership until synchronous completion. The callback
 *          references the stable token inside this allocation, even after a cache hit.
 */
struct FilterSlot {
    /**
     * @brief Physical adapter and committed OIDN context for all allocations below.
     */
    int             index_{-1};
    oidn::DeviceRef device_;

    /**
     * @brief The complete image layout and network selection used at commit time.
     */
    PixelSize           size_{};
    TraceDenoiseQuality quality_{};
    bool                guided_{};

    /**
     * @brief Job-local cancellation state. Replace before each execution.
     */
    TraceStopToken stop_;

    /**
     * @brief OIDN-owned color, albedo and normal images. Destroy the filter first.
     */
    std::array<oidn::BufferRef, 3> buffers_;
    oidn::FilterRef                filter_;
};

/**
 * @brief Exchange one idle filter per device class without serializing renders.
 * @param gpu Select the GPU or CPU cache.
 * @param replacement Return an idle filter, or pass null to borrow the current one.
 * @return Previous item, destroyed by the caller outside the lock when replaced.
 */
std::unique_ptr<FilterSlot> ExchangeFilter(bool gpu, std::unique_ptr<FilterSlot> replacement) {
    static std::array<std::unique_ptr<FilterSlot>, 2> slots;
    static std::mutex                                 mutex;
    const std::lock_guard                             lock(mutex);
    return std::exchange(slots[gpu ? 1 : 0], std::move(replacement));
}

/**
 * @brief Commit a new OIDN context for the exact physical adapter.
 * @param index Adapter resolved against the integrator.
 * @param error Creation or commit diagnostic.
 * @return Retained device or an empty reference on error.
 */
oidn::DeviceRef FilterDevice(int index, std::string& error) {
    auto        device  = oidn::newDevice(index);
    const char* message = nullptr;
    if (!device) {
        (void)oidn::getError(message);
        error = message ? message : "Cannot create the selected OIDN device";
        return {};
    }
    device.commit();
    if (device.getError(message) != oidn::Error::None) {
        error = message ? message : "Cannot initialize the selected OIDN device";
        return {};
    }
    return device;
}

}  // namespace
#endif

/**
 * @brief Keep optional SDK types out of the public capability query.
 * @param device Adapter used to trace the image.
 * @return Whether OIDN exposes the same device.
 */
bool HasDenoiseAdapter([[maybe_unused]] const TraceDeviceInfo& device) {
#ifdef NXR_RENDER_TRACER_HAS_OIDN
    return device.backend_ != TraceBackend::AUTO && FilterAdapter(device) >= 0;
#else
    return false;
#endif
}

/**
 * @brief Filter a copy so an unavailable or failed filter leaves a usable render.
 * @param result Selected device, linear input and filter diagnostics.
 * @param size Image dimensions.
 * @param guides First-hit albedo and normal guides aligned with the color buffer.
 * @param quality Configured filter quality and latency trade-off.
 * @param stop Token consulted by OIDN's progress callback.
 * @return True when the filter updates the output RGB channels.
 */
bool DenoiseTraceImage(
    TraceResult&          result,
    PixelSize             size,
    const TraceGuides&    guides,
    TraceDenoiseQuality   quality,
    const TraceStopToken& stop) {
    auto& error = result.denoise_error_;
#ifdef NXR_RENDER_TRACER_HAS_OIDN
    auto& pixels = result.linear_pixels_;
    if (stop.stop_requested()) {
        return false;
    }
#if OIDN_VERSION < 20300
    if (quality == TraceDenoiseQuality::FAST) {
        error = "Fast denoising requires Open Image Denoise 2.3 or newer";
        return false;
    }
#endif
    const auto index = result.device_ ? FilterAdapter(*result.device_) : -1;
    if (index < 0) {
        error = "OIDN is unavailable on the selected trace device";
        return false;
    }
    const auto gpu = result.backend_ != TraceBackend::CPU;
    const auto guided =
        guides.albedo_.size() == pixels.size() && guides.normal_.size() == pixels.size();
    const auto bytes = pixels.size() * sizeof(Color);
    auto       slot  = ExchangeFilter(gpu, nullptr);
    if (!slot || slot->index_ != index) {
        slot          = std::make_unique<FilterSlot>();
        slot->index_  = index;
        slot->device_ = FilterDevice(index, error);
        if (!slot->device_) {
            return false;
        }
    }

    auto&       device  = slot->device_;
    auto&       filter  = slot->filter_;
    auto&       buffers = slot->buffers_;
    const char* message = nullptr;
    slot->stop_         = stop;
    if (!filter || size != slot->size_ || quality != slot->quality_ || guided != slot->guided_) {
        /*
         * Rebinding a filter while changing dimensions or guide inputs would
         * require another commit. Release the old scratch space before resizing.
         */
        filter         = {};
        buffers        = {};
        slot->size_    = size;
        slot->quality_ = quality;
        slot->guided_  = guided;
        filter         = device.newFilter("RT");
        if (!filter) {
            (void)device.getError(message);
            error = message ? message : "Cannot create the OIDN RT filter";
            return false;
        }
        constexpr std::array names{"color", "albedo", "normal"};
        for (unsigned i = 0; i < (guided ? 3u : 1u); ++i) {
            buffers[i] = device.newBuffer(bytes);
            if (!buffers[i]) {
                (void)device.getError(message);
                error = message ? message : "Cannot allocate the OIDN input buffers";
                return false;
            }
            filter.setImage(
                names[i],
                buffers[i],
                oidn::Format::Float3,
                size.width_,
                size.height_,
                0,
                sizeof(Color));
        }
        filter.setImage(
            "output",
            buffers[0],
            oidn::Format::Float3,
            size.width_,
            size.height_,
            0,
            sizeof(Color));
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
            &slot->stop_);
        filter.commit();
        if (device.getError(message) != oidn::Error::None) {
            error = message ? message : "Cannot configure the OIDN RT filter";
            return false;
        }
    }

    /*
     * OIDN may not be able to access host vectors on a discrete GPU. These
     * private bindings support in-place filtering while keeping the original
     * linear result intact on allocation, upload or execution failure.
     */
    buffers[0].write(0, bytes, pixels.data());
    if (guided) {
        buffers[1].write(0, bytes, guides.albedo_.data());
        buffers[2].write(0, bytes, guides.normal_.data());
    }
    if (device.getError(message) != oidn::Error::None) {
        error = message ? message : "Cannot upload OIDN images";
        return false;
    }
    filter.execute();
    if (stop.stop_requested()) {
        return false;
    }
    std::vector<Color> output(pixels.size());
    buffers[0].read(0, bytes, output.data());
    if (device.getError(message) != oidn::Error::None) {
        error = message ? message : "OIDN RT filtering failed";
        return false;
    }
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        if ((i & 1023u) == 0 && stop.stop_requested()) {
            return false;
        }
        /*
         * OIDN owns only RGB. Reinstate exact coverage and keep completely
         * uncovered pixels black for subsequent straight-alpha compositing.
         */
        auto& pixel = output[i];
        pixel.a_    = pixels[i].a_;
        if (pixel.a_ == 0) {
            pixel = Color{0, 0, 0, 0};
        }
        if (!std::isfinite(pixel.r_) || !std::isfinite(pixel.g_) || !std::isfinite(pixel.b_)) {
            error = "OIDN returned non-finite radiance";
            return false;
        }
    }
    result.denoise_device_ = oidn::PhysicalDeviceRef{index}.get<std::string>("name");
    result.gpu_denoise_    = gpu;
    result.denoise_guides_ = guided;
    pixels.swap(output);

    /*
     * Retain up to 96 MiB of input planes per class for interactive work.
     * Larger offline jobs release all storage, including the network scratch.
     */
    constexpr auto kImageBudget = 96u * 1024u * 1024u;
    if (bytes <= kImageBudget / (guided ? 3u : 1u)) {
        ExchangeFilter(gpu, std::move(slot));
    }
    return true;
#else
    (void)size;
    (void)guides;
    (void)quality;
    (void)stop;
    error = "Nerion was built without Open Image Denoise";
    return false;
#endif
}

}  // namespace XOS::Nerion::Detail
