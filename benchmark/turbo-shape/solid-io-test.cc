/**
 * @file solid-io-test.cc
 * @brief Checks exact CAD import from files and borrowed memory, including malformed inputs.
 */

#include <solid/solid.h>

#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Path = std::filesystem::path;

/**
 * @brief Requires a test invariant even in optimized builds.
 * @param valid Result of the check.
 * @param label Failure description.
 * @throws std::runtime_error If the check failed.
 */
void Require(bool valid, const char* label) {
    if (!valid) {
        throw std::runtime_error(label);
    }
}

/**
 * @brief Compares two model-space positions with a fixed tolerance.
 * @param measured Actual point.
 * @param expected Analytic position.
 * @return True if the difference is smaller than one trillionth of a unit.
 */
bool Close(glm::dvec3 measured, glm::dvec3 expected) {
    return glm::distance(measured, expected) < 1.e-12;
}

/**
 * @brief Reads standalone fixture text independently of the production reader.
 * @param path Fixture to load.
 * @return Source text.
 */
std::string Fixture(const Path& path) {
    std::ifstream file(path, std::ios::binary);
    Require(bool(file), "missing fixture");
    return {std::istreambuf_iterator<char>(file), {}};
}

/**
 * @brief Checks ownership, exact parameter ranges, homogeneous weights and U-fastest indexing.
 * @param path STEP source path.
 */
void CheckStep(const Path& path) {
    const auto geometry = LoadGeometryFile(path);
    Require(
        geometry && geometry.format_ == GeometryFormat::STEP && geometry.surfaces_.size() == 2 &&
            geometry.curves_.size() == 2,
        "STEP geometry count");
    const auto& sheet = geometry.surfaces_[0];
    Require(
        Close(*sheet.Point(2., 0.), {2., 0., 0.}) && Close(*sheet.Point(0., .5), {1., 1.5, .25}) &&
            sheet.Triangulate(.03),
        "STEP native parameter interval or order");
    const auto& weighted = geometry.surfaces_[1];
    Require(
        Close(*weighted.Point(.5, .5), {1.4, 1.8, .4}) && weighted.Split(0, .3).first,
        "STEP homogeneous net");
    Require(Close(*geometry.curves_[1].Point(4.5), {1., 0., 0.}), "STEP line");
    for (int i = 0; i <= 128; ++i) {
        Require(
            std::abs(glm::length(*geometry.curves_[0].Point(i / 128.)) - 1.) < 1.e-13,
            "STEP conic");
    }
}

/**
 * @brief Checks DXF object axes, circular bulges, closure and weighted control handling.
 * @param path DXF source path.
 */
void CheckDxf(const Path& path) {
    const auto  geometry = LoadGeometry(Fixture(path));
    const auto& curves   = geometry.curves_;
    Require(
        geometry && geometry.format_ == GeometryFormat::DXF && curves.size() == 7 &&
            geometry.surfaces_.empty(),
        "DXF geometry count");
    Require(Close(*curves[0].Point(1.), {2., 1., 3.}), "DXF line");
    Require(curves[1].IsClosed() && Close(*curves[1].Point(0.), {-3., 3., 2.}), "DXF plane");
    Require(Close(*curves[2].Point(.5), {4., 0., 0.}), "DXF arc wrap");
    Require(
        Close(*curves[3].Point(.5), {1., -1., 0.}) && Close(*curves[5].Point(1.), {}), "DXF bulge");
    for (int i = 0; i <= 128; ++i) {
        Require(std::abs(glm::length(*curves[6].Point(i / 128.)) - 1.) < 1.e-13, "DXF conic");
    }
}

/**
 * @brief Compares parameter spaces and positions independently of file identifiers.
 * @param source Exact shapes before serialization.
 * @param copy Decoded shapes to compare.
 */
void Equivalent(const Geometry& source, const Geometry& copy) {
    Require(
        copy && source.curves_.size() == copy.curves_.size() &&
            source.surfaces_.size() == copy.surfaces_.size(),
        "changed shape count");
    for (std::size_t i = 0; i < source.curves_.size(); ++i) {
        const auto& a = source.curves_[i];
        const auto& b = copy.curves_[i];
        Require(a.Space() == b.Space(), "changed spline space");
        const auto r = a.Space().Range();
        for (unsigned k = 0; k <= 32; ++k) {
            const auto t = std::lerp(r.x, r.y, k / 32.);
            Require(Close(a.Point(t).value(), b.Point(t).value()), "curve round-trip drift");
        }
    }
    for (std::size_t i = 0; i < source.surfaces_.size(); ++i) {
        const auto& a     = source.surfaces_[i];
        const auto& b     = copy.surfaces_[i];
        const auto& basis = std::get<Tensor>(*a.Form()).basis_;
        Require(std::get<Tensor>(*b.Form()).basis_ == basis, "changed tensor space");
        const auto u = basis[0].Range(), v = basis[1].Range();
        for (unsigned j = 0; j <= 8; ++j) {
            for (unsigned k = 0; k <= 8; ++k) {
                const auto x = std::lerp(u.x, u.y, k / 8.);
                const auto y = std::lerp(v.x, v.y, j / 8.);
                Require(
                    Close(a.Point(x, y).value(), b.Point(x, y).value()),
                    "surface round-trip drift");
            }
        }
    }
}

