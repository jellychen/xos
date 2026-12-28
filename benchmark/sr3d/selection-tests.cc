/**
 * @file selection-tests.cc
 * @brief Compare dashboard picks to full scene traversal and scalar center projection.
 */
#include "app/sr3d/components/module/dashboard/object-picker.h"
#include "common/threading/parallel.h"
#include "components/nerion/scene/camera/axes.h"
#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/camera/perspective.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/object-transform.h"
#include "components/nerion/scene/scene.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace XOS::Nerion;
using XOS::Sr3d::Detail::ObjectPicker;
using XOS::Sr3d::Detail::PickBox;
using Clock = std::chrono::steady_clock;

/**
 * @brief Keep regression checks enabled in optimized builds.
 * @param ok Required condition.
 * @param message Failed invariant.
 */
void Check(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Report CPU duration separately from scene creation and GPU presentation.
 * @param name Test operation.
 * @param count Number of samples.
 * @param query Synchronous operation whose result is verified by the caller.
 */
void Measure(const char* name, int count, const auto& query) {
    std::vector<double> samples;
    for (int i = 0; i < count; ++i) {
        const auto start = Clock::now();
        query(i);
        samples.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    }
    std::sort(samples.begin(), samples.end());
    std::cout << name << " ms p50=" << samples[count / 2] << " p95=" << samples[count * 95 / 100]
              << std::endl;
}

/**
 * @brief Retain the scalar reference projection including a live lens shift.
 * @param scene Ordered test roots.
 * @param view Frozen camera.
 * @param rect Inclusive marquee.
 * @param eligible Read-only lock mask.
 * @return Matching document slots in authored order.
 */
std::vector<int> Reference(
    const Scene&                  scene,
    const Detail::CameraViewport& view,
    glm::vec4                     rect,
    const auto&                   eligible) {
    const auto&     eye = view.pose_.eye_;
    const glm::vec3 origin{eye.x_, eye.y_, eye.z_};
    const auto      toEye                 = glm::transpose(Detail::CameraAxes(view.pose_));
    const auto [left, right, bottom, top] = view.bounds_;
    const float      sx = view.size_.x_ / (right - left), sy = view.size_.y_ / (top - bottom);
    std::vector<int> hits;
    for (int i = 0; i < int(scene.Children().size()); ++i) {
        const auto& root = *scene.Children()[i];
        if (!root.visible_ || !eligible(i)) {
            continue;
        }
        const auto p = toEye * (glm::vec3(Detail::LocalTransform(root)[3]) - origin);
        if (p.z < view.near_ || p.z > view.far_) {
            continue;
        }
        const float ratio = view.orthographic_ ? 1.f : view.near_ / p.z;
        const float x = (p.x * ratio - left) * sx, y = (top - p.y * ratio) * sy;
        if (x >= rect.x && x <= rect.z && y >= rect.y && y <= rect.w) {
            hits.push_back(i);
        }
    }
    return hits;
}

/**
 * @brief Test many roots, overlapping bounds, visibility, cache refits and both projections.
 * @param n Number of independent render roots.
 */
void Objects(int n) {
    Scene        scene;
    ObjectPicker picker;
    const auto   mesh = Geometry::Box(1, 1, 1);
    for (int i = 0; i < n; ++i) {
        const auto root = scene.CreateChild<Group>();
        root->CreateChild<Mesh>(mesh);
        root->position_.Set(float(i % 256) * 2, float(i / 256) * 2, 0);
        root->visible_ = i % 17 != 0;
    }
    const auto read = [&](std::size_t i) {
        const auto& root = *scene.Children()[i];
        return PickBox{&root, glm::vec3(Detail::LocalTransform(root)[3]), glm::vec3(.5f)};
    };
    const auto rayFor = [&](int i) {
        Raycaster ray{
            {float(i % 256) * 2, float(i / 256) * 2, 10},
            {                 0,                  0, -1}
        };
        ray.visible_only_ = true;
        return ray;
    };
    const auto checkRay = [&](const Raycaster& ray) {
        const auto expected = ray.IntersectObject(scene);
        const auto actual   = picker.Nearest(ray);
        Check(bool(actual) == !expected.empty(), "hit or miss changed");
        if (actual) {
            Check(
                actual->second.object_ == expected[0].object_ &&
                    actual->second.distance_ == expected[0].distance_ &&
                    actual->second.face_index_ == expected[0].face_index_,
                "nearest surface changed");
        }
    };
    std::cout << "Objects " << n << std::endl;
    const auto winner = [&](int id) {
        const auto hit = picker.Nearest(rayFor(id));
        return hit ? hit->first : -1;
    };
    Measure("first click including bounds", 1, [&](int) {
        picker.Prepare(n, read);
        Check(winner(1) == 1, "first object");
    });
    for (int i : {0, 1, 317, n - 1}) {
        checkRay(rayFor(i));
    }
    checkRay(Raycaster{
        {-3, -3, 10},
        { 0,  0, -1}
    });
    Measure("full scene click", 9, [&](int i) {
        Check(!rayFor(i + 1).IntersectObject(scene).empty(), "full scene");
    });
    Measure("indexed click", 101, [&](int i) {
        const int  id  = (i * 991 + 201) % n;
        const auto hit = picker.Nearest(rayFor(id));
        Check(id % 17 ? hit && hit->first == id : !hit, "different document index");
    });
    OrthographicCamera flat{-256, 256, 256, -256, .1f, 1200};
    PerspectiveCamera  lens{61};
    const auto         eligible = [](int i) { return i % 13 != 0; };
    const glm::vec4    rect{220, 100, 562, 760};
    for (Camera* c : std::array<Camera*, 2>{&flat, &lens}) {
        c->position_.Set(256, std::min(256, n / 256), 500);
        c->LookAt(256, std::min(256, n / 256), 0);
        c->SetViewOffset(1100, 1000, 40, 67, 900, 900);
        const Detail::CameraViewport view{
            *c, 1, {900, 900}
        };
        const auto expected = Reference(scene, view, rect, eligible);
        Check(!expected.empty(), "empty marquee fixture");
        Check(picker.Box(view, rect, eligible) == expected, "marquee order");
        Check(
            picker.Box(view, {-1000, -1000, 2000, 2000}, eligible) ==
                Reference(scene, view, {-1000, -1000, 2000, 2000}, eligible),
            "wide rectangle");
        if (!c->IsOrthographic()) {
            Measure("scalar marquee", 15, [&](int) {
                Check(Reference(scene, view, rect, eligible) == expected, "scalar marquee");
            });
            Measure("cached marquee", 101, [&](int) {
                Check(picker.Box(view, rect, eligible) == expected, "parallel marquee");
            });
        }
    }

    /*
     * Near-plane crossings, lens shifts and tilted axes can invalidate a naive
     * projection of the parent center even with all child coordinates correct.
     */
    lens.position_.Set(168, 12, 3);
    lens.LookAt(220, 16, 0);
    const Detail::CameraViewport tilted{
        lens, 1, {900, 900}
    };
    for (int i = 0; i < 12; ++i) {
        const glm::vec4 region{
            float(i * 64), float(i * 33), float(i * 64 + 117), float(i * 33 + 303)};
        Check(
            picker.Box(tilted, region, eligible) == Reference(scene, tilted, region, eligible),
            "incorrect frustum rejection");
    }

    /*
     * Move a later group onto the first one. Check depth, deterministic ties
     * across tasks, hidden roots, a missed old location and an undo-like refit.
     */
    const auto& moved = scene.Children()[1001];
    const auto  saved = moved->position_;
    for (int i = 1; i < 1500; ++i) {
        scene.Children()[i]->position_.Set(2, 0, 0);
        picker.Dirty(i);
    }
    picker.Prepare(n, read);
    checkRay(rayFor(1));
    Check(winner(1) == 1, "unstable coplanar tie");
    Check(winner(1001) == -1, "old location captured a click");
    moved->position_.z_ = 4;
    picker.Dirty(1001);
    picker.Prepare(n, read);
    Check(winner(1) == 1001, "stale near object");
    moved->visible_ = false;
    Check(winner(1) == 1, "hidden root");
    moved->visible_  = true;
    moved->position_ = saved;
    picker.Dirty(1001);
    picker.Prepare(n, read);
    checkRay(rayFor(1001));
    picker.Reset();
    picker.Prepare(0, read);
    Check(!picker.Nearest(rayFor(1)), "cleared document retained stale picks");
}

/**
 * @brief Exercise a shared cold tree with overlapping unindexed triangles.
 */
void Overlap() {
    constexpr unsigned  kFaces = 8193;
    std::vector<Vertex> vertices;
    for (unsigned i = 0; i < kFaces; ++i) {
        const float z = i % 700 == 699 ? 1.f : 0.f;
        vertices.push_back({
            {-1, -1, z}
        });
        vertices.push_back({
            {1, -1, z}
        });
        vertices.push_back({
            {0, 1, z}
        });
    }
    const auto      source = std::make_shared<Geometry>(std::move(vertices));
    Mesh            mesh(source);
    RaycastIndex    shared;
    const Raycaster ray{
        {0, 0,  5},
        {0, 0, -1}
    };
    const auto expected = ray.IntersectObject(mesh);
    Check(expected.size() == kFaces, "reference skipped overlapping layers");
    XOS::Common::Threading::ParallelFor(0, 32, [&](int) {
        const auto hit = ray.IntersectFirst(mesh, shared);
        Check(
            hit && hit->face_index_ == expected.front().face_index_ && hit->distance_ == 4,
            "shared tree order");
    });
    source->SetDrawRange(3 * 701, 3 * 5000);
    const auto clipped = ray.IntersectFirst(mesh, shared);
    Check(clipped && clipped->face_index_ == 1399, "partial draw range");
    Raycaster limited = ray;
    limited.near_     = 4.5;
    const auto back   = limited.IntersectFirst(mesh, shared);
    Check(back && back->face_index_ == 701, "near clipping or worker reduction");
    limited.far_ = 4.8;
    Check(!limited.IntersectFirst(mesh, shared), "far clipping");
}

/**
 * @brief Compare indexed triangle queries against the unchanged all-hit implementation.
 * @param side Number of quads along each edge of the dense sheet.
 */
void Dense(int side) {
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    const unsigned             stride = side + 1;
    vertices.reserve(stride * stride);
    indices.reserve(6 * side * side);
    for (unsigned y = 0; y < stride; ++y) {
        for (unsigned x = 0; x < stride; ++x) {
            vertices.push_back({
                {float(x), float(y), 0}
            });
            if (x && y) {
                const unsigned i = x + y * stride;
                indices.insert(
                    indices.end(), {i - stride - 1, i - stride, i, i - stride - 1, i, i - 1});
            }
        }
    }
    const auto   geo = std::make_shared<Geometry>(std::move(vertices), std::move(indices));
    Mesh         mesh(geo);
    RaycastIndex index;
    auto         rayFor = [&](int i) {
        return Raycaster{
                    {(i * 79 % side) + .67f, (i * 137 % side) + .29f, 12},
                    {                     0,                       0, -1}
        };
    };
    auto verify = [&](const Raycaster& ray) {
        const auto expected = ray.IntersectObject(mesh);
        const auto hit      = ray.IntersectFirst(mesh, index);
        Check(bool(hit) == !expected.empty(), "triangle hit or miss changed");
        if (hit) {
            Check(
                hit->face_index_ == expected.front().face_index_ &&
                    hit->distance_ == expected.front().distance_,
                "triangle or distance changed");
        }
    };
    std::cout << "Triangles " << 2 * side * side << std::endl;
    Measure("first surface including tree", 1, [&](int) {
        Check(bool(rayFor(9).IntersectFirst(mesh, index)), "dense first hit");
    });
    Measure("full surface", 7, [&](int i) {
        Check(!rayFor(i).IntersectObject(mesh).empty(), "dense reference");
    });
    Measure("indexed surface", 101, [&](int i) {
        Check(bool(rayFor(i).IntersectFirst(mesh, index)), "dense warm hit");
    });
    verify(rayFor(5));
    geo->SetDrawRange(3 * 19, 3 * (2 * side * side - 41));
    verify(rayFor(0));
    verify(rayFor(15));
    geo->SetDrawRange(0);
    geo->Translate(float(side), 0, 0);
    verify(Raycaster{
        {side + 1.3f, 2.2f,  8},
        {          0,    0, -1}
    });
    mesh.scale_.Set(-1, 2, 1);
    verify(Raycaster{
        {-side - 1.3f, 4.4f,  8},
        {           0,    0, -1}
    });
}
}

/**
 * @brief Run portable nearest and marquee regression tests with optional stress sizes.
 * @param argc Optional root count and sheet side length.
 * @param argv Command line from the benchmark runner.
 * @return Zero when the reference and indexed queries agree.
 */
int main(int argc, char** argv) {
    const int n    = argc > 1 ? std::stoi(argv[1]) : 16384;
    const int side = argc > 2 ? std::stoi(argv[2]) : 512;
    Check(n >= 2048 && n <= 500000 && side >= 64 && side <= 2300, "benchmark size out of range");
    std::cout << "oneTBB " << XOS::Common::Threading::HasOneTbb() << std::endl;
    Objects(n);
    Overlap();
    Dense(side);
    std::cout << "Sr3D selection checks passed" << std::endl;
}
