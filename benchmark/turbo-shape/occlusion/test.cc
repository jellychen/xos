/**
 * @file test.cc
 * @brief Checks occlusion, picking, invalid inputs and ordering against independent geometry.
 */

#include "terrain.h"
#include "../../../components/turbo-shape/base/parallel/parallel.h"
#include "../../../components/turbo-shape/occlusion/arena.h"
#include "../../../components/turbo-shape/occlusion/node.h"
#include "../../../components/turbo-shape/occlusion/occlusion.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <latch>
#include <limits>
#include <random>
#include <stdexcept>
#include <thread>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;

/**
 * @brief Raises an actionable failure even in release builds.
 * @param condition Required invariant.
 * @param message Description of the failed case.
 * @throws std::runtime_error If the invariant fails.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verifies that invalid data is rejected through the specified exception.
 * @param operation Expected failing operation.
 * @throws std::runtime_error If invalid data reaches the active hierarchy.
 */
template <typename Function>
void Reject(const Function& operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Invalid occlusion data accepted");
}

/**
 * @brief Checks alignment, failure isolation and reuse across arena partitions.
 * @throws std::exception If a slice overflows, changes address on reset or lacks alignment.
 */
void CheckArena() {
    /*
     * A byte prefix forces the next 128-byte record to skip padding. A rejected
     * request must leave both the live prefix and the allocation cursor intact.
     */
    Detail::Arena storage;
    Check(!storage.Allocate<float>(0) && !storage.Capacity(), "Unexpected empty arena");
    storage.Reserve(256);
    auto* prefix = storage.Allocate<std::uint8_t>(1);
    *prefix      = 42;
    storage.Reserve(32);
    for (auto size : {std::size_t(2), std::numeric_limits<std::size_t>::max()}) {
        bool rejected = false;
        try {
            static_cast<void>(storage.Allocate<Detail::OcclusionNode>(size));
        } catch (const std::bad_alloc&) {
            rejected = true;
        }
        Check(rejected && *prefix == 42 && storage.Capacity() == 256, "Arena overrun");
    }
    auto*      node    = storage.Allocate<Detail::OcclusionNode>(1);
    const auto address = reinterpret_cast<std::uintptr_t>(node);
    Check(
        address % 128 == 0 && address - reinterpret_cast<std::uintptr_t>(prefix) == 128,
        "Incorrect arena alignment");
    storage.Reset();
    Check(storage.Allocate<std::uint8_t>(256) == prefix, "Arena failed to rewind");
    Detail::Arena other;
    other.Swap(storage);
    other.Reset();
    Check(
        !storage.Capacity() && other.Allocate<std::uint8_t>(256) == prefix,
        "Arena ownership exchange");
}

/**
 * @brief Exercises empty meshes, exact boundaries, coincident hits and transactional errors.
 * @throws std::exception For any failed invariant or allocation.
 */
