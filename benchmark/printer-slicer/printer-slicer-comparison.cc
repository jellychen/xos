/**
 * @file
 * @brief Writes identical geometric fixtures and our measured output for external slicer
 * comparisons.
 */

#include "write-stl.h"
#include "components/printer-slicer/gcode.h"
#include "components/printer-slicer/geometry/extrusion-segments.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Tests {

namespace {

/**
 * @brief Creates either a two-sided bridge or an isolated cantilever.
 * @param bridge True to place columns at both ends of the overhang.
 * @return Closed mesh with outward triangle winding.
 */
Fixture Overhang(bool bridge) {
    constexpr std::array<glm::dvec2, 8> kBridge{
        {{0, 0}, {3, 0}, {3, 3}, {9, 3}, {9, 0}, {12, 0}, {12, 5}, {0, 5}}
    };
    constexpr std::array<std::array<std::uint32_t, 3>, 6> kBridgeCap{
        {{0, 1, 2}, {0, 2, 7}, {2, 3, 7}, {3, 6, 7}, {3, 4, 5}, {3, 5, 6}}
    };
    constexpr std::array<glm::dvec2, 6> kCantilever{
        {{0, 0}, {3, 0}, {3, 4}, {14, 4}, {14, 6}, {0, 6}}
    };
    constexpr std::array<std::array<std::uint32_t, 3>, 4> kCantileverCap{
        {{0, 1, 2}, {0, 2, 5}, {2, 3, 4}, {2, 4, 5}}
    };
    auto model =
        bridge ? Prism(kBridge, kBridgeCap, 10.0) : Prism(kCantilever, kCantileverCap, 10.0);
    for (auto& point : model.vertices_) {
        std::swap(point.y, point.z);
    }
    for (auto& face : model.triangles_) {
        std::swap(face[1], face[2]);
    }
    return model;
}

/**
 * @brief Measures and emits one fixture using the common machine and process settings.
 * @param directory Destination for retained model and G-code files.
 * @param name Stable fixture stem.
 * @param model Model owned by the caller until measurement completes.
 * @param supports Whether to generate support material.
 * @param pattern Support geometry used on support-enabled fixtures.
 * @param process Optional geometric settings of the comparison.
 * @param printer Machine settings for the standard comparison bed.
 * @return True when a usable G-code result and metrics were written.
 */
bool RunCase(
    const std::filesystem::path& directory,
    std::string_view             name,
    Fixture&&                    model,
    bool                         supports,
    SupportPattern               pattern = SupportPattern::LINES,
    const SliceOptions&          process = {},
    GcodeOptions                 printer = {}) {
    auto low  = model.vertices_.front();
    auto high = low;
    for (auto& point : model.vertices_) {
        // Use the exact coordinates the comparator obtains from the binary STL.
        point = glm::dvec3(glm::vec3(point));
        low   = glm::min(low, point);
        high  = glm::max(high, point);
    }

    const auto stem = std::string(name);
    if (!WriteStl(directory / (stem + ".stl"), model)) {
        std::cerr << "Unable to export input for " << name << '\n';
        return false;
    }
    Pipeline pipeline;
    pipeline.options_                    = process;
    pipeline.options_.generate_supports_ = supports;
    pipeline.options_.support_pattern_   = pattern;
    if (printer.bed_shape_ == BedShape::RECTANGULAR) {
        printer.build_size_ = {200, 200, 200};
    }
    const auto start  = std::chrono::steady_clock::now();
    auto       result = Slice(model.View(), pipeline);
    if (const auto* error = std::get_if<SliceError>(&result)) {
        std::cerr << name << ": " << error->message_ << '\n';
        return false;
    }
    const auto&   layers = std::get<std::vector<Layer>>(result);
    std::ofstream output(directory / (stem + ".gcode"), std::ios::binary);
    const auto    status = WriteGcode(output, layers, printer);
    output.close();
    const auto end = std::chrono::steady_clock::now();
    if (!output || status.code_ != ErrorCode::NONE) {
        std::cerr << name << ": " << status.message_ << '\n';
        return false;
    }

    const auto estimated = EstimatePrintTime(layers, printer);
    if (const auto* error = std::get_if<SliceError>(&estimated)) {
        std::cerr << name << ": " << error->message_ << '\n';
        return false;
    }
    double     modelVolume = 0.0;
    const auto support     = MeasureSupportMaterial(layers, printer.filament_diameter_);
    if (const auto* error = std::get_if<SliceError>(&support)) {
        std::cerr << name << ": " << error->message_ << '\n';
        return false;
    }
    double      bridgeVolume = 0.0;
    std::size_t modelLayers  = 0;
    std::size_t unresolved   = 0;
    std::size_t paths        = 0;
    std::size_t contacts     = 0;
    for (const auto& layer : layers) {
        const double height   = layer.top_z_ - layer.bottom_z_;
        bool         hasModel = false;
        unresolved += layer.has_unresolved_walls_;
        paths += layer.paths_.size();
        contacts += layer.support_contacts_.size();
        for (const auto& path : layer.paths_) {
            if (IsSupport(path.role_)) {
                continue;
            }
            double volume = 0.0;
            Detail::VisitExtrusionSegments(
                path, false, [&](auto, auto, double length, double width) {
                    volume += length * Detail::BeadArea(height, width);
                    return true;
                });
            switch (path.role_) {
            case PathRole::BRIDGE:      volume *= printer.bridge_flow_; break;
            case PathRole::TOP_SURFACE: volume *= printer.top_flow_; break;
            case PathRole::IRONING:     volume *= printer.ironing_flow_; break;
            default:                    break;
            }
            modelVolume += volume;
            hasModel |= volume > 0.0;
            if (path.role_ == PathRole::BRIDGE) {
                bridgeVolume += volume;
            }
        }
        modelLayers += hasModel;
    }
    const auto size = high - low;
    std::cout << std::setprecision(12) << "{\"case\":\"" << name
              << "\",\"facets\":" << model.triangles_.size() << ",\"height_mm\":" << size.z
              << ",\"layers\":" << layers.size() << ",\"model_layers\":" << modelLayers
              << ",\"unresolved\":" << unresolved << ",\"paths\":" << paths
              << ",\"motion_estimate_s\":" << std::get<double>(estimated)
              << ",\"model_mm3\":" << modelVolume
              << ",\"support_mm3\":" << std::get<SupportMaterial>(support).volume_mm3_
              << ",\"bridge_mm3\":" << bridgeVolume << ",\"slice_export_ms\":"
              << std::chrono::duration<double, std::milli>(end - start).count()
              << ",\"support_enabled\":" << (supports ? "true" : "false")
              << ",\"automatic_supports\":" << (pattern == SupportPattern::AUTO ? "true" : "false")
              << ",\"support_contacts\":" << contacts << "}\n";
    return true;
}

}

}