/**
 * @brief Checks CAD encoders, extension dispatch and preservation of previous contents.
 * @param step Original STEP fixture.
 * @param dxf Original DXF fixture.
 */
void RoundTrip(const Path& step, const Path& dxf) {
    const auto  a = LoadGeometryFile(step), b = LoadGeometryFile(dxf);
    std::string memory = "untouched";
    Require(
        !SaveGeometry(a, GeometryFormat::DXF, memory) && memory == "untouched",
        "lost surfaces to DXF");
    Require(SaveGeometry(a, GeometryFormat::AUTO, memory), "encode STEP");
    Equivalent(a, LoadGeometry(memory));
    Require(SaveGeometry(a, GeometryFormat::IGES, memory), "encode IGES");
    Equivalent(a, LoadGeometry(memory));
    Require(SaveGeometry(b, GeometryFormat::IGES, memory), "DXF to IGES");
    Equivalent(b, LoadGeometry(memory));
    Require(SaveGeometry(b, GeometryFormat::STEP, memory), "DXF to STEP");
    Equivalent(b, LoadGeometry(memory));
    Require(SaveGeometry(b, GeometryFormat::DXF, memory), "encode DXF");
    Equivalent(b, LoadGeometry(memory));
    Geometry forms;
    forms.surfaces_.push_back(Sphere(2., {1., 3., 4.}));
    forms.surfaces_.push_back(Surface::Axial({
        .kind_       = AxialKind::TORUS,
        .radius_     = 4.,
        .end_radius_ = 1.5,
        .origin_     = {1., 2., 3.},
        .x_          = {0., 1., 0.},
        .z_          = {1., 0., 0.}
    }));
    std::string analytic;
    Require(SaveGeometry(forms, GeometryFormat::STEP, analytic), "analytic STEP");
    const auto round = LoadGeometry(analytic);
    Require(round && round.surfaces_.size() == 2, "analytic STEP count");
    for (unsigned index = 0; index < 2; ++index) {
        const auto& source = forms.surfaces_[index];
        const auto& read   = round.surfaces_[index];
        Require(
            read.Domain().range_ == source.Domain().range_ && read.Triangulate(.025) &&
                Close(read.Point(.37, .48).value(), source.Point(.37, .48).value()),
            "analytic STEP frame");
    }
    forms.surfaces_.push_back(CylinderSide(1., 5.));
    Require(
        !SaveGeometry(forms, GeometryFormat::STEP, analytic) && LoadGeometry(analytic),
        "discarded finite bounds");
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto base =
        std::filesystem::temp_directory_path() / ("ts-solid-" + std::to_string(stamp));
    const Path stp = base.string() + ".StP", drawing = base.string() + ".dxf";
    Require(!std::filesystem::exists(stp) && !std::filesystem::exists(drawing), "output collision");
    const Path iges = base.string() + ".IgS";
    Require(!std::filesystem::exists(iges) && SaveGeometryFile(a, iges), "save IGES");
    Equivalent(a, LoadGeometryFile(iges));
    Require(std::filesystem::remove(iges), "IGES cleanup");
    Require(SaveGeometryFile(b, drawing) && SaveGeometryFile(a, stp), "save file");
    Equivalent(a, LoadGeometryFile(stp));
    Equivalent(b, LoadGeometryFile(drawing));
    Require(!SaveGeometryFile(a, drawing) && Fixture(drawing) == memory, "clobbered file");
    Require(
        !SaveGeometryFile(b, base) && !SaveGeometryFile(a, base / "absent.step"),
        "invalid filename");
    Require(SaveGeometryFile(b, stp), "atomic replacement");
    Equivalent(b, LoadGeometryFile(stp));
    Require(std::filesystem::remove(stp) && std::filesystem::remove(drawing), "cleanup");
}

/**
 * @brief Exercises independently generated weighted tensor files with varied degrees.
 */
