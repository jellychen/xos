/**
 * @file solid-mesh-io-test.cc
 * @brief Verifies indexed mesh exchange and the shape of reloaded tessellations.
 */

#include <base/io/mesh/inflate.h>
#include <solid/solid.h>

#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <map>
#include <numbers>
#include <stdexcept>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Mesh = XOS::TS::Base::MeshData;
using Path = std::filesystem::path;

/**
 * @brief Checks invariants in all optimization modes.
 * @param valid Result of the check.
 * @param message Violation diagnostic.
 * @throws std::runtime_error On mismatch.
 */
void Require(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks the exact and bounded decoders with stored blocks and an overlapping copy.
 */
void DeflateLimits() {
    using XOS::TS::Detail::Model::Inflate;
    using XOS::TS::Detail::Model::InflateBounded;

    constexpr std::string_view stored{
        "\x01\x03\x00\xfc\xff"
        "abc",
        8};
    constexpr std::string_view fixed{"\x4b\x4c\x4a\x4e\x84\x21\x00", 7};
    constexpr std::string_view empty{"\x03\x00", 2};
    Require(InflateBounded(empty, 0).empty(), "empty stream");
    Require(InflateBounded(stored, 100) == "abc", "stored block");
    Require(InflateBounded(fixed, 12) == "abcabcabcabc", "bounded copy");
    Require(Inflate(fixed, 12) == InflateBounded(fixed, 128), "exact byte count");

    const auto reject = [](auto decode, std::string_view bytes, std::size_t limit) {
        try {
            (void)decode(bytes, limit);
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("unexpected DEFLATE success");
    };
    reject(Inflate, fixed, 13);
    reject(InflateBounded, stored, 2);
    reject(InflateBounded, fixed, 11);
    reject(InflateBounded, fixed, 0);
    reject(InflateBounded, std::string(fixed) + 'x', 12);
    for (std::size_t n = 0; n < fixed.size(); ++n) {
        reject(InflateBounded, fixed.substr(0, n), 12);
    }
}

/**
 * @brief Independently checks a single cyclic link at each vertex, winding and signed volume.
 * @param mesh Candidate indexed sphere.
 * @return Enclosed volume in model units cubed.
 */
double Volume(const Mesh& mesh) {
    using Index = std::uint32_t;
    std::vector<std::map<Index, Index>> links(mesh.points_.size());
    double                              volume = 0.;
    Require(
        mesh.indices_.size() == mesh.sizes_.size() * 3 &&
            mesh.points_.size() * 2 == mesh.sizes_.size() + 4,
        "sphere Euler relation");
    for (std::size_t i = 0; i < mesh.sizes_.size(); ++i) {
        Require(mesh.sizes_[i] == 3, "sphere polygon degree");
        const auto* t = mesh.indices_.data() + 3 * i;
        for (unsigned j = 0; j < 3; ++j) {
            auto& fan = links.at(t[j]);
            Require(fan.emplace(t[(j + 1) % 3], t[(j + 2) % 3]).second, "repeated directed edge");
        }
        const auto   a   = glm::dvec3(mesh.points_.at(t[0]));
        const auto   b   = glm::dvec3(mesh.points_.at(t[1]));
        const auto   c   = glm::dvec3(mesh.points_.at(t[2]));
        const double det = glm::dot(a, glm::cross(b, c));
        Require(det > 0. && std::abs(glm::length(a) - 2.) < 1.e-6, "winding or position error");
        volume += det / 6.;
    }
    for (const auto& fan : links) {
        Require(fan.size() >= 3, "unused or dangling vertex");
        const auto start = fan.begin()->first;
        auto       v     = start;
        for (std::size_t i = 0; i < fan.size(); ++i) {
            v = fan.at(v);
            Require((v == start) == (i + 1 == fan.size()), "open or disconnected vertex fan");
        }
    }
    return volume;
}

/**
 * @brief Compares geometric triangles in source order despite STL vertex renumbering.
 * @param original Tessellated geometry.
 * @param loaded File or buffer read.
 * @param volume Signed volume measured before export.
 */
void Equal(const Mesh& original, const Geometry& loaded, double volume) {
    Require(
        loaded && loaded.mesh_.sizes_ == original.sizes_ &&
            loaded.mesh_.indices_.size() == original.indices_.size(),
        "changed triangle counts");
    const auto& mesh = loaded.mesh_;
    for (std::size_t i = 0; i < original.indices_.size(); ++i) {
        Require(
            mesh.points_.at(mesh.indices_[i]) == original.points_[original.indices_[i]],
            "changed triangle corners");
    }
    Require(Volume(mesh) == volume, "volume drift");
}

/**
 * @brief Exercises every mesh direction, including binary and ASCII STL.
 */
void RoundTrip() {
    const auto source = TessellateGeometry(Sphere(2.), .01);
    Require(bool(source), "sphere tessellation failed");
    const auto volume   = Volume(source.mesh_);
    const auto analytic = 32. * std::numbers::pi / 3.;
    Require(volume < analytic && volume > analytic * .985, "volume outside sag tolerance");
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto base = std::filesystem::temp_directory_path() / ("ts-mesh-" + std::to_string(stamp));
    for (auto [format, suffix] : {
             std::pair{      GeometryFormat::STL,  ".STL"},
             {GeometryFormat::STL_ASCII,  ".stl"},
             {      GeometryFormat::OBJ,  ".obj"},
             { GeometryFormat::THREE_MF,  ".3mf"},
             {     GeometryFormat::GLTF, ".gltf"},
             {      GeometryFormat::GLB,  ".glb"}
    }) {
        std::string bytes;
        Require(SaveGeometry(source, format, bytes), "mesh encode failed");
        Equal(source.mesh_, LoadGeometry(bytes), volume);
        const Path path = base.string() + suffix;
        Require(
            !std::filesystem::exists(path) &&
                SaveGeometryFile(
                    source,
                    path,
                    format == GeometryFormat::STL_ASCII ? format : GeometryFormat::AUTO),
            "mesh file save");
        const auto read = LoadGeometryFile(path);
        Require(std::filesystem::remove(path), "temporary mesh cleanup");
        Equal(source.mesh_, read, volume);
        if (format != GeometryFormat::OBJ) {
            const auto partial =
                LoadGeometry(std::string_view(bytes).substr(0, bytes.size() / 2), format);
            Require(!partial && partial.mesh_.Empty(), "truncated input retained a mesh");
        }
        if (format == GeometryFormat::STL) {
            bytes.replace(0, 3, "\xef\xbb\xbf");
            Equal(source.mesh_, LoadGeometry(bytes), volume);
        }
    }
    std::cout << "mesh checks passed for " << source.mesh_.sizes_.size()
              << " triangles, volume=" << volume
              << ", relative volume difference=" << std::abs(volume / analytic - 1.) << "\n";
}

/**
 * @brief Checks seam UVs, polygons, loose lines and failed conversions.
 */
void Channels() {
    auto        mesh = TessellateGeometry(Sphere(2.), .1, true);
    std::string bytes;
    Require(
        mesh && mesh.mesh_.uv_.size() == mesh.mesh_.indices_.size() &&
            SaveGeometry(mesh, GeometryFormat::OBJ, bytes),
        "UV export");
    const auto obj = LoadGeometry(bytes);
    Require(
        obj && obj.mesh_.indices_ == mesh.mesh_.indices_ && obj.mesh_.uv_ == mesh.mesh_.uv_,
        "seam UV drift");
    const auto quad = LoadGeometry(
        "# mesh\nv 0 0 0 1 0 0\nv 1 0 0 0 1 0\nv 1 1 0 0 0 1\n"
        "v 0 1 0 1 1 1\nvn 0 0 1\nf -4//1 -3//1 -2//1 -1//1\nl 1 3\n");
    Require(
        quad && quad.mesh_.sizes_ == std::vector<std::uint32_t>{4} &&
            quad.mesh_.lines_ == std::vector<std::uint32_t>({0, 2}) &&
            quad.mesh_.colors_.size() == 4 && quad.mesh_.normals_.size() == 4 &&
            SaveGeometry(quad, GeometryFormat::AUTO, bytes),
        "OBJ channels");
    const auto again = LoadGeometry(bytes);
    Require(
        again && again.mesh_.colors_ == quad.mesh_.colors_ &&
            again.mesh_.normals_ == quad.mesh_.normals_ &&
            again.mesh_.indices_ == quad.mesh_.indices_ && again.mesh_.lines_ == quad.mesh_.lines_,
        "OBJ channel mismatch");
    bytes = "keep";
    Require(
        !SaveGeometry(mesh, GeometryFormat::STL, bytes) &&
            !SaveGeometry(quad, GeometryFormat::GLB, bytes) && bytes == "keep",
        "lossy conversion");
    mesh.mesh_.uv_.clear();
    mesh.mesh_.indices_.back() = UINT32_MAX;
    Require(!SaveGeometry(mesh, GeometryFormat::OBJ, bytes) && bytes == "keep", "invalid index");
    Require(!LoadGeometry("v 1 2 3\nf 1 2 3\n"), "bad face");
    Require(!LoadGeometry("v 1 2 3\nv 4 5 6\nf 1 2 1"), "degenerate triangle");
    Geometry mixed = quad;
    mixed.surfaces_.push_back(Sphere(1.));
    Require(
        !SaveGeometry(mixed, GeometryFormat::OBJ, bytes) &&
            !SaveGeometry(mixed, GeometryFormat::STEP, bytes) && bytes == "keep",
        "lost model");
}

/**
 * @brief Verifies double coordinates, body names and rejection of invalid corner topology.
 * @param output Optional new file for an independent ZIP and XML reader.
 */
void Tagged(const char* output) {
    const std::vector<glm::dvec3> points{
        {                 0, 0, 0},
        {1.0000000000000002, 0, 0},
        {                 0, 1, 0},
        {                 0, 0, 1}
    };
    std::vector<glm::uvec3> triangles{
        {0, 2, 1},
        {0, 1, 3},
        {0, 3, 2},
        {1, 2, 3}
    };
    std::vector<std::uint32_t> faces{3, 0, 4, 2};
    TaggedBody                 solid{"面 & \"A\"", points, triangles, faces, 5};
    auto                       translated = points;
    for (auto& point : translated) {
        point.x += 3.;
    }
    const std::array<TaggedBody, 2> bodies{
        solid, TaggedBody{"B", translated, triangles, faces, 5}
    };
    std::string package, second;
    Require(
        SaveTagged3mf(bodies, package) && SaveTagged3mf(bodies, second) && package == second,
        "unstable 3MF package");
    const auto read = LoadGeometry(package);
    Require(
        read && read.mesh_.sizes_.size() == 8 && read.mesh_.points_.size() == 8,
        "plain tagged import");
    if (output) {
        Require(
            !std::filesystem::exists(output) && SaveTagged3mfFile(bodies, output), "3MF fixture");
    }
    const auto reject = [&]() {
        second = "keep";
        Require(
            !SaveTagged3mf(std::span(&solid, 1), second) && second == "keep", "unsafe tagged mesh");
    };
    auto tiny        = points;
    tiny[0].x        = std::nextafter(0., 1.);
    solid.positions_ = tiny;
    Require(
        SaveTagged3mf(std::span(&solid, 1), second) && LoadGeometry(second),
        "valid binary64 value underflowed in the mesh reader");
    solid.positions_ = points;
    solid.name_      = "\xc0\x80";
    reject();
    solid.name_ = "tetra";
    faces[0]    = 5;
    reject();
    faces[0] = 3;
    std::swap(triangles[0].x, triangles[0].y);
    reject();
    std::swap(triangles[0].x, triangles[0].y);
    solid.face_ids_ = std::span(faces).first(3);
    reject();

    /*
     * Two outward tetrahedra sharing only one vertex have paired edges but
     * two disconnected fans. This must not be exported as a manifold body.
     */
    auto joined = points;
    joined.insert(
        joined.end(),
        {
            {-1.,  0.,  0.},
            { 0., -1.,  0.},
            { 0.,  0., -1.}
    });
    triangles.insert(
        triangles.end(),
        {
            {0, 4, 5},
            {0, 6, 4},
            {0, 5, 6},
            {4, 6, 5}
    });
    faces.resize(8);
    solid = {"bow-tie", joined, triangles, faces, 5};
    reject();
}
}

/**
 * @brief Runs the discrete geometry checks.
 * @param argc Number of arguments.
 * @param argv Optional new file for external validation.
 * @return Zero when every file and memory transfer succeeded.
 */
int main(int argc, char** argv) {
    try {
        DeflateLimits();
        RoundTrip();
        Channels();
        Tagged(argc == 2 ? argv[1] : nullptr);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
