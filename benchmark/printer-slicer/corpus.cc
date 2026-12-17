/**
 * @file
 * @brief Generates a reproducible block of identical in-memory and binary STL test cases.
 */

#include "write-stl.h"
#include "components/printer-slicer/gcode.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace XOS::PrinterSlicer::Tests {

namespace {

/**
 * @brief Stable family order in the external corpus.
 */
constexpr std::array<std::string_view, 10> kFamilies{
    "box",
    "bore",
    "wall",
    "channel",
    "islands",
    "slope",
    "bridge",
    "cantilever",
    "tee",
    "taper"};

/**
 * @brief Number of independent parameter pairs per family.
 */
constexpr unsigned kGrid = 10000;

/**
 * @brief Converts an extruded XY profile into a vertical XZ cross-section.
 * @param mesh Prism with outward face winding.
 * @return Solid resting on its lowest profile edge.
 */
Fixture Upright(Fixture mesh) {
    for (auto& point : mesh.vertices_) {
        std::swap(point.y, point.z);
    }
    for (auto& face : mesh.triangles_) {
        std::swap(face[1], face[2]);
    }
    return mesh;
}

/**
 * @brief Builds a welded, closed mesh with a unique pair of extents within its family.
 * @param id Stable case index in [0, 100000).
 * @return Indexed triangles before binary32 rounding.
 */
Fixture Generate(unsigned id) {
    using Point                          = glm::dvec2;
    using Face                           = std::array<std::uint32_t, 3>;
    const unsigned                family = id / kGrid;
    const unsigned                i      = id / 100 % 100;
    const unsigned                j      = id % 100;
    const double                  w      = 8.0 + 0.08 * i;
    const double                  d      = 4.0 + 0.06 * j;
    const double                  h      = 2.4 + 0.2 * ((37 * i + 17 * j) % 14);
    const double                  a      = 1.6 + 0.08 * ((13 * i + 7 * j) % 20);
    const double                  b      = h - (0.6 + 0.2 * ((5 * i + j) % 4));
    constexpr std::array<Face, 2> kQuad{
        {{0, 1, 2}, {0, 2, 3}}
    };
    constexpr std::array<Face, 6> kUCap{
        {{0, 1, 2}, {0, 2, 7}, {2, 3, 7}, {3, 6, 7}, {3, 4, 5}, {3, 5, 6}}
    };
    switch (family) {
    case 0: return Box(w, d, h);
    case 1: {
        const unsigned sides = 12 + 4 * ((i + 3 * j) % 6);
        auto           mesh  = Tube(sides, 1, h);
        const double   bore  = 0.32 + 0.01 * ((11 * i + j) % 49);
        for (std::size_t n = 0; n < mesh.vertices_.size(); ++n) {
            auto&        p     = mesh.vertices_[n];
            const double scale = n % (2 * sides) < sides ? 1.0 / 12.0 : bore / 5.0;
            p.x                = 0.5 * w * (1.0 + (p.x - 13.0) * scale);
            p.y                = 0.5 * d * (1.0 + (p.y - 13.0) * scale);
        }
        return mesh;
    }
    case 2: return Box(w, 0.20 + j * 0.01, h);
    case 3:
    case 6: {
        /*
         * Break rotational symmetry with the upright bridge when depth equals height.
         */
        const double               left  = family == 3 && std::abs(d - h) < 1e-9 ? a + 0.13 : a;
        const double               top   = family == 3 ? d : h;
        const double               notch = family == 3 ? d * b / h : b;
        const std::array<Point, 8> shape{
            {{0, 0},
             {left, 0},
             {left, notch},
             {w - a, notch},
             {w - a, 0},
             {w, 0},
             {w, top},
             {0, top}}
        };
        auto mesh = Prism(shape, kUCap, family == 3 ? h : d);
        return family == 3 ? std::move(mesh) : Upright(std::move(mesh));
    }
    case 4: {
        auto mesh  = Box(a, d, h);
        auto other = Box(a, 0.65 * d, b);
        for (auto& p : other.vertices_) {
            p.x += w - a;
            p.y += 0.175 * d;
        }
        Join(mesh, other);
        return mesh;
    }
    case 5: {
        const double               shoulder = w - h * (0.25 + 0.015 * j);
        const std::array<Point, 4> shape{
            {{0, 0}, {std::max(1.2, shoulder), 0}, {w, h}, {0, h}}
        };
        return Upright(Prism(shape, kQuad, d));
    }
    case 7: {
        const std::array<Point, 6> shape{
            {{0, 0}, {a, 0}, {a, b}, {w, b}, {w, h}, {0, h}}
        };
        constexpr std::array<Face, 4> kCap{
            {{0, 1, 2}, {0, 2, 5}, {2, 3, 4}, {2, 4, 5}}
        };
        return Upright(Prism(shape, kCap, d));
    }
    case 8: {
        const double               left  = 0.5 * (w - a);
        const double               right = left + a;
        const std::array<Point, 8> shape{
            {{left, 0}, {right, 0}, {right, b}, {w, b}, {w, h}, {0, h}, {0, b}, {left, b}}
        };
        constexpr std::array<Face, 6> kCap{
            {{0, 1, 2}, {0, 2, 7}, {2, 3, 4}, {2, 4, 5}, {2, 5, 7}, {5, 6, 7}}
        };
        return Upright(Prism(shape, kCap, d));
    }
    default: {
        const double               tip = 0.12 + 0.01 * ((i + 13 * j) % 90);
        const std::array<Point, 4> shape{
            {{0, 0}, {w, 0}, {w, tip}, {0, d}}
        };
        return Prism(shape, kQuad, h);
    }
    }
}

/**
 * @brief Writes a metadata line, the input STL and the exact successful G-code bytes.
 * @param id Zero-based case number.
 * @param supports Enable automatic supports for the primary run.
 * @param output Binary stream consumed by the archive builder.
 */
void Emit(unsigned id, bool supports, std::ostream& output) {
    auto mesh = Generate(id);
    for (auto& p : mesh.vertices_) {
        p = glm::dvec3(glm::vec3(p));
    }
    Pipeline pipeline;
    pipeline.options_.workers_ = 1;
    if (supports) {
        pipeline.UseAutomaticSupports();
    } else {
        pipeline.SetSupportsEnabled(false);
    }
    auto               result = Slice(mesh.View(), pipeline);
    SliceError         status;
    std::ostringstream code;
    std::size_t        count      = 0;
    std::size_t        unresolved = 0;
    std::size_t        contacts   = 0;
    double             support    = 0;
    double             seconds    = 0;
    std::string_view   stage      = "slice";
    if (auto* failure = std::get_if<SliceError>(&result)) {
        status = *failure;
    } else {
        const auto& layers = std::get<std::vector<Layer>>(result);
        count              = layers.size();
        for (const auto& layer : layers) {
            unresolved += layer.has_unresolved_walls_;
            contacts += layer.support_contacts_.size();
        }
        stage  = "gcode";
        status = WriteGcode(code, layers);
        if (!status) {
            stage             = "metrics";
            const auto volume = MeasureSupportMaterial(layers);
            const auto time   = EstimatePrintTime(layers);
            if (auto* error = std::get_if<SliceError>(&volume)) {
                status = *error;
            } else if (auto* error = std::get_if<SliceError>(&time)) {
                status = *error;
            } else {
                support = std::get<SupportMaterial>(volume).volume_mm3_;
                seconds = std::get<double>(time);
                stage   = "ok";
            }
        }
    }
    const auto bytes = status ? std::string{} : std::move(code).str();
    output << std::setprecision(12) << id << '\t' << kFamilies[id / kGrid] << '\t' << stage << '\t'
           << static_cast<int>(status.code_) << '\t' << status.message_ << '\t';
    if (status.index_ != std::numeric_limits<std::size_t>::max()) {
        output << status.index_;
    }
    output << '\t' << count << '\t' << unresolved << '\t' << contacts << '\t';
    if (!status) {
        output << support << '\t' << seconds;
    } else {
        output << '\t';
    }
    output << '\t' << bytes.size() << '\n';
    WriteStl(output, mesh);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

/**
 * @brief Parses a whole unsigned decimal argument.
 * @param value Command-line text.
 * @param number Parsed destination.
 * @return True for a valid integer without a suffix.
 */
bool Parse(std::string_view value, unsigned& number) {
    const auto end    = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end;
}
}
}

/**
 * @brief Streams a validated half-open range to the corpus packager.
 * @param argc Argument count including program name.
 * @param argv First case, exclusive upper bound and optional diagnostic support switch.
 * @return Failure for invalid bounds or an interrupted stream.
 */
int main(int argc, char** argv) {
    using namespace XOS::PrinterSlicer::Tests;
    unsigned   begin   = 0;
    unsigned   end     = 0;
    const bool disable = argc == 4 && std::string_view(argv[3]) == "--no-supports";
    if ((argc != 3 && !disable) || !Parse(argv[1], begin) || !Parse(argv[2], end) || begin >= end ||
        end > kGrid * kFamilies.size()) {
        std::cerr << "Usage: printer_slicer_corpus BEGIN END [--no-supports] (0 <= BEGIN < END <= "
                     "100000)\n";
        return EXIT_FAILURE;
    }
#ifdef _WIN32
    if (_setmode(_fileno(stdout), _O_BINARY) == -1) {
        return EXIT_FAILURE;
    }
#endif
    std::ios::sync_with_stdio(false);
    for (auto id = begin; id < end && std::cout; ++id) {
        Emit(id, !disable, std::cout);
    }
    return std::cout.flush() ? EXIT_SUCCESS : EXIT_FAILURE;
}
