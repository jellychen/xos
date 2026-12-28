/**
 * @file mirror-tests.cc
 * @brief Check a local reflection against Blender's bisected asymmetric box.
 */
#include "app/sr3d/model/mirror.h"
#include "components/nerion/scene/geometry.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <unordered_map>

using namespace XOS::Sr3d::Detail;

namespace {

/**
 * @brief Construct an off-center closed solid with a distinct half width on each side.
 * @return Box in local millimeters, in the same order as the reference fixture.
 */
std::shared_ptr<Cage> Box() {
    auto box = std::make_shared<Cage>();
    for (float z : {-2.f, 3.f}) {
        for (float y : {-4.f, 5.f}) {
            for (float x : {-6.f, 7.f}) {
                box->points_.emplace_back(x, y, z);
            }
        }
    }
    box->corners_ = {0, 2, 3, 1, 4, 5, 7, 6, 0, 1, 5, 4, 1, 3, 7, 5, 3, 2, 6, 7, 2, 0, 4, 6};
    box->offsets_ = {0, 4, 8, 12, 16, 20, 24};
    return box;
}

/**
 * @brief Require exactly two oppositely directed uses of every edge, including the seam.
 * @param cage Applied control mesh.
 * @param axis Local reflection axis.
 * @param level Number of Catmull-Clark refinements.
 */
void CheckClosed(const Cage& cage, int axis, int level) {
    std::unordered_map<std::uint64_t, std::array<int, 2>> uses;
    for (size_t i = 1; i < cage.offsets_.size(); ++i) {
        auto face = cage.Face(i - 1);
        auto prev = face.back();
        for (const auto id : face) {
            ++uses[EdgeId(prev, id)][prev < id];
            prev = id;
        }
    }
    const auto seam = std::count_if(cage.points_.begin(), cage.points_.end(),
                                    [axis](auto p) { return std::abs(p[axis]) < 1.e-5f; });
    const auto scale = size_t(1) << (2 * level);
    if (seam != (4 << level) || uses.size() != 20 * scale ||
        cage.points_.size() != 10 * scale + 2 || cage.offsets_.size() != 10 * scale + 1 ||
        std::any_of(uses.begin(), uses.end(), [](const auto& pair) {
            return pair.second != std::array{1, 1};
        })) {
        throw std::runtime_error("Open, doubled or flipped mirror seam");
    }
}

/**
 * @brief Verify both directions on all three planes before and after subdivision.
 * @param box Immutable reference geometry.
 * @param level Number of live subdivision steps after the reflection.
 */
void CheckAxes(const std::shared_ptr<const Cage>& box, int level) {
    using Clock = std::chrono::steady_clock;
    std::array<double, 60> timings{};
    for (int i = 0; i < 66; ++i) {
        const int  axis = i % 3;
        const bool keep = i % 2 == 0;
        const auto start = Clock::now();
        const auto result = EvaluateMesh(box, {.action_ = MeshAction::MIRROR,
                                               .axis_ = axis,
                                               .positive_ = keep,
                                               .tolerance_ = .001f,
                                               .level_ = level});
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
        if (!result || result->level_ != level || !result->display_) {
            throw std::runtime_error("Missing local mirror display");
        }
        if (i >= 6) {
            timings[i - 6] = elapsed.count();
            continue;
        }
        const auto width = keep ? std::array{14.f, 10.f, 6.f} : std::array{12.f, 8.f, 4.f};
        auto spans       = std::array{13.f, 9.f, 5.f};
        spans[axis]      = width[axis];
        for (int k = 0; k < 3; ++k) {
            // Blender 5.1.2, Bisect + Merge, Subdivision Surface with Limit Surface off.
            const float ratio = level != 2 ? 1.f : k == axis ? 541.f / 576.f : 15.f / 16.f;
            if (std::abs(result->size_[k] - spans[k] * ratio) > .0001f) {
                std::cerr << "Mirror span " << axis << ' ' << k << ' ' << level << ' '
                          << result->size_[k] << ' ' << spans[k] * ratio << std::endl;
                throw std::runtime_error("Unexpected mirror extent");
            }
        }
        CheckClosed(*result->cage_, axis, 0);
        if (level) {
            auto applied = EvaluateMesh(result->cage_,
                                        {.action_ = MeshAction::APPLY, .level_ = level});
            if (!applied) {
                throw std::runtime_error("Missing applied mirror subdivision");
            }
            CheckClosed(*applied->cage_, axis, level);
        }
    }
    std::sort(timings.begin(), timings.end());
    std::cout << "Mirror evaluation L" << level << " p95 ms " << timings[56] << std::endl;
}
}

/** @brief Reject stale picks and preserve tangential movement at a welded seam. */
void CheckMirror() {
    auto box = Box();
    for (int level = 0; level <= 2; ++level) {
        CheckAxes(box, level);
    }
    MeshRequest request{.action_ = MeshAction::MIRROR, .tolerance_ = MirrorDistance(2)};
    for (auto& p : box->points_) {
        if (p.x < 0) {
            p.x = .00075f;
        }
    }
    auto welded = EvaluateMesh(box, request);
    if (!welded) {
        throw std::runtime_error("Near-plane cap rejected");
    }
    CheckClosed(*welded->cage_, 0, 0);
    glm::mat4 move(1);
    move[3] = {-9, 1, 2, 1};
    const std::array<unsigned, 2> ids{0, 1};
    auto moved = MirrorTransform(*box, ids, move, request);
    if (!moved || moved->points_[0] != glm::vec3(0, -3, 0) ||
        moved->points_[1] != glm::vec3(0, -3, 0) || box->points_[1].x != 7 ||
        MirrorTransform(*box, std::array<unsigned, 1>{9}, move, request)) {
        throw std::runtime_error("Seam clipped the wrong component or mutated the source");
    }
    request.positive_ = false;
    if (EvaluateMesh(box, request)) {
        throw std::runtime_error("Empty source side should never replace the document");
    }
}
