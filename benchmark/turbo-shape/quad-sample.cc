/**
 * @file quad-sample.cc
 * @brief Exports exactly the same inputs and accepted TS results used by geometry comparisons.
 */

#include "quad-large.h"

#include <soup/io/io.h>
#include <tris/quad.h>

#include <charconv>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test::QuadCases;

/**
 * @brief Writes position-only OBJ with enough digits to recover all binary32 coordinates.
 * @param file Separate output below the caller's temporary directory.
 * @param points Positions in unchanged input units.
 * @param indices Indexed polygon corners.
 * @param count Fixed number of corners per polygon.
 */
void Write(
    const std::filesystem::path& file,
    std::span<const glm::vec3>   points,
    std::span<const uint32_t>    indices,
    size_t                       count) {
    std::ofstream stream;
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream.open(file);
    stream << std::setprecision(std::numeric_limits<float>::max_digits10);
    for (const auto& v : points) {
        stream << "v " << v.x << ' ' << v.y << ' ' << v.z << '\n';
    }
    for (size_t i = 0; i < indices.size(); i += count) {
        stream << 'f';
        for (size_t j = 0; j < count; ++j) {
            stream << ' ' << indices[i + j] + 1;
        }
        stream << '\n';
    }
    stream.close();
}

/**
 * @brief Rejects negative, overflowing and partially parsed numbers.
 * @tparam Number Unsigned integer or floating-point option.
 * @param text Entire command-line field.
 * @return Parsed value.
 */
template <typename Number>
Number Parse(std::string_view text) {
    Number     value{};
    const auto end    = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || !(value >= 0)) {
        throw std::invalid_argument("Invalid numeric argument");
    }
    return value;
}

/**
 * @brief Replays the small and pressure generators, or a user-supplied file.
 * @param argv Kind, seed or filename, id, budget, output directory and optional scan tolerance.
 * @param simplify Whether to cancel direction defects before extracting a general grid.
 * @return Zero for an exported candidate, one for a rejected conversion.
 */
int Run(char** argv, bool simplify) {
    const std::string_view      kind = argv[1], mode = argv[4];
    const auto                  id     = Parse<unsigned>(argv[3]);
    const std::filesystem::path folder = argv[5];
    std::shared_ptr<Tris>       input;
    size_t                      budget    = 0;
    bool                        automatic = mode == "auto";
    if (kind == "file") {
        auto soup = SoupIO::LoadFile(argv[2]);
        if (!soup || !soup->Check()) {
            throw std::runtime_error("Unreadable input");
        }
        input = Tris::MakeFromSoup(soup.get());
    } else {
        Geometry geometry(id, Parse<unsigned>(argv[2]));
        if (kind == "generated") {
            input  = geometry.Build();
            budget = geometry.Budget();
        } else if (kind == "large") {
            int chi = 0;
            input   = Generate(geometry, chi);
            budget  = id % kFamilies.size() == 3 ? 1800 : geometry.triangles_.size() * 3 / 4;
            if (mode == "fixture") {
                automatic = (id / kFamilies.size()) % 2 == 0;
            }
        } else {
            throw std::invalid_argument("Unknown generator");
        }
    }
    if (!input || !input->IsManifold(true)) {
        throw std::runtime_error("Not a closed triangle surface");
    }
    Write(folder / "input.obj", input->Vertices(), input->Indices(), 3);
    QuadOptions options;
    options.simplify_singularities_ = simplify;
    if (!automatic) {
        options.max_faces_ = mode == "fixture" ? budget : Parse<size_t>(mode);
    }
    if (std::string_view(argv[6]) != "default") {
        options.preserve_sharp_ = false;
        options.max_deviation_  = Parse<double>(argv[6]);
    }
    TrisQuad     converter(input);
    const auto   start   = std::chrono::steady_clock::now();
    const bool   success = converter.Convert(options);
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const auto& r = converter.Report();
    std::printf(
        "triangles=%zu budget=%zu automatic=%d status=%d ms=%.6f\n",
        input->IndicesCount() / 3,
        automatic ? r.faces_ : *options.max_faces_,
        int(automatic),
        int(r.status_),
        ms);
    if (!success) {
        return 1;
    }
    const auto mesh = converter.GetSoup();
    if (!mesh || !mesh->Check() || mesh->FacesIndices().Count() != 4 * mesh->FacesCount() ||
        mesh->FacesCount() > r.face_limit_) {
        throw std::runtime_error("Inconsistent quadrilateral output");
    }
    Write(folder / "ts.obj", mesh->Vertices().View(), mesh->FacesIndices().View(), 4);
    return 0;
}
}

/**
 * @brief Generates a case without linking a reference implementation.
 * @param argc Number of arguments.
 * @param argv Kind, input, id, budget, scratch directory and tolerance.
 * @return Nonzero for invalid input, rejection or failed export.
 */
int main(int argc, char** argv) {
    if (argc != 7 && (argc != 8 || std::string_view(argv[7]) != "simplify")) {
        return 2;
    }
    try {
        return Run(argv, argc == 8);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 2;
    }
}
