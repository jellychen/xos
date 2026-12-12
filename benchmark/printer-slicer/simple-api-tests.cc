/**
 * @file
 * @brief Checks single-call export, retained settings, cancellation and automatic supports.
 */

#include "components/printer-slicer/slicer.h"
#include "fixtures.h"

#include <iostream>
#include <sstream>

namespace XOS::PrinterSlicer::Tests {

namespace {

/**
 * @brief Checks a supported target using the same model in indexed and direct form.
 * @return Zero on success, otherwise the line of the failed contract.
 */
int ExerciseSlicer() {
    if (IsCurrentSystemSupported() != SystemSupport::SUPPORTED) {
        return __LINE__;
    }

    /*
     * The triangle array contains shared positions without shared vertex indices.
     */
    const auto            cube = Box(10, 10, 2);
    std::vector<Triangle> triangles;
    for (const auto& face : cube.triangles_) {
        triangles.push_back({
            {cube.vertices_[face[0]], cube.vertices_[face[1]], cube.vertices_[face[2]]}
        });
    }
    const auto         file  = Slicer{}.Gcode(triangles);
    const auto*        bytes = std::get_if<std::string>(&file);
    std::ostringstream original;
    if (!bytes || bytes->empty() || SliceToGcode(triangles, original) || *bytes != original.str()) {
        return __LINE__;
    }

    /*
     * Retained output must not observe subsequent profile changes.
     */
    Slicer slicer;
    slicer.printer_.machine_.nozzle_diameter_mm_ = 0.5;
    slicer.printer_.filament_.nozzle_c_          = 231;
    const auto         result                    = slicer.Slice(triangles);
    const auto*        model                     = std::get_if<SlicedModel>(&result);
    std::ostringstream direct;
    if (!model || model->layers_.size() != 8 || slicer.Gcode(cube.View(), direct)) {
        return __LINE__;
    }
    slicer.printer_.filament_.nozzle_c_ = 999;
    std::ostringstream retained;
    if (model->WriteGcode(retained) || retained.str() != direct.str() ||
        retained.str().find("M109 S231") == std::string::npos ||
        !std::holds_alternative<double>(model->EstimatePrintTime())) {
        return __LINE__;
    }
    std::ostringstream invalid;
    if (slicer.Gcode(triangles, invalid).code_ != ErrorCode::INVALID_OPTIONS ||
        !invalid.str().empty() || !std::holds_alternative<SliceError>(slicer.Slice(cube.View()))) {
        return __LINE__;
    }

    /*
     * Preserve cooperative cancellation on targets without worker threads.
     */
    StopSource source;
    slicer = Slicer{.stop_ = source.get_token()};
    source.request_stop();
    if (slicer.Gcode(cube.View(), invalid).code_ != ErrorCode::CANCELLED ||
        !invalid.str().empty()) {
        return __LINE__;
    }

    /*
     * A raised ledge needs supports and exercises the support material shortcut.
     */
    constexpr std::array<glm::dvec2, 6> kLedge{
        {{0, 0}, {3, 0}, {3, 4}, {14, 4}, {14, 6}, {0, 6}}
    };
    constexpr std::array<std::array<std::uint32_t, 3>, 4> kCaps{
        {{0, 1, 2}, {0, 2, 5}, {2, 3, 4}, {2, 4, 5}}
    };
    auto ledge = Prism(kLedge, kCaps, 10.0);
    for (auto& point : ledge.vertices_) {
        std::swap(point.y, point.z);
    }
    for (auto& face : ledge.triangles_) {
        std::swap(face[1], face[2]);
    }
    for (const bool enabled : {false, true}) {
        Slicer setup{.supports_ = enabled};
        setup.printer_.machine_.gcode_.filament_diameter_ = 2.85;
        setup.printer_.filament_.diameter_mm_             = 2.85;
        const auto  job                                   = setup.Slice(ledge.View());
        const auto* sliced                                = std::get_if<SlicedModel>(&job);
        if (!sliced) {
            return __LINE__;
        }
        const auto  material = sliced->MeasureSupportMaterial();
        const auto* usage    = std::get_if<SupportMaterial>(&material);
        if (!usage || (usage->volume_mm3_ > 0) != enabled ||
            std::abs(
                usage->filament_mm_ * std::numbers::pi * 2.85 * 2.85 / 4 - usage->volume_mm3_) >
                1e-8) {
            return __LINE__;
        }
    }
    return 0;
}

}

}

/**
 * @brief Runs the public contract without connecting to a device.
 * @return Nonzero if the simple API diverged from the pipeline.
 */
int main() {
    if (const auto line = XOS::PrinterSlicer::Tests::ExerciseSlicer()) {
        std::cerr << "Simple slicer contract failed on line " << line << '\n';
        return 1;
    }
    return 0;
}
