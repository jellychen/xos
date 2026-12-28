/**
 * @file solid-backend-compare.cc
 * @brief Checks record and exact exchanges against the native SolidCraft adapter.
 */

#include "solid/historical/body-history.h"
#include "solid/held/held-kernel.h"
#include "solid/io/backend.h"
#include "solid/io/geometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace {

using namespace XOS::TS::Solid;

/**
 * @brief Requires a property in optimized and sanitized builds.
 * @param ok Property to test.
 * @param message Failure diagnostic.
 */
void Require(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Displays support for all 38 names in the stable upstream inventory.
 */
void Operations() {
    constexpr std::string_view kNames[] = {
        "box",          "cylinder",       "sphere",       "torus",        "wedge",    "extrude",
        "revolve",      "boolean",        "fillet",       "chamfer",      "shell",    "thicken",
        "offset_faces", "transform_face", "draft",        "split",        "sweep",    "loft",
        "exchange",     "points",         "query",        "planar",       "hatch",    "projection",
        "affine",       "curves",         "developables", "threads",      "dxf",      "sections",
        "tessellate",   "runtime",        "profiles",     "control_nets", "assemble", "datum",
        "measure",      "mesh_fit"};
    std::cout << Backend::Version() << '\n' << Backend::TakesExact() << '\n';
    for (const auto name : kNames) {
        const auto support = Backend::Supports(name);
        std::cout << name << ' '
                  << (support == BackendSupport::YES  ? "yes"
                      : support == BackendSupport::NO ? "no"
                                                      : "some")
                  << '\n';
    }
    Require(Backend::Supports("invalid") == BackendSupport::NO, "unknown operation");
}

/**
 * @brief Prints every vertex at exact eighth-unit resolution in coordinate order.
 * @param shell Reassembled checked box.
 */
void Signature(const Boundary& shell) {
    auto points = shell.vertices_;
    std::ranges::sort(points, {}, [](const auto& p) { return std::tuple{p.x, p.y, p.z}; });
    std::cout << points.size() << ' ' << shell.edges_.size() << ' ' << shell.faces_.size();
    for (const auto& point : points) {
        for (int axis = 0; axis < 3; ++axis) {
            const auto value = point[axis] * 8.;
            Require(value == std::round(value), "off grid");
            std::cout << ' ' << std::llround(value);
        }
    }
}

/**
 * @brief Exercises paired local and Rust fixture operations with exact binary dimensions.
 */
void Boxes() {
    for (int i = 0; i < 256; ++i) {
        const glm::dvec3 origin{i % 7 - 3., i % 13 - 6., i % 11 - 5.};
        const glm::dvec3 size{(i % 17 + 1) / 8., (i % 19 + 3) / 4., (i % 23 + 5) / 2.};
        const auto       original = HeldKernel::Hold(Box(size, origin));
        Require(original.has_value(), "source");
        auto       record   = original->Export();
        const auto retained = Backend::Import(record);
        Require(retained.has_value(), "record import");
        const auto saved = Backend::Export(*retained);
        auto       exact = Backend::ExportExact(*retained);
        Require(
            saved && !saved->history_ && exact && !exact->history_ &&
                saved->geometry_.shell_.vertices_ == record.shell_.vertices_ &&
                saved->geometry_.vertex_tolerances_ == record.vertex_tolerances_,
            "record export");
        const auto assembled = Backend::ImportExact(exact->geometry_);
        Require(assembled.has_value(), "exact import");
        const auto other = Backend::Export(*assembled);
        Require(
            other && other->geometry_.shell_.IsClosedManifold() &&
                other->geometry_.shell_.vertices_ == record.shell_.vertices_,
            "exact geometry");
        Signature(other->geometry_.shell_);

        /*
         * Corrupt detached copies only. A failed candidate must leave the original
         * and the successfully reassembled shape intact.
         */
        record.shell_.vertices_[0].x     = std::numeric_limits<double>::quiet_NaN();
        exact->geometry_.loops_[0].face_ = std::numeric_limits<std::uint32_t>::max();
        std::cout << ' ' << !Backend::Import(record) << ' '
                  << !Backend::ImportExact(exact->geometry_) << '\n';
        Require(
            std::get<HeldBody>(*retained).Native().Check().status_ == CheckStatus::SUCCESS,
            "source modified");
    }
}

/**
 * @brief Requires shared split provenance only on the snapshot that owns it.
 */
void History() {
    const auto      box = Box(glm::dvec3(10.));
    const PlaneForm cut{
        {3., 0., 0.},
        {0., 1., 0.},
        {0., 0., 1.}
    };
    constexpr std::array<std::size_t, 6> kFaces{0, 1, 2, 3, 4, 5};
    BodyHistory                          timeline;
    Require(timeline.Commit(box), "initial body");
    const auto split = timeline.CommitSplit(kFaces, cut, true);
    const auto held  = HeldKernel::Hold(timeline.Current());
    Require(split && held, "split result");
    const auto saved = Backend::Export(*held, split);
    const auto exact = Backend::ExportExact(*held, split);
    Require(saved && saved->history_ == split && exact && exact->history_ == split, "ancestry");
    const auto previous = HeldKernel::Hold(box);
    Require(
        previous && !Backend::Export(*previous, split) && !Backend::ExportExact(*previous, split),
        "foreign history");
}

/**
 * @brief Checks curved local shells, invalid records and unsupported mesh export.
 */
void AdditionalCases() {
    const auto cylinder = HeldKernel::Hold(Cylinder(3., 4.));
    Require(cylinder.has_value(), "cylinder");
    const auto exact = Backend::ExportExact(*cylinder);
    Require(exact && Backend::ImportExact(exact->geometry_), "cylinder exact");
    auto display = TessellateGeometry(cylinder->Native());
    Require(static_cast<bool>(display), "mesh fixture");
    const Backend::Form mesh =
        std::make_shared<const XOS::TS::Base::MeshData>(std::move(display.mesh_));
    std::cout << !Backend::Import({}) << ' ' << !Backend::Export(mesh) << ' '
              << !Backend::ExportExact(mesh) << '\n';
}

}

/**
 * @brief Replays the backend contract and local safety assertions.
 * @return Zero when all checks completed.
 */
int main() {
    try {
        Operations();
        Boxes();
        History();
        AdditionalCases();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