void CheckBoundaries() {
    /*
     * Two adjacent front faces and a back face listed first force a nearest-hit update.
     */
    float vertices[] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0, -1, -1, -1, 1, -1, -1, 1, 1, -1};
    std::uint32_t       indices[] = {4, 5, 6, 0, 1, 2, 0, 2, 3, 0, 1, 2};
    const glm::vec3     eye(0, 0, 2);
    const glm::vec3     down(0, 0, -7);
    const OcclusionView view(glm::mat4(1), eye);
    Occlusion           tree;
    OcclusionHit        hit{};
    Check(!tree.StorageBytes() && !tree.Intersect(view, eye, down, hit), "Empty tree hit");
    Check(tree.IsVisible(view, {0, 0, -2}), "Empty tree blocked a point");
    tree.Build(vertices, 7, indices, 4);
    const auto bytes = tree.StorageBytes();
    Check(tree.TriangleCount() == 4 && bytes, "Payload count");
    Check(tree.IsVisible(view, eye), "Eye must see itself");
    Check(tree.IsVisible(view, {0, 0, 0}), "Target surface self-occluded");
    Check(tree.IsVisible(view, {0, 0, -1e-7f}), "Relative endpoint bias");
    Check(!tree.IsVisible(OcclusionView(glm::mat4(1), eye, 0), {0, 0, -1e-7f}), "Zero bias");
    Check(!tree.IsVisible(view, {0, 0, -2}), "Shared edge leaked");
    Check(tree.IsVisible(view, {4, 0, -1}), "Exterior point rejected");
    Check(
        tree.Intersect(view, eye, down, hit, 2) && hit.triangle_ == 1 &&
            hit.position_ == glm::dvec3(0) && hit.normal_ == glm::dvec3(0, 0, 1) &&
            hit.distance_ == 2,
        "Closest hit or tie-breaking");
    Check(!tree.Intersect(view, eye, down, hit, 1.99) && hit.distance_ == 2, "Miss changed hit");
    Check(tree.Intersect(view, {1, 1, 2}, down, hit), "Vertex hit missed");
    Check(!tree.Intersect(view, {1.00001f, 1, 2}, down, hit), "Parallel slab outside");
    Check(tree.Intersect(view, {0, 0, 0}, down, hit, 0) && hit.distance_ == 0, "Origin hit");
    Check(!tree.Intersect(view, eye, {0, 0, 0}, hit), "Zero ray accepted");
    Check(!tree.Intersect(view, eye, {0, 1, 0}, hit), "Parallel ray accepted");
    Check(
        tree.Intersect(view, {0, 0, -0.5f}, -down, hit) && hit.normal_.z == 1,
        "Back face changed the winding normal");
    Check(tree.IsVisible(OcclusionView(), {0, 0, 1}), "Open segment start");

    /*
     * Change both source buffers and reject several invalid replacements. An existing
     * hit must survive every rejection, including the final nonfinite face.
     */
    constexpr auto kNan = std::numeric_limits<float>::quiet_NaN();
    Reject([&] { tree.Build(nullptr, 7, indices, 4); });
    Reject([&] { tree.Build(vertices, 7, nullptr, 4); });
    Reject([&] { tree.Build(vertices, 6, indices, 4); });
    indices[11] = 0;
    Reject([&] { tree.Build(vertices, 7, indices, 4); });
    indices[11] = 2;
    vertices[0] = kNan;
    Reject([&] { tree.Build(vertices, 7, indices, 4); });
    Check(tree.Intersect(view, eye, down, hit) && hit.triangle_ == 1, "Failed build changed data");
    Check(
        !tree.IsVisible(view, {0, kNan, 1}) && !tree.Intersect(view, eye, {kNan, 0, 1}, hit),
        "Nonfinite query accepted");
    Reject([&] { static_cast<void>(OcclusionView(glm::mat4(0), eye)); });
    Reject([&] { static_cast<void>(OcclusionView(glm::mat4(1), glm::mat4(0))); });
    Reject([&] { static_cast<void>(OcclusionView(glm::mat4(1), eye, 1)); });
    std::array<std::uint8_t, 1> result{42};
    Reject([&] { tree.Visibility(view, vertices, result); });
    Check(result[0] == 42, "Invalid batch changed the destination");
    tree.Build(nullptr, 0, nullptr, 0);
    tree.Visibility(view, {}, {});
    Check(
        tree.StorageBytes() == bytes && !tree.TriangleCount() &&
            !tree.Intersect(view, eye, down, hit),
        "Clearing an active hierarchy");
}

/**
 * @brief Verifies transformed winding and world distance under shear, reflection and scale.
 * @throws std::exception For any failed invariant or allocation.
 */
void CheckInstance() {
    /*
     * A reflected, sheared basis makes an incorrect normal transform observable.
     * Compute the reference by crossing world-space triangle edges independently.
     */
    const float         xyz[]  = {-1, -1, 0, 1, -1, 0, 0, 1, 0};
    const std::uint32_t face[] = {0, 1, 2};
    Occlusion           tree;
    tree.Build(xyz, 3, face, 1);
    glm::mat4 model(1);
    model[0] = {-2, 0, 1, 0};
    model[1] = {1, 3, 1, 0};
    model[2] = {0, 0, 4, 0};
    model[3] = {5, -6, 10, 1};
    const glm::vec3 center(model[3]);
    const glm::vec3 eye    = center + glm::vec3(0, 0, 12);
    const auto      normal = glm::normalize(glm::cross(glm::dvec3(model[0]), glm::dvec3(model[1])));
    const OcclusionView view(model, eye);
    OcclusionHit        hit;
    Check(
        tree.Intersect(view, eye, {0, 0, -3}, hit) && glm::length(hit.normal_ - normal) < 1e-12 &&
            std::abs(hit.distance_ - 12) < 1e-12 &&
            glm::length(hit.position_ - glm::dvec3(center)) < 1e-12,
        "Reflected instance hit");
    Check(
        tree.IsVisible(view, center) && !tree.IsVisible(view, center - glm::vec3(0, 0, 1)),
        "World segment under affine instance");
    Check(
        tree.Intersect(OcclusionView(), {0, 0, 1}, {0, 0, -1}, hit) && hit.distance_ == 1,
        "Moving an instance changed the local tree");
}