/**
 * @brief Exports a repeatable set of model files with candidate G-code and metrics.
 * @param argc Argument count.
 * @param argv Output directory and optional automatic support selector.
 * @return Process status.
 */
int main(int argc, char** argv) {
    using namespace XOS::PrinterSlicer::Tests;
    const bool automatic = argc == 3 && std::string_view(argv[2]) == "--automatic-supports";
    const bool cube      = argc == 3 && std::string_view(argv[2]) == "--calibration-cube";
    if ((argc != 2 && !automatic && !cube) || !std::filesystem::is_directory(argv[1])) {
        std::cerr << "Usage: printer_slicer_comparison EMPTY_OUTPUT_DIRECTORY "
                     "[--automatic-supports | --calibration-cube]\n";
        return EXIT_FAILURE;
    }
    using XOS::PrinterSlicer::SupportPattern;
    const auto supportPattern = automatic ? SupportPattern::AUTO : SupportPattern::LINES;
    const std::filesystem::path directory(argv[1]);
    if (cube) {
        /*
         * The archived Simplify3D cube uses a center-origin circular bed and
         * 150 percent sparse width. No unit or spool identity was recorded.
         */
        XOS::PrinterSlicer::PrinterProfile profile;
        profile.machine_.model_                 = "SeeMeCNC Orion";
        profile.machine_.nozzle_diameter_mm_    = 0.5;
        profile.filament_.material_             = "ABS";
        profile.filament_.nozzle_c_             = 230;
        profile.filament_.bed_c_                = 100;
        profile.process_.line_width_mm_         = 0.5;
        profile.process_.first_layer_height_mm_ = 0.225;
        auto& printer                           = profile.machine_.gcode_;
        printer.build_size_                     = {108, 108, 241};
        printer.bed_shape_                      = XOS::PrinterSlicer::BedShape::CIRCULAR;
        printer.center_origin_                  = true;
        printer.z_speed_                        = 20;
        printer.travel_speed_                   = 150;
        printer.retraction_                     = 8.4;
        printer.retract_speed_                  = 60;
        printer.minimum_layer_seconds_          = 15;
        printer.cooling_speed_floor_ratio_      = 0.2;
        XOS::PrinterSlicer::Pipeline pipeline;
        if (const auto status = pipeline.SetPrinterProfile(profile);
            status.code_ != XOS::PrinterSlicer::ErrorCode::NONE) {
            std::cerr << status.message_ << '\n';
            return EXIT_FAILURE;
        }
        auto& process               = pipeline.options_;
        process.infill_density_     = 0.2;
        process.continuous_infill_  = true;
        process.sparse_line_width_  = 0.75;
        process.nearest_wall_start_ = true;
        return RunCase(
                   directory,
                   "calibration-cube",
                   Box(20, 20, 20),
                   false,
                   SupportPattern::LINES,
                   process,
                   profile.Gcode())
                   ? EXIT_SUCCESS
                   : EXIT_FAILURE;
    }
    const bool success = RunCase(directory, "box", Box(20.0, 12.0, 2.0), false) &&
                         RunCase(directory, "tube", Tube(96, 5, 5.0), false) &&
                         RunCase(directory, "thin-ring", ThinAnnulus(), false) &&
                         RunCase(directory, "bridge", Overhang(true), false) &&
                         RunCase(directory, "cantilever", Overhang(false), true, supportPattern) &&
                         RunCase(directory, "dense-tube", Tube(512, 64, 30.0), false) &&
                         RunCase(directory, "mixed-thin-islands", MixedThinIslands(false), false);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
