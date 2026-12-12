/**
 * @file built-in-geometries.cc
 * @brief Check procedural mesh topology, contour holes and rendering on a selected backend.
 */

#include "../../components/nerion/isolated.h"
#include "../../components/nerion/renderable/line.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/utils/write-png.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Stop the test with the name of the failed geometry invariant.
 * @param condition Required comparison.
 * @param label Case name and expected behavior.
 */
void Require(bool condition, std::string_view label) {
    if (!condition) {
        throw std::runtime_error(std::string{label});
    }
}

/**
 * @brief Return the signed twice area of a triangle in local XY.
 * @param a First triangle vertex.
 * @param b Second triangle vertex.
 * @param c Third triangle vertex.
 * @return Positive value for counterclockwise winding.
 */
[[nodiscard]] double Area2(const Vec3& a, const Vec3& b, const Vec3& c) {
    return (double(b.x_) - a.x_) * (double(c.y_) - a.y_) -
           (double(b.y_) - a.y_) * (double(c.x_) - a.x_);
}

/**
 * @brief Check index bounds, winding, finite positions and shader-ready normals.
 * @param name Geometry preset under test.
 * @param geometry Mesh or line geometry to inspect.
 */
void VerifyGeometry(std::string_view name, const Geometry& geometry) {
    const auto vertices = geometry.Vertices();
    const auto indices  = geometry.Indices();
    const auto count    = geometry.DrawElementCount();
    Require(!vertices.empty() && count != 0, name);
    Require(
        std::ranges::all_of(indices, [&](auto index) { return index < vertices.size(); }), name);
    for (const auto& vertex : vertices) {
        const auto p  = vertex.position_;
        const auto uv = vertex.uv_;
        Require(
            std::isfinite(p.x_) && std::isfinite(p.y_) && std::isfinite(p.z_) &&
                std::isfinite(uv.x_) && std::isfinite(uv.y_),
            name);
        if (!geometry.IsLine()) {
            const auto n = vertex.normal_;
            Require(std::abs(n.x_ * n.x_ + n.y_ * n.y_ + n.z_ * n.z_ - 1) < 1e-5f, name);
        }
    }
    if (geometry.IsLine()) {
        return;
    }
    const auto vertexAt = [&](std::size_t element) -> const Vertex& {
        return vertices[indices.empty() ? element : indices[element]];
    };
    for (std::size_t i = 0; i < count; i += 3) {
        const auto& a  = vertexAt(i);
        const auto& b  = vertexAt(i + 1);
        const auto& c  = vertexAt(i + 2);
        const auto  p  = a.position_;
        const auto  q  = b.position_;
        const auto  r  = c.position_;
        const auto  ab = Vec3{q.x_ - p.x_, q.y_ - p.y_, q.z_ - p.z_};
        const auto  ac = Vec3{r.x_ - p.x_, r.y_ - p.y_, r.z_ - p.z_};
        const auto  n =
            (ab.y_ * ac.z_ - ab.z_ * ac.y_) * (a.normal_.x_ + b.normal_.x_ + c.normal_.x_) +
            (ab.z_ * ac.x_ - ab.x_ * ac.z_) * (a.normal_.y_ + b.normal_.y_ + c.normal_.y_) +
            (ab.x_ * ac.y_ - ab.y_ * ac.x_) * (a.normal_.z_ + b.normal_.z_ + c.normal_.z_);
        Require(n >= -1e-7f, name);
    }
}

/**
 * @brief Fill a headless geometry atlas and verify all core geometry types contribute pixels.
 * @param renderer Device under test.
 * @return Color image with all twenty-one built-in core geometry types.
 */