/**
 * @brief Checks perspective and orthographic clipping with both depth conventions.
 * @throws std::exception For any failed invariant or allocation.
 */
void CheckFrustum() {
    /*
     * Geometry at depth 0.5 is before the near plane and must not block the
     * projected queries. A narrower second face distinguishes parallel rays.
     */
    const float xyz[] = {-2, -2, -0.5f, 2, -2, -0.5f, 0, 2, -0.5f, -1, -1, -2, 1, -1, -2, 0, 1, -2};
    const std::uint32_t faces[] = {0, 1, 2, 3, 4, 5};
    Occlusion           tree;
    tree.Build(xyz, 6, faces, 2);
    const glm::mat4     model(1);
    const OcclusionView perspective(model, glm::frustumRH_NO(-1.f, 1.f, -1.f, 1.f, 1.f, 8.f));
    const OcclusionView ortho(
        model, glm::orthoRH_ZO(-1.f, 1.f, -1.f, 1.f, 1.f, 8.f), OcclusionDepth::ZERO_TO_ONE);
    for (const auto* view : {&perspective, &ortho}) {
        Check(tree.IsVisible(*view, {0, 0, -1.5f}), "Occluder before near plane");
        Check(!tree.IsVisible(*view, {0, 0, -4}), "Missing interior blocker");
        Check(!tree.IsVisible(*view, {0, 0, -0.7f}), "Point before near plane");
        Check(!tree.IsVisible(*view, {0, 0, -9}), "Point beyond far plane");
        Check(!tree.IsVisible(*view, {4, 0, -1.5f}), "Point outside lateral clip");
        Check(!tree.IsVisible(*view, {0, 0, 1}), "Point behind camera");
    }
    Check(
        !tree.IsVisible(perspective, {0.75f, 0, -4}) && tree.IsVisible(ortho, {0.75f, 0, -4}),
        "Orthographic ray orientation");
}

/**
 * @brief Solves an independent double-precision ray equation over the unsorted input.
 * @param mesh Indexed geometry before packing.
 * @param origin Local ray source.
 * @param direction Local ray displacement.
 * @param face Receives the original index of the closest face, if present.
 * @return Nearest nonnegative parameter or infinity when all triangles miss.
 */
[[nodiscard]] double Reference(
    const Terrain& mesh,
    glm::dvec3     origin,
    glm::dvec3     direction,
    std::size_t&   face) noexcept {
    /*
     * Moller-Trumbore uses a different determinant and interval evaluation from
     * the projected edge functions in the accelerated implementation.
     */
    const auto vertex = [&](std::size_t i) {
        const auto* p = mesh.vertices_.data() + 3 * mesh.indices_[i];
        return glm::dvec3(p[0], p[1], p[2]);
    };
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < mesh.indices_.size(); i += 3) {
        const auto a   = vertex(i);
        const auto e   = vertex(i + 1) - a;
        const auto f   = vertex(i + 2) - a;
        const auto p   = glm::cross(direction, f);
        const auto det = glm::dot(e, p);
        if (det == 0) {
            continue;
        }
        const auto d = origin - a;
        const auto q = glm::cross(d, e);
        const auto u = glm::dot(d, p) / det;
        const auto v = glm::dot(direction, q) / det;
        const auto t = glm::dot(f, q) / det;
        if (u >= 0 && v >= 0 && u + v <= 1 && t >= 0 && t < nearest) {
            face    = i / 3;
            nearest = t;
        }
    }
    return nearest;
}

