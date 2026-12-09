/**
 * @file
 * @brief Writes identical geometric fixtures and our measured output for external slicer
 * comparisons.
 */

#include "fixtures.h"
#include "components/printer-slicer/gcode.h"

#include <bit>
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
 * @brief Writes one number as little-endian bytes in a binary STL.
 * @param output Destination stream.
 * @param value Bits of an unsigned integer or IEEE 754 float.
 */
void WriteWord(std::ostream& output, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        output.put(static_cast<char>((value >> shift) & 0xffu));
    }
}

/**
 * @brief Writes the shared input in the STL format accepted by external slicers.
 * @param file Destination for the fixture.
 * @param model Fixture already quantized to STL precision.
 * @return True when the file was fully written.
 */
bool WriteStl(const std::filesystem::path& file, const Fixture& model) {
    std::ofstream                  output(file, std::ios::binary);
    constexpr std::array<char, 80> kHeader{
        'P', 'r', 'i', 'n', 't', 'e', 'r', ' ', 'S', 'l', 'i', 'c', 'e', 'r'};
    output.write(kHeader.data(), kHeader.size());
    WriteWord(output, static_cast<std::uint32_t>(model.triangles_.size()));
    for (const auto& face : model.triangles_) {
        const auto a      = model.vertices_[face[0]];
        const auto b      = model.vertices_[face[1]];
        const auto c      = model.vertices_[face[2]];
        const auto normal = glm::normalize(glm::cross(b - a, c - a));
        for (const auto point : {normal, a, b, c}) {
            for (const double coordinate : {point.x, point.y, point.z}) {
                WriteWord(output, std::bit_cast<std::uint32_t>(static_cast<float>(coordinate)));
            }
        }
        output.put(0).put(0);
    }
    output.close();
    return static_cast<bool>(output);
}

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
 * @return True when a usable G-code result and metrics were written.
 */
bool RunCase(
    const std::filesystem::path& directory,
    std::string_view             name,
    Fixture&&                    model,
    bool                         supports) {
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
    pipeline.options_.generate_supports_ = supports;
    GcodeOptions printer;
    printer.build_size_ = {200, 200, 200};
    const auto start    = std::chrono::steady_clock::now();
    auto       result   = Slice(model.View(), pipeline);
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

    double      modelVolume   = 0.0;
    double      supportVolume = 0.0;
    double      bridgeVolume  = 0.0;
    std::size_t modelLayers   = 0;
    std::size_t unresolved    = 0;
    std::size_t paths         = 0;
    for (const auto& layer : layers) {
        const double height   = layer.top_z_ - layer.bottom_z_;
        bool         hasModel = false;
        unresolved += layer.has_unresolved_walls_;
        paths += layer.paths_.size();
        for (const auto& path : layer.paths_) {
            double volume = 0.0;
            for (std::size_t i = 0; i < path.SegmentCount(); ++i) {
                const double length =
                    glm::length(path.points_[(i + 1) % path.points_.size()] - path.points_[i]);
                if (length >= 1e-5) {
                    volume += length * height *
                              (path.SegmentWidth(i) - height * (1.0 - std::numbers::pi / 4.0));
                }
            }
            if (path.role_ == PathRole::SUPPORT || path.role_ == PathRole::SUPPORT_INTERFACE) {
                supportVolume += volume;
            } else {
                modelVolume += volume;
                hasModel |= volume > 0.0;
                if (path.role_ == PathRole::BRIDGE) {
                    bridgeVolume += volume * printer.bridge_flow_;
                }
            }
        }
        modelLayers += hasModel;
    }
    const auto size = high - low;
    std::cout << std::setprecision(12) << "{\"case\":\"" << name
              << "\",\"facets\":" << model.triangles_.size() << ",\"height_mm\":" << size.z
              << ",\"layers\":" << layers.size() << ",\"model_layers\":" << modelLayers
              << ",\"unresolved\":" << unresolved << ",\"paths\":" << paths
              << ",\"model_mm3\":" << modelVolume << ",\"support_mm3\":" << supportVolume
              << ",\"bridge_mm3\":" << bridgeVolume << ",\"slice_export_ms\":"
              << std::chrono::duration<double, std::milli>(end - start).count()
              << ",\"support_enabled\":" << (supports ? "true" : "false") << "}\n";
    return true;
}

}

}

/**
 * @brief Exports a repeatable set of model files with candidate G-code and metrics.
 * @param argc Argument count.
 * @param argv Output directory.
 * @return Process status.
 */
int main(int argc, char** argv) {
    using namespace XOS::PrinterSlicer::Tests;
    if (argc != 2 || !std::filesystem::is_directory(argv[1])) {
        std::cerr << "Usage: printer_slicer_comparison EMPTY_OUTPUT_DIRECTORY\n";
        return EXIT_FAILURE;
    }
    const std::filesystem::path directory(argv[1]);
    const bool                  success = RunCase(directory, "box", Box(20.0, 12.0, 2.0), false) &&
                         RunCase(directory, "tube", Tube(96, 5, 5.0), false) &&
                         RunCase(directory, "thin-ring", ThinAnnulus(), false) &&
                         RunCase(directory, "bridge", Overhang(true), false) &&
                         RunCase(directory, "cantilever", Overhang(false), true) &&
                         RunCase(directory, "dense-tube", Tube(512, 64, 30.0), false) &&
                         RunCase(directory, "mixed-thin-islands", MixedThinIslands(false), false);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