[[nodiscard]] Image CheckAtlas(Isolated& renderer) {
    constexpr std::array contour{
        Vec2{-2, -1},
        Vec2{ 2, -1},
        Vec2{ 2,  1},
        Vec2{ 1,  1},
        Vec2{ 1,  2},
        Vec2{-2,  2},
        Vec2{-2, -1}
    };
    const std::array holes{
        std::vector<Vec2>{{-1.5f, -0.5f}, {-0.5f, -0.5f}, {-0.5f, 0.5f}, {-1.5f, 0.5f}},
        std::vector<Vec2>{    {0.25f, 0},  {0.25f, 0.5f}, {0.75f, 0.5f},    {0.75f, 0}}
    };
    constexpr std::array profile{
        Vec2{   0, -0.8f},
        Vec2{0.7f, -0.8f},
        Vec2{0.8f,     0},
        Vec2{0.5f,  0.6f},
        Vec2{0.6f,  0.8f}
    };
    constexpr std::array polyhedronPoints{
        Vec3{ 1,  1,  1},
        Vec3{-1, -1,  1},
        Vec3{-1,  1, -1},
        Vec3{ 1, -1, -1}
    };
    constexpr std::array<std::uint32_t, 12> polyhedronIndices{2, 1, 0, 0, 3, 2, 1, 3, 0, 2, 3, 1};
    const auto                              path = [](double t) {
        const auto theta = t * std::numbers::pi * 1.25;
        return Vec3{float(std::cos(theta)), float(std::sin(theta)), float(t)};
    };

    VerifyGeometry("default lathe", *Geometry::Lathe());
    VerifyGeometry("default shape", *Geometry::Shape());
    VerifyGeometry("default extrusion", *Geometry::Extrude());
    VerifyGeometry("default tube", *Geometry::Tube());
    const auto rawBox = Geometry::Box();
    const auto shape  = Geometry::Shape(contour, holes);
    // The outer region has area 11 and the two holes remove 1.25 square units.
    double area = 0;
    for (std::size_t i = 0; i < shape->Indices().size(); i += 3) {
        const auto ids      = shape->Indices().subspan(i, 3);
        const auto vertices = shape->Vertices();
        area += Area2(
                    vertices[ids[0]].position_,
                    vertices[ids[1]].position_,
                    vertices[ids[2]].position_) /
                2;
    }
    Require(std::abs(area - 9.75) < 1e-8, "Shape lost area or filled a hole");

    const auto extrude = Geometry::Extrude(
        contour,
        {.depth_ = 0.6f, .steps_ = 2, .bevel_thickness_ = 0.08f, .bevel_size_ = 0.04f},
        holes);
    Require(
        extrude->Groups().size() == 2 && extrude->Groups()[0].material_index_ == 0 &&
            extrude->Groups()[1].material_index_ == 1,
        "Extrusion material groups are wrong");
    const std::array smallContour{
        Vec2{-0.1f, -0.1f},
        Vec2{ 0.1f, -0.1f},
        Vec2{ 0.1f,  0.1f},
        Vec2{-0.1f,  0.1f}
    };
    VerifyGeometry(
        "extruded sweep", *Geometry::Extrude(smallContour, {.steps_ = 10, .path_ = path}));
    const auto closed = Geometry::Tube(
        [](double t) {
            const auto theta = t * 2 * std::numbers::pi;
            return Vec3{float(std::cos(theta)), float(std::sin(theta)), 0};
        },
        16,
        0.2f,
        8,
        true);
    const auto firstRing = closed->Vertices().first(9);
    const auto lastRing  = closed->Vertices().last(9);
    for (std::size_t i = 0; i < firstRing.size(); ++i) {
        const auto a = firstRing[i].position_;
        const auto b = lastRing[i].position_;
        Require(a.x_ == b.x_ && a.y_ == b.y_ && a.z_ == b.z_, "Closed tube has a seam gap");
    }

    const auto edges     = Geometry::Edges(*rawBox);
    const auto wireframe = Geometry::Wireframe(*rawBox);
    Require(
        edges->DrawElementCount() == 24 && wireframe->DrawElementCount() == 36,
        "Edges should omit the six box triangulation diagonals");
    Require(
        Geometry::Edges(*rawBox, 180)->DrawElementCount() == 0,
        "An empty edge extraction must remain valid line geometry");
    const auto segmentedBox = Geometry::Box(1.45f, 1.15f, 1.2f, 3, 2, 2);
    Require(
        segmentedBox->Groups().size() == 6 && segmentedBox->DrawElementCount() == 192,
        "Segmented box lost connectivity or face groups");
    Require(Geometry::Plane(1, 1, 4, 3)->DrawElementCount() == 72, "Segmented plane index count");
    Require(
        Geometry::Sphere(1, 14, 5, 0.2, 4.7, 0.4, 1.9)->DrawElementCount() == 420,
        "Sphere patch lost triangles at open polar edges");

    using Sample = std::pair<std::string_view, std::shared_ptr<const Geometry>>;
    const std::array samples{
        Sample{"box", segmentedBox},
        Sample{"capsule", Geometry::Capsule(0.55f, 0.9f, 6, 16, 2)},
        Sample{"circle", Geometry::Circle(0.85f, 28, 0.1, 5.2)},
        Sample{"cone", Geometry::Cone(0.75f, 1.65f, 24, 3)},
        Sample{"cylinder", Geometry::Cylinder(0.5f, 0.8f, 1.3f, 24, 2)},
        Sample{"dodecahedron", Geometry::Dodecahedron()},
        Sample{"edges", edges},
        Sample{"extrusion", extrude},
        Sample{"icosahedron", Geometry::Icosahedron(1, 1)},
        Sample{"lathe", Geometry::Lathe(profile, 24)},
        Sample{"octahedron", Geometry::Octahedron()},
        Sample{"plane", Geometry::Plane(1.6f, 1.4f, 3, 2)},
        Sample{"polyhedron", Geometry::Polyhedron(polyhedronPoints, polyhedronIndices, 1, 2)},
        Sample{"ring", Geometry::Ring(0.28f, 0.92f, 24, 3)},
        Sample{"shape", shape},
        Sample{"sphere", Geometry::Sphere(1, 24, 12, 0.1, 5.2, 0.1, 2.85)},
        Sample{"tetrahedron", Geometry::Tetrahedron()},
        Sample{"torus", Geometry::Torus(0.68f, 0.24f, 16, 32, 5.8, 0.15, 5.9)},
        Sample{"torus knot", Geometry::TorusKnot(0.48f, 0.14f)},
        Sample{"tube", Geometry::Tube(path, 48, 0.19f, 12)},
        Sample{"wireframe", wireframe}
    };

    constexpr unsigned kColumns = 5;
    constexpr unsigned kRows    = 5;
    constexpr unsigned kTile    = 88;
    Scene              scene;
    // Use the same front-face culling as the WebGL reference for open patches.
    const MeshBasicMaterial white{
        .color_ = {1, 1, 1, 1},
          .side_ = MaterialSide::FRONT
    };
    for (unsigned i = 0; i < samples.size(); ++i) {
        const auto& [label, geometry] = samples[i];
        VerifyGeometry(label, *geometry);
        auto       node = geometry->IsLine()
                              ? std::shared_ptr<Object3D>(scene.CreateChild<Line>(geometry, white))
                              : std::shared_ptr<Object3D>(scene.CreateChild<Mesh>(geometry, white));
        const auto span = label == "shape" || label == "extrusion" ? 0.4f : 0.75f;
        node->scale_.Set(span, span, span);
        node->position_.Set(
            2 * float(i % kColumns) - kColumns + 1, kRows - 1 - 2 * float(i / kColumns), 0);
        node->rotation_.Set(-0.3f, 0.35f, 0.1f);
    }
    OrthographicCamera camera{
        -float(kColumns), float(kColumns), float(kRows), -float(kRows), 0.1f, 25};
    camera.position_.Set(0, 0, 10);
    const auto image =
        renderer.RenderToImage(SceneView{scene, camera}, {kColumns * kTile, kRows * kTile});
    for (unsigned i = 0; i < samples.size(); ++i) {
        const auto left   = (i % kColumns) * kTile;
        const auto top    = (i / kColumns) * kTile;
        unsigned   pixels = 0;
        for (unsigned y = top; y < top + kTile; ++y) {
            for (unsigned x = left; x < left + kTile; ++x) {
                const auto index = 4 * (y * image.size_.width_ + x);
                pixels += image.pixels_[index] > 127;
            }
        }
        Require(pixels > 32, samples[i].first);
    }
    return image;
}

}  // namespace
}  // namespace XOS::Nerion::test