/**
 * @brief Compares both construction policies to independent exhaustive intersections.
 * @throws std::exception For any disagreement or allocation failure.
 */
void CheckReference() {
    /*
     * Test partial groups after every power-of-four boundary and rays dominated
     * by different axes. Perturb heights enough to create multiple crossings.
     */
    Terrain mesh(19, 13);
    mesh.Shuffle();
    std::mt19937                          engine(429);
    std::uniform_real_distribution<float> random(-1.4f, 1.4f);
    for (std::size_t i = 2; i < mesh.vertices_.size(); i += 3) {
        mesh.vertices_[i] = random(engine);
    }
    Occlusion tree;
    Occlusion lazy;
    for (auto order : {OcclusionOrder::INPUT, OcclusionOrder::MORTON}) {
        tree.Build(
            mesh.vertices_.data(),
            mesh.vertices_.size() / 3,
            mesh.indices_.data(),
            mesh.indices_.size() / 3,
            false,
            order);
        lazy.Build(
            mesh.vertices_.data(),
            mesh.vertices_.size() / 3,
            mesh.indices_.data(),
            mesh.indices_.size() / 3,
            false,
            order,
            OcclusionBuildMode::LAZY);
        for (int i = 0; i < 1200; ++i) {
            const glm::vec3     start(random(engine), random(engine), random(engine));
            const glm::vec3     target(random(engine), random(engine), random(engine));
            const OcclusionView view(glm::mat4(1), start);
            std::size_t         index = 0;
            const auto t = Reference(mesh, start, glm::dvec3(target) - glm::dvec3(start), index);
            Check(tree.IsVisible(view, target) == !(t > 0 && t < 1 - 1e-6), "Segment reference");
            Check(
                lazy.IsVisible(view, target) == !(t > 0 && t < 1 - 1e-6),
                "Deferred segment reference");
            const auto   unit     = glm::normalize(glm::dvec3(target - start));
            const auto   distance = Reference(mesh, start, unit, index);
            OcclusionHit hit;
            const bool   found = tree.Intersect(view, start, target - start, hit);
            Check(found == std::isfinite(distance), "Ray reference");
            OcclusionHit delayed;
            Check(
                lazy.Intersect(view, start, target - start, delayed) == found,
                "Deferred ray reference");
            if (found) {
                Check(
                    hit.triangle_ == index && std::abs(hit.distance_ - distance) < 1e-10,
                    "Closest triangle reference");
                Check(
                    delayed.triangle_ == index && std::abs(delayed.distance_ - distance) < 1e-10 &&
                        delayed.position_ == hit.position_ && delayed.normal_ == hit.normal_,
                    "Deferred closest triangle reference");
            }
        }
    }
}

/**
 * @brief Exercises parallel radix stripes, partial nodes and concurrent immutable traversal.
 * @throws std::exception For any failed classification or allocation.
 */
