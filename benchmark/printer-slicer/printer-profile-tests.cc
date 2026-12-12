/**
 * @file
 * @brief Verifies preset composition, bed placement, infill continuity and staged delivery.
 */

#include "fixtures.h"
#include "components/printer-slicer/print-host.h"
#include "components/printer-slicer/hosts/http-print-host.h"
#include "components/printer-slicer/geometry/segment-distance.h"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace XOS::PrinterSlicer::Tests {

namespace {

/**
 * @brief Rejects a failed device or geometry invariant.
 * @param condition Condition checked.
 * @param message Diagnostic.
 * @throws std::runtime_error On failure.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Simulates a host in memory, including mismatches and transport errors.
 */
class MemoryHost final : public PrintHost {
public:

    /**
     * @brief Advertised target and counters for detecting premature uploads.
     */
    PhysicalPrinter unit_{"test-machine", "A", 0.5, true};
    unsigned        probes_ = 0, uploads_ = 0;
    /**
     * @brief Failure injection and retained payload.
     */
    bool        fail_   = false;
    StopSource* cancel_ = nullptr;
    std::string bytes_;

    /**
     * @brief Returns the selected unit without contacting a real printer.
     * @param stop Caller cancellation state.
     * @return Simulated printer.
     */
    std::variant<PhysicalPrinter, SliceError> Probe(StopToken stop) override {
        ++probes_;
        Check(!stop.stop_requested(), "probed after cancellation");
        if (cancel_) {
            cancel_->request_stop();
        }
        return unit_;
    }

protected:

    /**
     * @brief Records an upload, without any physical side effects.
     * @param device Expected physical destination.
     * @param gcode Command bytes staged for transfer.
     * @param stop Job cancellation token.
     * @return NONE after retaining the bytes.
     * @throws std::runtime_error For the injected transport failure.
     */
    SliceError Upload(const PhysicalPrinter& device, std::string_view gcode, StopToken stop)
        override {
        ++uploads_;
        if (fail_ || stop.stop_requested() || device.device_id_ != unit_.device_id_) {
            throw std::runtime_error("simulated connection failure");
        }
        bytes_ = gcode;
        return {};
    }
};

/**
 * @brief Builds a synthetic printer with explicit material limits and a center-origin circular bed.
 * @return Independent test profile.
 */
PrinterProfile Setup() {
    PrinterProfile profile;
    auto&          machine                  = profile.machine_;
    machine.model_                          = "test-machine";
    machine.nozzle_diameter_mm_             = 0.5;
    machine.max_nozzle_c_                   = 250;
    machine.max_bed_c_                      = 110;
    machine.gcode_.build_size_              = {24, 24, 75};
    machine.gcode_.bed_shape_               = BedShape::CIRCULAR;
    machine.gcode_.center_origin_           = true;
    machine.gcode_.max_flow_                = 8;
    machine.gcode_.z_speed_                 = 12;
    machine.motion_.print_acceleration_     = 777;
    profile.filament_.material_             = "ABS";
    profile.filament_.max_flow_mm3_s_       = 5;
    profile.filament_.nozzle_c_             = 230;
    profile.filament_.bed_c_                = 100;
    profile.filament_.compatible_models_    = {"test-machine", "second-model"};
    profile.process_.compatible_nozzles_mm_ = {0.4, 0.5};
    profile.process_.line_width_mm_         = 0.5;
    profile.process_.first_layer_height_mm_ = 0.225;
    return profile;
}

/**
 * @brief Exercises printer switching, optional identity and transactional validation.
 */
void TestProfiles() {
    auto profile = Setup();
    Check(!profile.SameHardwareAndSpool(profile), "unknown spool and device matched");
    profile.device_id_ = "A";
    profile.spool_id_  = "spool-1";
    auto other         = profile;
    Check(profile.SameHardwareAndSpool(other), "matching recorded hardware was rejected");
    other.spool_id_ = "spool-2";
    Check(!profile.SameHardwareAndSpool(other), "different spools matched");
    Pipeline job;
    job.UseAutomaticSupports();
    Check(
        job.SetPrinterProfile(profile).code_ == ErrorCode::NONE && job.SupportsEnabled() &&
            job.options_.line_width_ == 0.5 && job.options_.layer_height_ == 0.25 &&
            job.support_timing_.motion_.print_acceleration_ == 777 &&
            job.support_timing_.gcode_.max_flow_ == 5,
        "setup was not applied consistently");
    const auto invalid = [&](const auto& mutate) {
        auto bad = profile;
        mutate(bad);
        Check(
            job.SetPrinterProfile(bad).code_ == ErrorCode::INVALID_OPTIONS &&
                job.options_.line_width_ == 0.5 && job.support_timing_.gcode_.max_flow_ == 5,
            "invalid preset modified the job or was accepted");
    };
    invalid([](auto& p) { p.machine_.nozzle_diameter_mm_ = 0.6; });
    invalid([](auto& p) { p.process_.first_layer_height_mm_ = 0.51; });
    invalid([](auto& p) { p.filament_.diameter_mm_ = 2.85; });
    invalid([](auto& p) { p.filament_.minimum_nozzle_mm_ = 0.6; });
    invalid([](auto& p) { p.machine_.model_ = "unsupported"; });
    invalid([](auto& p) { p.filament_.bed_c_ = 111; });
    invalid([](auto& p) { p.machine_.max_bed_c_ = 0; });
    invalid([](auto& p) { p.machine_.gcode_.has_heated_bed_ = false; });
    invalid([](auto& p) { p.machine_.gcode_.max_flow_ = 1001; });
    invalid([](auto& p) { p.filament_.nozzle_c_ = 251; });
    invalid(
        [](auto& p) { p.filament_.max_flow_mm3_s_ = std::numeric_limits<double>::quiet_NaN(); });
    invalid([](auto& p) { p.machine_.gcode_.build_size_.x = 25; });
    invalid([](auto& p) { p.machine_.motion_.travel_acceleration_ = 0; });
    other.machine_.model_              = "second-model";
    other.machine_.nozzle_diameter_mm_ = 0.4;
    other.process_.line_width_mm_      = 0;
    other.filament_.max_flow_mm3_s_    = 15;
    Check(
        job.SetPrinterProfile(other).code_ == ErrorCode::NONE && job.options_.line_width_ == 0.45 &&
            job.options_.layer_height_ == 0.2 && job.support_timing_.gcode_.max_flow_ == 8 &&
            job.SupportsEnabled(),
        "switching nozzle variants kept stale settings");
    other.machine_.max_bed_c_ = 0;
    other.filament_.bed_c_    = 0;
    const auto         model  = Box(10, 10, 2);
    std::ostringstream output;
    Check(
        job.SetPrinterProfile(other).code_ == ErrorCode::NONE &&
            SliceToGcode(model.View(), output, job).code_ == ErrorCode::NONE &&
            output.str().find("M140") == std::string::npos &&
            output.str().find("M190") == std::string::npos &&
            output.str().find("M109 S230") != std::string::npos,
        "printer without a bed heater received bed commands");
}

/**
 * @brief Ensures only complete files reach the correct device, including failed transfers.
 */
void TestHost() {
    auto       profile = Setup();
    const auto model   = Box(10, 10, 2);
    const auto large   = Box(20, 20, 2);
    MemoryHost host;
    Pipeline   pipeline;
    Check(
        host.UploadGcode(model.View(), profile).code_ == ErrorCode::INVALID_OPTIONS,
        "unnamed physical target accepted");
    profile.device_id_ = "A";
    Check(pipeline.SetPrinterProfile(profile).code_ == ErrorCode::NONE, "profile rejected");
    std::ostringstream output;
    Check(
        SliceToGcode(large.View(), output, pipeline).code_ == ErrorCode::INVALID_OPTIONS &&
            output.str().empty() &&
            host.UploadGcode(large.View(), profile).code_ == ErrorCode::INVALID_OPTIONS &&
            host.probes_ == 0,
        "circular bed accepted square corners");
    Check(
        SliceToGcode(model.View(), output, pipeline).code_ == ErrorCode::NONE &&
            output.str().find("M109 S230") != std::string::npos &&
            output.str().find("M190 S100") != std::string::npos &&
            output.str().find("G0 Z0.22500 F720.0") != std::string::npos &&
            output.str().find("X-4.75000") != std::string::npos &&
            output.str().find("Y-4.75000") != std::string::npos,
        "device preset lost temperatures, Z speed or signed coordinates");
    const auto actual   = host.unit_;
    const auto mismatch = [&](const auto& mutate) {
        host.unit_ = actual;
        mutate(host.unit_);
        Check(
            host.UploadGcode(model.View(), profile).code_ == ErrorCode::INVALID_OPTIONS &&
                host.uploads_ == 0,
            "sent commands to an incompatible device");
    };
    mismatch([](auto& unit) { unit.nozzle_diameter_mm_ = 0.6; });
    mismatch([](auto& unit) { unit.device_id_ = "B"; });
    mismatch([](auto& unit) { unit.model_ = "other"; });
    mismatch([](auto& unit) { unit.accepts_relative_e_ = false; });
    host.unit_ = actual;
    StopSource stop;
    pipeline.stop_ = stop.get_token();
    host.cancel_   = &stop;
    Check(
        host.UploadGcode(model.View(), profile, pipeline).code_ == ErrorCode::CANCELLED &&
            host.uploads_ == 0,
        "uploaded after cancellation during probe");
    host.cancel_ = nullptr;
    host.fail_   = true;
    Check(
        host.UploadGcode(model.View(), profile).code_ == ErrorCode::IO_ERROR && host.uploads_ == 1,
        "failed delivery was retried or unreported");
    host.fail_ = false;
    Check(
        host.UploadGcode(model.View(), profile).code_ == ErrorCode::NONE && host.uploads_ == 2 &&
            host.bytes_ == output.str(),
        "host received different commands");
}

/**
 * @brief Exercises both server protocols with bound, memory-only transport operations.
 */
void TestHttpHosts() {
    auto profile       = Setup();
    profile.device_id_ = "A";
    const auto mesh    = Box(10, 10, 2);
    for (const auto protocol : {PrintProtocol::OCTOPRINT, PrintProtocol::MOONRAKER}) {
        const bool octo  = protocol == PrintProtocol::OCTOPRINT;
        unsigned   calls = 0, status = 201;
        bool       matched  = false;
        const auto identify = [&](std::string_view path, StopToken) {
            ++calls;
            matched = path == (octo ? "/api/version" : "/server/info");
            return PhysicalPrinter{"test-machine", "A", 0.5, true};
        };
        const auto post = [&](const PhysicalPrinter& unit, const PrintUpload& upload, StopToken) {
            ++calls;
            const auto& fields = upload.fields_;
            matched &= unit.device_id_ == "A" && upload.filename_ == "test.gcode" &&
                       upload.path_ == (octo ? "/api/files/local" : "/server/files/upload") &&
                       upload.file_field_ == "file" && upload.bytes_.starts_with("; XOS") &&
                       upload.bytes_.ends_with("M140 S0\n") && fields[0].first == "print" &&
                       fields[0].second == "false" &&
                       fields[1].first == (octo ? "select" : "root") &&
                       fields[1].second == (octo ? "false" : "gcodes");
            return status;
        };
        HttpPrintHost host(protocol, "test.gcode", identify, post);
        HttpPrintHost unknown(static_cast<PrintProtocol>(42), "test.gcode", identify, post);
        Check(
            unknown.UploadGcode(mesh.View(), profile).code_ == ErrorCode::UNSUPPORTED && calls == 0,
            "unknown protocol reached the host");
        Check(
            host.UploadGcode(mesh.View(), profile).code_ == ErrorCode::NONE && matched &&
                calls == 2,
            "print service received the wrong upload parameters");
        status = 409;
        Check(
            host.UploadGcode(mesh.View(), profile).code_ == ErrorCode::IO_ERROR && calls == 4,
            "upload conflict was accepted or retried");
        HttpPrintHost invalid(protocol, "../other.gcode", identify, post);
        Check(
            invalid.UploadGcode(mesh.View(), profile).code_ == ErrorCode::INVALID_OPTIONS &&
                calls == 4,
            "invalid filename reached the host");
        status = 200;
        Check(
            host.UploadGcode(mesh.View(), profile).code_ == ErrorCode::IO_ERROR && calls == 6,
            "a generic OK reply was mistaken for file creation");
    }
}

/**
 * @brief Checks continuous interior rows, unchanged skins, and the complete hole clearance.
 */
void TestContinuousFill() {
    Pipeline job;
    auto&    options            = job.options_;
    options.continuous_infill_  = true;
    options.sparse_line_width_  = 0.675;
    options.nearest_wall_start_ = true;
    options.infill_density_     = 0.2;
    const auto cube             = Box(20, 20, 4);
    const auto layers           = std::get<std::vector<Layer>>(Slice(cube.View(), job));
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const auto& paths = layers[i].paths_;
        const bool  skin  = i < 3 || i + 3 >= layers.size();
        const auto  count = std::count_if(paths.begin(), paths.end(), [](const Toolpath& path) {
            return path.role_ == PathRole::SPARSE_FILL;
        });
        Check(
            skin ? count == 0
                 : count == 1 && paths.back().points_.size() >= 8 && paths.back().width_ == 0.675,
            "continuous fill disrupted an interior or skin layer");
    }
    const auto  ring    = Tube(96, 5, 4.0);
    const auto  annulus = std::get<std::vector<Layer>>(Slice(ring.View(), job));
    std::size_t strokes = 0;
    for (const auto& layer : annulus) {
        for (const auto& path : layer.paths_) {
            if (path.role_ != PathRole::SPARSE_FILL) {
                continue;
            }
            for (std::size_t i = 1; i < path.points_.size(); ++i) {
                const double d = Detail::PointDistanceSquared(
                    glm::dvec2(13.0), path.points_[i - 1], path.points_[i]);
                Check(d > 5.1 * 5.1, "continuous core crossed a hole");
                ++strokes;
            }
        }
    }
    Check(strokes > 0, "hole test had no sparse infill");
}

}

}

/**
 * @brief Runs offline machine profile, connector and extrusion regressions.
 * @return Zero on success.
 */
int main() {
    using namespace XOS::PrinterSlicer::Tests;
    try {
        TestProfiles();
        TestHost();
        TestHttpHosts();
        TestContinuousFill();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