/**
 * @brief Execute the built-in geometry checks with a selected renderer.
 * @param argc Argument count including executable name.
 * @param argv Optional backend, ANGLE library directory and atlas PNG output path.
 * @return Zero when all geometry and raster checks pass.
 */
int main(int argc, const char* argv[]) {
    using namespace XOS::Nerion;
    try {
        IsolatedOptions options;
        std::string     png;
        for (int i = 1; i < argc; ++i) {
            const std::string_view argument = argv[i];
            if (argument == "metal") {
                options.backend_ = Backend::METAL;
            } else if (argument == "gles") {
                options.backend_ = Backend::GLES;
            } else if (argument == "vulkan") {
                options.backend_ = Backend::VULKAN;
            } else if (argument == "d3d12") {
                options.backend_ = Backend::D3D12;
            } else if (argument.starts_with("--angle-dir=")) {
                options.angle_library_directory_ = argument.substr(12);
            } else if (argument.starts_with("--output=")) {
                png = argument.substr(9);
            } else {
                throw std::invalid_argument("Unrecognized geometry test option");
            }
        }
        Isolated   renderer{options};
        const auto image = test::CheckAtlas(renderer);
        if (!png.empty()) {
            Detail::WritePng(image, png, false);
        }
        std::cout << "21 built-in geometries passed topology and GPU coverage checks\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