void TensorFiles() {
    for (unsigned n = 0; n < 1024; ++n) {
        const auto              u = Basis::Uniform(1 + n % 16, 18 + n % 3).value();
        const auto              v = Basis::Uniform(1 + n / 16 % 16, 17 + n % 5).value();
        std::vector<glm::dvec4> controls;
        for (std::size_t i = 0; i < u.Count() * v.Count(); ++i) {
            const auto w = 1. + double((i + n) % 13) / 16.;
            controls.push_back(
                glm::dvec4(
                    double(i % u.Count()) * .25,
                    double(i / u.Count()) * .5,
                    std::cos(double(i + n)),
                    1.) *
                w);
        }
        Geometry original;
        original.surfaces_.push_back(Surface::Nurbs(u, v, controls));
        std::string bytes;
        Require(SaveGeometry(original, GeometryFormat::STEP, bytes), "generated STEP");
        Equivalent(original, LoadGeometry(bytes));
        Require(SaveGeometry(original, GeometryFormat::IGES, bytes), "generated IGES");
        Equivalent(original, LoadGeometry(bytes));
    }
}

/**
 * @brief Rejects a broken or unsupported record without publishing the preceding good geometry.
 * @param source Valid complete input.
 * @param before Token to replace.
 * @param after Invalid or unsupported replacement.
 */
void Reject(std::string source, std::string_view before, std::string_view after) {
    const auto pos = source.find(before);
    Require(pos != source.npos, "missing control token");
    source.replace(pos, before.size(), after);
    const auto failed = LoadGeometry(source);
    Require(!failed && failed.curves_.empty() && failed.surfaces_.empty(), "partial import");
}

/**
 * @brief Exercises all truncated input lengths and deterministic single-byte changes.
 * @param source Complete input.
 * @return Number of malformed or mutated inputs exercised.
 */
std::size_t Pressure(std::string source) {
    while (source.ends_with('\n') || source.ends_with('\r')) {
        source.pop_back();
    }
    for (std::size_t i = 0; i < source.size(); ++i) {
        const auto truncated = LoadGeometry(std::string_view(source).substr(0, i));
        Require(
            !truncated && truncated.curves_.empty() && truncated.surfaces_.empty(),
            "accepted prefix");
        const auto original  = source[i];
        source[i]            = '?';
        const auto candidate = LoadGeometry(source);
        if (!candidate) {
            Require(
                candidate.curves_.empty() && candidate.surfaces_.empty(),
                "failed input retained geometry");
        } else {
            Require(!candidate.curves_.empty() || !candidate.surfaces_.empty(), "empty success");
        }
        source[i] = original;
    }
    return source.size() * 2;
}
}

/**
 * @brief Runs dispatch, reference resolution, precision, geometry and failure checks.
 * @param argc Optional path count including the program name.
 * @param argv Optional new STEP file for independent upstream verification.
 * @return Zero for a clean regression run.
 */
int main(int argc, char** argv) {
    try {
        const auto dir  = Path(TS_SOLID_FIXTURES);
        const auto step = dir / "splines.step", dxf = dir / "paths.dxf";
        CheckStep(step);
        CheckDxf(dxf);
        RoundTrip(step, dxf);
        TensorFiles();
        if (argc == 2) {
            Require(
                !std::filesystem::exists(argv[1]) &&
                    SaveGeometryFile(LoadGeometryFile(step), argv[1]),
                "verification output");
        }
        const auto a = Fixture(step), b = Fixture(dxf);
        Require(
            LoadGeometryFile(dxf) && LoadGeometry(a) && !LoadGeometry(a, GeometryFormat::DXF) &&
                !LoadGeometry(b, GeometryFormat::STEP) && !LoadGeometryFile(dir / "absent.dxf"),
            "format dispatch");
        Reject(a, "#12=", "#11=");
        Reject(a, "#11,#12", "#11,#99");
        Reject(a, "(3,3)", "(3,1)");
        Reject(a, "(3.,4.)", "(3.)");
        Reject(a, "7.071067811865476E-1", "-1.");
        Reject(a, "#12=", "#96=ADVANCED_FACE('',(),#80,.T.);#12=");
        Reject(a, "*/", "  ");
        Reject(b, "SPLINE", "INSERT");
        Reject(b, "0.7071067811865476", "nan");
        Reject(b, "73\n3", "73\n4");
        Reject(b, "90\n3", "90\n8");
        Reject(b, "40\n4", "40\n-1");
        const auto c    = Fixture(dir / "entities.iges");
        const auto iges = LoadGeometry(c);
        Require(
            iges && iges.curves_.size() == 2 && Close(*iges.curves_[0].Point(1.), {10., 6., 2.}) &&
                Close(*iges.curves_[1].Point(.5), {std::sqrt(.5), std::sqrt(.5), 3.}),
            "IGES entities");
        Reject(c, "       3P", "       1P");
        Reject(c, "D      4P", "D      8P");
        Reject(c, "1D+1", "1X+1");
        const auto total = Pressure(a) + Pressure(b) + Pressure(c);
        std::cout << "STEP, IGES and DXF checks passed, 2048 tensor round trips, prefix and "
                     "mutation cases="
                  << total << "\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
