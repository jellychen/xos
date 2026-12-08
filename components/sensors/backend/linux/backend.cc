/**
 * @file backend.cc
 * @brief Discovers and samples Linux Industrial I/O sensor channels.
 */

#include "../platform.h"
#include "../conversion.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <locale>
#include <sstream>
#include <string_view>
#include <utility>

namespace XOS::Sensors::Detail {
namespace {

namespace Fs  = std::filesystem;
using Clock   = std::chrono::steady_clock;
using Pending = Result<std::optional<Reading>>;

/**
 * @brief Device directory containing the kernel Industrial I/O ABI.
 */
constexpr std::string_view kRoot = "/sys/bus/iio/devices";

/**
 * @brief Describes the layout and scaling of a group of IIO channels.
 */
struct Channel {
    /**
     * @brief Public quantity and IIO filename prefix.
     */
    Kind        kind_;
    const char* name_;

    /**
     * @brief Number of axes and factor from the IIO ABI unit to the public unit.
     */
    std::size_t axes_;
    double      units_;
};

/**
 * @brief Ambient temperature channel used independently and as barometer metadata.
 */
constexpr Channel kAmbientTemperature{Kind::AMBIENT_TEMPERATURE, "in_temp_ambient", 1, 1e-3};

/**
 * @brief Standard IIO channel names, axes and unit factors.
 */
constexpr Channel kChannels[] = {
    {      Kind::ACCELEROMETER,            "in_accel", 3,      1.0},
    {          Kind::GYROSCOPE,          "in_anglvel", 3, kDegrees},
    {       Kind::MAGNETOMETER,             "in_magn", 3,     1e-4},
    {              Kind::LIGHT,      "in_illuminance", 1,      1.0},
    {Kind::AMBIENT_TEMPERATURE,     "in_temp_ambient", 1,     1e-3},
    {           Kind::HUMIDITY, "in_humidityrelative", 1,     1e-3},
    {           Kind::PRESSURE,         "in_pressure", 1,      1e3},
};

/**
 * @brief Maps a failure from the filesystem while retaining errno.
 * @param code Error from POSIX or the standard filesystem library.
 * @return Portable classification and the native error code.
 */
Error FileError(int code) noexcept {
    switch (code) {
    case EPERM:
    case EACCES: return {ErrorCode::PERMISSION_DENIED, code};
    case EAGAIN:
    case EBUSY:
    case EINTR:  return {ErrorCode::BUSY, code};
    case ENOENT:
    case ENODEV:
    case ENXIO:  return {ErrorCode::DISCONNECTED, code};
    default:     return {ErrorCode::DEVICE_ERROR, code};
    }
}

/**
 * @brief Reads one short IIO sysfs attribute.
 * @param path Selected attribute path underneath the device directory.
 * @return Attribute text or its read error.
 */
Result<std::string> ReadText(const Fs::path& path) {
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file(
        std::fopen(path.c_str(), "r"), std::fclose);
    if (!file) {
        return Result<std::string>::Failure(FileError(errno));
    }

    std::array<char, 512> buffer{};
    if (std::fgets(buffer.data(), static_cast<int>(buffer.size()), file.get()) == nullptr) {
        return Result<std::string>::Failure(
            std::ferror(file.get()) ? FileError(errno) : Error{ErrorCode::INVALID_READING});
    }

    std::string line(buffer.data());
    if (line.size() == buffer.size() - 1 && line.back() != '\n') {
        return Result<std::string>::Failure({ErrorCode::INVALID_READING});
    }
    if (!line.empty() && line.back() == '\n') {
        line.pop_back();
    }
    return Result<std::string>::Success(std::move(line));
}

/**
 * @brief Reads a finite decimal in the kernel's locale-independent format.
 * @param path IIO numeric attribute.
 * @return Parsed number or typed error.
 */
Result<double> ReadNumber(const Fs::path& path) {
    auto text = ReadText(path);
    if (!text) {
        return Result<double>::Failure(text.GetError());
    }

    std::istringstream stream(std::move(text).GetValue());
    stream.imbue(std::locale::classic());
    double value = 0.0;
    if (!(stream >> value) || !std::isfinite(value) || !(stream >> std::ws).eof()) {
        return Result<double>::Failure({ErrorCode::INVALID_READING});
    }
    return Result<double>::Success(value);
}

/**
 * @brief Builds an axis-specific channel name.
 * @param channel Channel definition.
 * @param axis Axis index, with zero for a scalar.
 * @return Kernel attribute stem.
 */
std::string Stem(const Channel& channel, std::size_t axis) {
    std::string stem(channel.name_);
    if (channel.axes_ == 3) {
        stem += "_";
        stem += "xyz"[axis];
    }
    return stem;
}

/**
 * @brief Checks whether an optional attribute is exposed by the driver.
 * @param path Device attribute path.
 * @return True when the entry is present or stat was denied by permissions.
 */
bool Exists(const Fs::path& path) {
    std::error_code error;
    return Fs::exists(path, error) || error == std::errc::permission_denied;
}

/**
 * @brief Checks that every component has either a processed or a raw channel.
 * @param device Directory for one IIO device.
 * @param channel Quantity to probe.
 * @return True if all axes are exposed.
 */
bool HasChannel(const Fs::path& device, const Channel& channel) {
    for (std::size_t axis = 0; axis < channel.axes_; ++axis) {
        const auto stem = Stem(channel, axis);
        if (!Exists(device / (stem + "_input")) && !Exists(device / (stem + "_raw"))) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Reads an optional correction from the per-axis or per-device attributes.
 * @param device Directory containing the attributes.
 * @param specific Per-axis name.
 * @param common Shared name when no per-axis attribute exists.
 * @param fallback Default when the driver omits the correction.
 * @return Correction or an error reading a present attribute.
 */
Result<double> ReadCorrection(
    const Fs::path&    device,
    const std::string& specific,
    const std::string& common,
    double             fallback) {
    if (Exists(device / specific)) {
        return ReadNumber(device / specific);
    }
    if (specific != common && Exists(device / common)) {
        return ReadNumber(device / common);
    }
    return Result<double>::Success(fallback);
}

/**
 * @brief Reads one axis or scalar with IIO-compliant offset and scale.
 * @param device Device directory.
 * @param channel Channel providing the measurement.
 * @param axis Index of the component.
 * @return Measurement in the public API unit, or an I/O or validation error.
 */
Result<double> ReadChannel(const Fs::path& device, const Channel& channel, std::size_t axis) {
    const auto stem = Stem(channel, axis);
    if (Exists(device / (stem + "_input"))) {
        const auto value = ReadNumber(device / (stem + "_input"));
        return value ? Result<double>::Success(value.GetValue() * channel.units_) : value;
    }

    const auto raw = ReadNumber(device / (stem + "_raw"));
    if (!raw) {
        return raw;
    }
    const auto offset =
        ReadCorrection(device, stem + "_offset", std::string(channel.name_) + "_offset", 0.0);
    if (!offset) {
        return offset;
    }

    // A raw value without a scale has no defined SI unit.
    const auto scale =
        ReadCorrection(device, stem + "_scale", std::string(channel.name_) + "_scale", 0.0);
    if (!scale) {
        return scale;
    }
    if (scale.GetValue() <= 0.0) {
        return Result<double>::Failure({ErrorCode::INVALID_READING});
    }
    return Result<double>::Success(
        (raw.GetValue() + offset.GetValue()) * scale.GetValue() * channel.units_);
}

/**
 * @brief Reads the mounting transform used to map chip axes into the device frame.
 * @param device Directory containing the optional mounting matrix.
 * @param channel Motion channel.
 * @return Row-major 3x3 matrix or a malformed-attribute error.
 */
Result<std::array<double, 9>> ReadMountMatrix(const Fs::path& device, const Channel& channel) {
    const std::array<double, 9> identity = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const auto channelPath               = device / (std::string(channel.name_) + "_mount_matrix");
    const auto path = Exists(channelPath) ? channelPath : device / "mount_matrix";
    if (channel.axes_ != 3 || !Exists(path)) {
        return Result<std::array<double, 9>>::Success(identity);
    }

    auto text = ReadText(path);
    if (!text) {
        return Result<std::array<double, 9>>::Failure(text.GetError());
    }

    // The kernel separates elements with commas and rows with semicolons.
    auto& line = text.GetValue();
    std::replace(line.begin(), line.end(), ',', ' ');
    std::replace(line.begin(), line.end(), ';', ' ');
    std::istringstream stream(line);
    stream.imbue(std::locale::classic());
    std::array<double, 9> matrix{};
    for (double& item : matrix) {
        if (!(stream >> item) || !std::isfinite(item) || std::abs(item) > 1.0) {
            return Result<std::array<double, 9>>::Failure({ErrorCode::INVALID_READING});
        }
    }
    if (!(stream >> std::ws).eof()) {
        return Result<std::array<double, 9>>::Failure({ErrorCode::INVALID_READING});
    }
    return Result<std::array<double, 9>>::Success(matrix);
}

/**
 * @brief Applies the kernel mounting matrix to a sampled vector.
 * @param matrix Row-major 3x3 rotation.
 * @param input Motion components in chip axes.
 * @return Motion in the installed device axes.
 */
Vector Mount(const std::array<double, 9>& matrix, const std::array<double, 3>& input) noexcept {
    return {
        matrix[0] * input[0] + matrix[1] * input[1] + matrix[2] * input[2],
        matrix[3] * input[0] + matrix[4] * input[1] + matrix[5] * input[2],
        matrix[6] * input[0] + matrix[7] * input[1] + matrix[8] * input[2]};
}

/**
 * @brief Owns the channel paths and polling cadence for an IIO endpoint.
 */
class IioReader final : public Reader {
public:

    /**
     * @brief Selects an IIO device, channel and software read interval.
     * @param path Selected device directory.
     * @param channel Static channel descriptor.
     * @param matrix Device mounting transform.
     * @param hasTemperature Whether pressure can include ambient temperature.
     * @param rate Requested snapshot frequency in hertz, or zero for the default.
     */
    IioReader(
        Fs::path&&                   path,
        const Channel&               channel,
        const std::array<double, 9>& matrix,
        bool                         hasTemperature,
        double                       rate)
        : path_(std::move(path)),
          channel_(channel),
          matrix_(matrix),
          has_temperature_(hasTemperature),
          period_(std::chrono::duration_cast<Clock::duration>(
              std::chrono::duration<double>(1.0 / (rate > 0.0 ? rate : 20.0)))) {
    }

    /**
     * @brief Captures a snapshot when the software sampling interval elapses.
     * @return A sample, an empty value before the next interval, or an I/O error.
     */
    Pending Poll() override {
        const auto now = Clock::now();
        if (now < next_) {
            return Pending::Success(std::nullopt);
        }

        // Keep retries rate-limited even when a kernel attribute is temporarily busy.
        next_ = now + period_;
        std::array<double, 3> values{};
        for (std::size_t axis = 0; axis < channel_.axes_; ++axis) {
            const auto value = ReadChannel(path_, channel_, axis);
            if (!value) {
                return Pending::Failure(value.GetError());
            }
            values[axis] = value.GetValue();
        }

        Reading reading;
        if (channel_.axes_ == 3) {
            reading.value_ = Mount(matrix_, values);
        } else if (channel_.kind_ == Kind::HUMIDITY) {
            reading.value_ = Humidity{values[0], std::nullopt};
        } else if (channel_.kind_ == Kind::PRESSURE) {
            Pressure pressure{values[0], std::nullopt};
            if (has_temperature_) {
                const auto temperature = ReadChannel(path_, kAmbientTemperature, 0);
                if (temperature && std::isfinite(temperature.GetValue())) {
                    pressure.temperature_ = temperature.GetValue();
                }
            }
            reading.value_ = pressure;
        } else {
            reading.value_ = values[0];
        }
        return Pending::Success(std::move(reading));
    }

private:

    /**
     * @brief Device directory, channel contract and device coordinate transform.
     */
    Fs::path              path_;
    const Channel&        channel_;
    std::array<double, 9> matrix_;
    bool                  has_temperature_;

    /**
     * @brief Minimum spacing and next eligible snapshot time.
     */
    Clock::duration   period_;
    Clock::time_point next_ = Clock::time_point::min();
};

/**
 * @brief Validates a kernel-generated IIO device name.
 * @param name Device-directory basename.
 * @return True for iio:device followed only by decimal digits.
 */
bool IsDevice(std::string_view name) noexcept {
    const std::string_view prefix = "iio:device";
    return name.starts_with(prefix) && name.size() > prefix.size() &&
           std::ranges::all_of(
               name.substr(prefix.size()), [](char value) { return value >= '0' && value <= '9'; });
}

}  // namespace

/**
 * @brief Enumerates IIO devices and their exposed channels.
 * @return Available endpoints, or a failure accessing sysfs.
 */
Result<std::vector<SensorInfo>> DiscoverPlatform() {
    std::vector<SensorInfo> sensors;
    std::error_code         error;
    Fs::directory_iterator  device(kRoot, error);
    if (error == std::errc::no_such_file_or_directory) {
        return Result<std::vector<SensorInfo>>::Success(std::move(sensors));
    }

    // Root access failures differ from machines with a valid but empty IIO catalog.
    for (; !error && device != Fs::directory_iterator(); device.increment(error)) {
        const auto& path = device->path();
        const auto  name = path.filename().string();
        if (!IsDevice(name)) {
            continue;
        }

        const auto label       = ReadText(path / "name");
        const auto description = label ? label.GetValue() : name;
        for (const auto& channel : kChannels) {
            if (!HasChannel(path, channel)) {
                continue;
            }
            SensorInfo info;
            info.kind_        = channel.kind_;
            info.id_          = "linux:" + name;
            info.description_ = description;
            info.rates_.push_back({0.1, 1000.0, 0.0});
            if (info.kind_ == Kind::PRESSURE && HasChannel(path, kAmbientTemperature)) {
                info.features_.push_back(Feature::PRESSURE_TEMPERATURE);
            }
            sensors.push_back(std::move(info));
        }
    }
    if (error) {
        return Result<std::vector<SensorInfo>>::Failure(FileError(error.value()));
    }

    std::ranges::sort(sensors, [](const SensorInfo& first, const SensorInfo& second) {
        return first.kind_ != second.kind_ ? first.kind_ < second.kind_ : first.id_ < second.id_;
    });
    std::optional<Kind> previous;
    for (auto& info : sensors) {
        info.is_default_ = previous != info.kind_;
        previous         = info.kind_;
    }
    return Result<std::vector<SensorInfo>>::Success(std::move(sensors));
}

/**
 * @brief Opens one channel without writing to global kernel configuration.
 * @param info Previously discovered endpoint.
 * @param options Requested software sampling frequency.
 * @return The reader or an invalid argument, channel or mount-matrix error.
 */
Result<std::unique_ptr<Reader>> OpenPlatform(const SensorInfo& info, const Options& options) {
    const auto id = std::string_view(info.id_);
    if (!id.starts_with("linux:") || !IsDevice(id.substr(6))) {
        return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::INVALID_ARGUMENT});
    }
    if (options.rate_hz_ != 0.0 && (options.rate_hz_ < 0.1 || options.rate_hz_ > 1000.0)) {
        return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::UNSUPPORTED_FEATURE});
    }

    auto       path    = Fs::path(kRoot) / id.substr(6);
    const auto channel = std::ranges::find(kChannels, info.kind_, &Channel::kind_);
    if (channel == std::end(kChannels) || !HasChannel(path, *channel)) {
        return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::DISCONNECTED});
    }
    auto matrix = ReadMountMatrix(path, *channel);
    if (!matrix) {
        return Result<std::unique_ptr<Reader>>::Failure(matrix.GetError());
    }
    return Result<std::unique_ptr<Reader>>::Success(std::make_unique<IioReader>(
        std::move(path),
        *channel,
        matrix.GetValue(),
        info.Supports(Feature::PRESSURE_TEMPERATURE),
        options.rate_hz_));
}

}  // namespace XOS::Sensors::Detail
