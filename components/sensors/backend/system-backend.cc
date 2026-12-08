/**
 * @file system-backend.cc
 * @brief Connects the public system provider to native and derived endpoints.
 */

#include "platform.h"
#include "derived-reader.h"

#include <algorithm>
#include <array>
#include <utility>

namespace XOS::Sensors {
namespace {

/**
 * @brief Prefix for derived endpoints. Native providers use operating system prefixes.
 */
constexpr std::string_view kDerivedPrefix = "derived:";

/**
 * @brief Maps a derived quantity to its required physical sensor.
 * @param kind Desired derived quantity.
 * @return Kind of the source device.
 */
Kind SourceKind(Kind kind) noexcept {
    return kind == Kind::AMBIENT_LIGHT ? Kind::LIGHT : Kind::ACCELEROMETER;
}

/**
 * @brief Adds an endpoint for each available physical input of the required type.
 * @param sensors Native catalog to extend.
 * @param nativeCount Number of native entries at the beginning of the catalog.
 * @param kind Quantity to derive.
 * @param label Description prefix.
 */
void AddDerived(
    std::vector<SensorInfo>& sensors,
    std::size_t              nativeCount,
    Kind                     kind,
    std::string_view         label) {
    const bool nativeDefault =
        std::any_of(sensors.begin(), sensors.begin() + nativeCount, [kind](const SensorInfo& info) {
            return info.kind_ == kind;
        });

    // Keep derived devices individually selectable even when a native counterpart exists.
    for (std::size_t index = 0; index < nativeCount; ++index) {
        const auto& source = sensors[index];
        if (source.kind_ != SourceKind(kind)) {
            continue;
        }

        SensorInfo info;
        info.kind_        = kind;
        info.id_          = std::string(kDerivedPrefix) + source.id_;
        info.description_ = std::string(label) + " (" + source.description_ + ")";
        info.is_default_  = !nativeDefault && source.is_default_;
        info.rates_       = source.rates_;
        if (source.Supports(Feature::ALWAYS_ON)) {
            info.features_.push_back(Feature::ALWAYS_ON);
        }
        sensors.push_back(std::move(info));
    }
}

/**
 * @brief Extends the compiled native provider with conversions from measured signals.
 */
class SystemProvider final : public Backend {
public:

    /**
     * @brief Enumerates both native devices and derived quantities.
     * @return Snapshot of endpoints or the native discovery error.
     */
    Result<std::vector<SensorInfo>> Discover() const override {
        auto result = Detail::DiscoverPlatform();
        if (!result) {
            return result;
        }

        auto&      sensors = result.GetValue();
        const auto count   = sensors.size();
        AddDerived(sensors, count, Kind::AMBIENT_LIGHT, "Ambient light level");
        AddDerived(sensors, count, Kind::ORIENTATION, "Gravity orientation");
        AddDerived(sensors, count, Kind::ROTATION, "Gravity attitude");
        AddDerived(sensors, count, Kind::TILT, "Gravity tilt");
        return result;
    }

    /**
     * @brief Opens a device or resolves and wraps its physical source.
     * @param info Endpoint selected from Discover.
     * @param options Validated settings for the requested quantity.
     * @return An open stream or a setup error.
     */
    Result<std::unique_ptr<Reader>> Open(const SensorInfo& info, const Options& options)
        const override {
        if (!info.id_.starts_with(kDerivedPrefix)) {
            return Detail::OpenPlatform(info, options);
        }

        auto sensors = Detail::DiscoverPlatform();
        if (!sensors) {
            return Result<std::unique_ptr<Reader>>::Failure(sensors.GetError());
        }

        const auto  sourceId = std::string_view(info.id_).substr(kDerivedPrefix.size());
        const auto  kind     = SourceKind(info.kind_);
        const auto& entries  = sensors.GetValue();
        const auto  source   = std::ranges::find_if(entries, [&](const SensorInfo& entry) {
            return entry.kind_ == kind && entry.id_ == sourceId;
        });
        if (source == entries.end()) {
            return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::DISCONNECTED});
        }

        // Prefer the gravity channel, where supplied, to reduce errors due to motion.
        Options sourceOptions;
        sourceOptions.rate_hz_   = options.rate_hz_;
        sourceOptions.always_on_ = options.always_on_;
        if (kind == Kind::ACCELEROMETER && source->Supports(Feature::ACCELERATION_MODE)) {
            sourceOptions.acceleration_ = AccelerationMode::GRAVITY;
        }
        auto stream = Detail::OpenPlatform(*source, sourceOptions);
        if (!stream) {
            return stream;
        }
        return Result<std::unique_ptr<Reader>>::Success(
            std::make_unique<Detail::DerivedReader>(info.kind_, std::move(stream).GetValue()));
    }
};

}  // namespace

/**
 * @brief Provides the process-wide stateless dispatch object.
 * @return A shared provider for this build target.
 */
const Backend& SystemBackend() noexcept {
    static const SystemProvider kProvider;
    return kProvider;
}

}  // namespace XOS::Sensors