void CheckBatches() {
    /*
     * Odd dimensions leave a partial node and a partial query block. Rebuilding
     * the same arrays in different orders also tests capacity reuse.
     */
    Terrain                   mesh(161, 123);
    const auto                points = Targets(8195);
    std::vector<std::uint8_t> flags(points.size() / 3);
    const OcclusionView       view(glm::mat4(1), kEye);
    Occlusion                 tree(40000);
    const auto                reserved = tree.StorageBytes();
    for (bool shuffled : {false, true}) {
        if (shuffled) {
            mesh.Shuffle();
        }
        for (bool parallel : {false, true}) {
            tree.Build(
                mesh.vertices_.data(),
                mesh.vertices_.size() / 3,
                mesh.indices_.data(),
                mesh.indices_.size() / 3,
                parallel);
            Check(
                tree.Order() == (shuffled ? OcclusionOrder::MORTON : OcclusionOrder::INPUT),
                "Input locality detection");
            std::fill(flags.begin(), flags.end(), 42);
            tree.Visibility(view, points, flags, parallel);
            for (std::size_t i = 0; i < flags.size(); ++i) {
                Check(flags[i] == (i % 2 == 0), "Batch classification or output ordering");
            }
        }
    }

    /*
     * Move every vertex to a disjoint height range and preserve the Morton face ID
     * at a vertical ray. A stale bounding box or stale corner would miss this test.
     */
    const glm::vec3 origin(0.132f, 0.265f, 3);
    const glm::vec3 down(0, 0, -1);
    OcclusionHit    initial;
    Check(
        tree.Intersect(view, origin, down, initial) && tree.StorageBytes() == reserved,
        "Pre-refit ray or reserve");
    const auto count = mesh.indices_.size() / 3;
    const auto bytes = tree.StorageBytes();
    const auto refit = [&](std::size_t size) {
        tree.Build(
            mesh.vertices_.data(),
            mesh.vertices_.size() / 3,
            mesh.indices_.data(),
            size,
            true,
            OcclusionOrder::REFIT);
    };
    Reject([&] { refit(count - 1); });
    for (std::size_t i = 2; i < mesh.vertices_.size(); i += 3) {
        mesh.vertices_[i] += 1;
    }
    refit(count);
    OcclusionHit moved;
    Check(
        tree.Intersect(view, origin, down, moved) && moved.triangle_ == initial.triangle_ &&
            std::abs(moved.distance_ - initial.distance_ + 1) < 1e-6 &&
            tree.StorageBytes() == bytes,
        "Refit changed IDs, capacity or hit location");

    /*
     * The cached topology must survive rejected deformations. Keep a distinct
     * reference distance until an accepted vertex-only update moves every face.
     */
    const auto vertices = mesh.vertices_.size() / 3;
    Check(!tree.RefitVertices(mesh.vertices_.data(), vertices - 1), "Vertex count mismatch");
    Reject([&] { static_cast<void>(tree.RefitVertices(nullptr, vertices)); });
    const float last      = mesh.vertices_.back();
    mesh.vertices_.back() = std::numeric_limits<float>::infinity();
    Reject([&] { static_cast<void>(tree.RefitVertices(mesh.vertices_.data(), vertices)); });
    mesh.vertices_.back() = last;
    OcclusionHit after;
    Check(
        tree.Intersect(view, origin, down, after) && after.distance_ == moved.distance_,
        "Rejected deformation changed active mesh");
    for (std::size_t i = 2; i < mesh.vertices_.size(); i += 3) {
        mesh.vertices_[i] -= 0.5f;
    }
    Check(
        tree.RefitVertices(mesh.vertices_.data(), vertices) &&
            tree.Intersect(view, origin, down, after) && after.triangle_ == initial.triangle_ &&
            std::abs(after.distance_ - initial.distance_ + 0.5) < 1e-6 &&
            tree.StorageBytes() == bytes,
        "Vertex-only deformation lost the source permutation");
    refit(count);
    Check(
        tree.Intersect(view, origin, down, moved) && moved.triangle_ == after.triangle_ &&
            moved.distance_ == after.distance_,
        "Full refit after vertex-only deformation");
}

/**
 * @brief Compares interleaved sight lines against independent single-point queries.
 * @throws std::exception On a classification mismatch or invalid test geometry.
 */
void CheckInterleaved() {
    /*
     * Move the terrain behind the near plane. The first block rejects every
     * projected target, then short and long segments finish in different orders.
     */
    Terrain mesh(67, 49);
    mesh.Shuffle();
    Occlusion tree;
    tree.Build(
        mesh.vertices_.data(),
        mesh.vertices_.size() / 3,
        mesh.indices_.data(),
        mesh.indices_.size() / 3);
    const auto          model = glm::translate(glm::mat4(1), glm::vec3(0, 0, -2));
    const OcclusionView eye(model, glm::vec3(0));
    const OcclusionView perspective(model, glm::frustumRH_NO(-1.f, 1.f, -1.f, 1.f, 1.f, 8.f));
    const OcclusionView ortho(
        model, glm::orthoRH_ZO(-1.f, 1.f, -1.f, 1.f, 1.f, 8.f), OcclusionDepth::ZERO_TO_ONE);
    auto points = Targets(267);
    for (std::size_t i = 0; i < points.size() / 3; ++i) {
        if (i < 128 || i % 7 == 0) {
            points[3 * i + 2] = 1;
        } else if (i % 11 == 0) {
            points[3 * i] = std::numeric_limits<float>::quiet_NaN();
        } else if (i % 5 == 0) {
            std::fill_n(points.data() + 3 * i, 3, 0.f);
        } else {
            points[3 * i + 2] -= 2;
        }
    }

    /*
     * Cover every lane count near eight, a partial second block, and multiple
     * complete blocks. Sentinels expose missed writes to the output span.
     */
    for (const auto* view : {&eye, &perspective, &ortho}) {
        for (auto count : {7u, 8u, 9u, 129u, 136u, 263u, 264u, 265u, 267u}) {
            for (bool parallel : {false, true}) {
                std::vector<std::uint8_t> flags(count, 42);
                tree.Visibility(*view, {points.data(), 3 * count}, flags, parallel);
                for (std::size_t i = 0; i < count; ++i) {
                    const auto* p = points.data() + 3 * i;
                    Check(
                        flags[i] == tree.IsVisible(*view, {p[0], p[1], p[2]}),
                        "Interleaved point order or clipping mismatch");
                }
            }
        }
    }
}

/**
 * @brief Verifies snapshot ownership, query-triggered construction and reader publication.
 * @throws std::exception On invalid lazy state, query mismatch or lost ordering.
 */
void CheckLazy() {
    const OcclusionView view(glm::mat4(1), kEye);
    const OcclusionView clipped(glm::mat4(1), glm::frustumRH_NO(-1.f, 1.f, -1.f, 1.f, 1.f, 8.f));
    const auto          points = Targets(259);
    const glm::vec3     down(0, 0, -1);
    Occlusion           tree;
    Occlusion           reference;
    OcclusionHit        hit;
    Terrain             mesh(161, 123);
    const auto          count    = mesh.indices_.size() / 3;
    const auto          vertices = mesh.vertices_.size() / 3;
    const auto          submit   = [&](bool parallel, OcclusionOrder order = OcclusionOrder::AUTO) {
        tree.Build(
            mesh.vertices_.data(),
            vertices,
            mesh.indices_.data(),
            count,
            parallel,
            order,
            OcclusionBuildMode::LAZY);
        Check(
            tree.IsBuildPending() && tree.TriangleCount() == count && tree.BuiltNodeCount() == 0 &&
                tree.TotalNodeCount() == reference.TotalNodeCount(),
            "Lazy tree built on submit");
    };
    for (bool shuffled : {false, true}) {
        if (shuffled) {
            mesh.Shuffle();
        }
        reference.Build(mesh.vertices_.data(), vertices, mesh.indices_.data(), count);
        OcclusionHit expected;
        Check(reference.Intersect(view, kEye, down, expected), "Missing reference hit");
        for (bool parallel : {false, true}) {
            /*
             * Neither an empty batch nor a rejected query should consume the pending tree.
             * A rejected replacement must preserve the submitted snapshot.
             */
            submit(parallel);
            tree.Visibility(view, {}, {});
            std::array<std::uint8_t, 2> flags{42, 42};
            const float                 outside[] = {0, 0, 2, 0, 0, -10};
            tree.Visibility(clipped, outside, flags, parallel);
            Check(
                !flags[0] && !flags[1] && tree.IsVisible(view, kEye) &&
                    !tree.IsVisible(clipped, {0, 0, 1}) && !tree.Intersect(view, kEye, {}, hit) &&
                    tree.IsBuildPending(),
                "Invalid or clipped query built a hierarchy");
            const auto index      = mesh.indices_.front();
            mesh.indices_.front() = static_cast<std::uint32_t>(vertices);
            Reject([&] { submit(parallel); });
            mesh.indices_.front() = index;
            Check(tree.IsBuildPending(), "Rejected build lost pending state");
            Check(
                !tree.Intersect(view, {3, 4, 2}, down, hit) && tree.BuiltNodeCount() == 1,
                "A root miss visited a child node");
            submit(parallel);
            Check(
                !tree.IsVisible(view, {0, 0, -1}) && !tree.IsBuildPending(),
                "Single target did not trigger the pending build");
            const auto single = tree.BuiltNodeCount();
            Check(
                single > 1 && single < tree.TotalNodeCount() && !tree.IsVisible(view, {0, 0, -1}) &&
                    tree.BuiltNodeCount() == single,
                "A single point built unrelated subtrees or rebuilt an active path");

            /*
             * A mixed batch consumes its accepted suffix and preserves byte order.
             * An updated snapshot must still delay all spatial sorting until queried.
             */
            Check(
                tree.RefitVertices(mesh.vertices_.data(), vertices, parallel) &&
                    tree.IsBuildPending() && tree.BuiltNodeCount() == 0,
                "Retained stale nodes after a lazy refit");
            submit(parallel);
            Check(
                tree.RefitVertices(mesh.vertices_.data(), vertices, parallel) &&
                    tree.IsBuildPending(),
                "Pending deformation forced a build");
            std::vector<std::uint8_t> result(points.size() / 3);
            tree.Visibility(view, points, result, parallel);
            for (std::size_t i = 0; i < result.size(); ++i) {
                Check(result[i] == (i % 2 == 0), "Deferred batch output changed");
            }
            Check(
                !tree.IsBuildPending() && tree.StorageBytes() == reference.StorageBytes(),
                "Deferred batch grew its geometry");
            const auto expanded = tree.BuiltNodeCount();
            tree.Visibility(view, points, result, !parallel);
            Check(
                expanded > single && expanded < tree.TotalNodeCount() &&
                    expanded == tree.BuiltNodeCount(),
                "Repeated batch did not reuse subtrees");
            submit(parallel, OcclusionOrder::REFIT);
            Check(
                tree.Intersect(view, kEye, down, hit) && hit.triangle_ == expected.triangle_ &&
                    hit.position_ == expected.position_ && !tree.IsBuildPending(),
                "Lazy picking refit");
        }

        /*
         * The source vectors are destroyed before concurrent first use. Independent
         * picking and visibility readers must observe exactly the same published mesh.
         */
        {
            auto copy = mesh;
            tree.Build(
                copy.vertices_.data(),
                vertices,
                copy.indices_.data(),
                count,
                true,
                OcclusionOrder::AUTO,
                OcclusionBuildMode::LAZY);
        }
        std::array<std::thread, 8> readers;
        std::array<bool, 8>        passed{};
        std::latch                 ready(readers.size());
        for (std::size_t i = 0; i < readers.size(); ++i) {
            readers[i] = std::thread([&, i] {
                ready.arrive_and_wait();
                if (i % 3 == 0) {
                    OcclusionHit pick;
                    passed[i] = tree.Intersect(view, kEye, down, pick) &&
                                pick.triangle_ == expected.triangle_ &&
                                pick.position_ == expected.position_;
                } else if (i % 3 == 1) {
                    passed[i] = !tree.IsVisible(view, {0, 0, -1});
                } else {
                    std::array<std::uint8_t, 259> result;
                    tree.Visibility(view, points, result);
                    passed[i] = true;
                    for (std::size_t j = 0; j < result.size(); ++j) {
                        passed[i] &= result[j] == (j % 2 == 0);
                    }
                }
            });
        }
        for (auto& reader : readers) {
            reader.join();
        }
        Check(
            std::all_of(passed.begin(), passed.end(), [](bool ok) { return ok; }),
            "Concurrent lazy publication");
    }

    /*
     * Queue all available workers behind a first-use reader. The caller must be
     * able to finish the deferred sort and root setup without waiting for them.
     */
    const auto workers = Base::Concurrency();
    if (workers > 1) {
        submit(true);
        std::latch      occupied(workers);
        std::latch      release(1);
        Base::TaskGroup tasks;
        for (int i = 0; i < workers; ++i) {
            tasks.Run([&] {
                occupied.count_down();
                release.wait();
            });
        }
        occupied.wait();
        const bool blocked = !tree.IsVisible(view, {0, 0, -1});
        release.count_down();
        tasks.Wait();
        Check(blocked, "First use with a saturated worker queue");
    }

    /*
     * Expanded snapshots must sort their corner words without a retained vertex table.
     */
    const float         xyz[] = {-1, -1, 0, 1, -1, 0, 0, 1, 0, -1, -1, 1, 1, -1, 1, 0, 1, 1};
    const std::uint32_t ids[] = {3, 4, 5, 0, 1, 2};
    tree.Build(xyz, 6, ids, 2, true, OcclusionOrder::MORTON, OcclusionBuildMode::LAZY);
    Check(
        tree.Intersect(view, kEye, down, hit) && hit.triangle_ == 0 && hit.position_.z == 1,
        "Deferred expanded face order");
    submit(true);
    submit(false, OcclusionOrder::REFIT);
    Check(tree.Intersect(view, kEye, down, hit), "Replacement of unbuilt permutation");
    submit(true);
    tree.Build(nullptr, 0, nullptr, 0);
    Check(
        !tree.IsBuildPending() && tree.TotalNodeCount() == 0 && tree.BuiltNodeCount() == 0 &&
            tree.IsVisible(view, {0, 0, -1}),
        "Pending clear");
}

/**
 * @brief Tests shared-to-inline transitions, partial tiles and source IDs after a permutation.
 * @throws std::exception On allocation failure, stale bounds or an invalid accepted mesh.
 */
void CheckLayouts() {
    /*
     * A final partial tile and uneven leaves exercise every tail size across
     * several level boundaries. Keep the last referenced vertex at the buffer end.
     */
    const OcclusionView view;
    const glm::vec3     down(0, 0, -1);
    Occlusion           tree;
    for (auto count : {15u, 16u, 17u, 63u, 64u, 65u, 4095u, 4096u, 4097u, 16385u}) {
        std::vector<float>         vertices(6 * (count + 1));
        std::vector<std::uint32_t> faces(3 * count);
        vertices[0] = 0;
        vertices[1] = 1;
        for (std::uint32_t i = 0; i <= count; ++i) {
            vertices[3 * (i + 1)] = static_cast<float>(i);
            if (i < count) {
                const auto source     = count - i - 1;
                faces[3 * source]     = 0;
                faces[3 * source + 1] = i + 1;
                faces[3 * source + 2] = i + 2;
            }
        }

        /*
         * The same face ordinals must be recoverable after either layout change.
         * Additional unused positions may be nonfinite and are never dereferenced.
         */
        vertices.back() = std::numeric_limits<float>::quiet_NaN();
        const glm::vec3 eye((count - 0.5f) * 0.75f, 0.25f, 2);
        const auto      verify = [&] {
            OcclusionHit hit;
            Check(
                tree.Intersect(view, eye, down, hit) && hit.triangle_ == 0 &&
                    std::abs(hit.distance_ - 2) < 1e-12,
                "Last leaf, tie or original face number");
        };
        tree.Build(
            vertices.data(),
            count + 2,
            faces.data(),
            count,
            true,
            OcclusionOrder::MORTON,
            OcclusionBuildMode::LAZY);
        verify();
        tree.Build(vertices.data(), count + 2, faces.data(), count, true, OcclusionOrder::MORTON);
        verify();
        tree.Build(
            vertices.data(), vertices.size() / 3, faces.data(), count, true, OcclusionOrder::REFIT);
        Check(
            !tree.RefitVertices(vertices.data(), vertices.size() / 3),
            "Inline layout retained indices");
        verify();
        tree.Build(vertices.data(), count + 2, faces.data(), count, true, OcclusionOrder::REFIT);
        verify();
        Check(tree.RefitVertices(vertices.data(), count + 2, false), "Shared layout lost indices");
        verify();
    }

    /*
     * The XY projection collapses for a valid vertical face. Only a genuinely
     * collinear replacement may be rejected by projected-area validation.
     */
    float               vertical[] = {0, 0, 0, 0, 1, 0, 0, 0, 1};
    const std::uint32_t ids[]      = {0, 1, 2};
    tree.Build(vertical, 3, ids, 1);
    OcclusionHit hit;
    Check(
        tree.Intersect(view, {2, 0.25f, 0.25f}, {-1, 0, 0}, hit) && hit.distance_ == 2,
        "Vertical face rejected");
    vertical[7] = 2;
    vertical[8] = 0;
    Reject([&] { tree.Build(vertical, 3, ids, 1); });
}

}

/**
 * @brief Runs deterministic regression cases with release assertions enabled by explicit checks.
 * @return Zero after all tests pass, one for a failed contract or unexpected exception.
 */
int main() {
    try {
        CheckArena();
        CheckBoundaries();
        CheckInstance();
        CheckFrustum();
        CheckReference();
        CheckBatches();
        CheckInterleaved();
        CheckLazy();
        CheckLayouts();
        std::puts("Occlusion tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
