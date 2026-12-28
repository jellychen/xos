/**
 * @file remesh-tests.cc
 * @brief Validate real quadrangulation, nonuniform placement and rollback boundaries.
 */
#include "app/sr3d/model/remesh-preview.h"

#include "app/sr3d/model/project-part.h"
#include "app/sr3d/model/sculpt.h"
#include "app/sr3d/model/topology.h"
#include "components/nerion/scene/geometry.h"
#include "components/turbo-shape/surface/mesh.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace XOS::Sr3d::Detail;

/**
 * @brief Require an invariant even under a release build.
 * @param valid Condition to check.
 * @param message Failure message including the operation under test.
 */
void Check(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Triangulate a closed cube in the same orientation as the primitive importer.
 * @return A fresh indexed surface with an asymmetric local origin.
 */
std::shared_ptr<Cage> MakeSource() {
    auto cage = std::make_shared<Cage>();
    cage->points_ = {{-9, -10, -10}, {11, -10, -10}, {11, 10, -10}, {-9, 10, -10},
                     {-9, -10, 10}, {11, -10, 10}, {11, 10, 10}, {-9, 10, 10}};
    cage->corners_ = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                      1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
    for (unsigned i = 3; i <= cage->corners_.size(); i += 3) {
        cage->offsets_.push_back(i);
    }
    return cage;
}

/**
 * @brief Verify polygon boundaries, local-space placement and editing after preview.
 * @param part Original geometry with world placement.
 */
void CheckQuad(const ProjectPart& part) {
    const auto result = RemeshObject(part, {});
    Check(result.status_ == XOS::TS::QuadStatus::SUCCESS && result.water_, "quad acceptance");
    Check(result.candidate_ && result.comparison_, "missing comparison buffers");
    const auto& data = *result.comparison_;
    const auto& mesh = *result.candidate_;
    Check(data.original_ == 12 && data.result_ > 0, "source and output counts");
    Check(mesh.cage_->offsets_.size() == data.result_ + 1, "lost polygon boundaries");
    for (std::size_t i = 0; i < data.result_; ++i) {
        Check(mesh.cage_->Face(i).size() == 4, "display diagonals leaked into editable topology");
    }
    Check(data.before_->Indices().size() == 36, "source triangle edge count");
    Check(data.after_->Indices().size() == data.result_ * 4, "quad wires contain diagonals");
    Check(data.candidate_->Indices().size() == data.result_ * 6, "bad render triangulation");
    Check(std::abs(mesh.center_.x - 1) < .01f, "origin drifted");
    for (const auto extent : mesh.size_) {
        Check(std::abs(extent - 20) < .01f, "world scale baked twice");
    }
    const auto refined = EvaluateMesh(mesh.cage_, {.level_ = 1});
    Check(refined && refined->display_->Indices().size() == data.result_ * 24,
          "reconstructed topology cannot subdivide");
}

/**
 * @brief Check that masks, color and face sets survive a change in vertex layout.
 */
void CheckChannels() {
    auto source = MakeSource();
    auto mesh   = SculptSurface(*source);
    Check(bool(mesh), "source channel mesh");
    auto mask   = mesh->AddVertexProperty<float>("v:sculpt:mask", .375f);
    auto paint  = mesh->AddVertexProperty<glm::vec3>("v:topo:color", glm::vec3(.75f));
    auto groups = mesh->AddFaceProperty<int>("f:sculpt:set", 4);
    Check(mask && paint && groups, "channel fixture");
    source->channels_ = mesh;
    ProjectPart part;
    part.cage_ = source;
    for (const bool voxel : {false, true}) {
        const auto result = RemeshObject(part, {.voxel_ = voxel});
        Check(result.candidate_ && result.candidate_->sculpt_, "missing transferred mesh");
        const auto& target = *result.candidate_->sculpt_;
        const auto weights = target.GetVertexProperty<float>("v:sculpt:mask");
        const auto colors  = target.GetVertexProperty<glm::vec3>("v:topo:color");
        const auto sets    = target.GetFaceProperty<int>("f:sculpt:set");
        Check(weights && colors && sets, "missing channel");
        for (auto vertex : target.Vertices()) {
            Check(std::abs(weights[vertex] - .375f) < 1e-5f, "mask transfer");
            Check(glm::length(colors[vertex] - glm::vec3(.75f)) < 1e-5f, "paint transfer");
        }
        for (auto face : target.Faces()) {
            Check(sets[face] == 4, "face set transfer");
            Check(voxel || target.Valence(face) == 4, "channel transfer lost quads");
        }
    }
}

}

/**
 * @brief Run both remesh paths without a window or external files.
 * @return Zero on success.
 */
int main() {
    ProjectPart source;
    source.cage_ = MakeSource();
    CheckQuad(source);
    CheckChannels();
    const auto bounded = RemeshObject(source, {.limit_ = 48});
    Check(bounded.comparison_ && bounded.comparison_->result_ <= 48, "face limit");
    source.generator_ = Primitive{};
    Check(!RemeshObject(source, {}).candidate_, "parametric source changed");
    source.generator_.reset();
    source.world_[0].x = 0;
    Check(!RemeshObject(source, {}).candidate_, "singular transform accepted");
    source.world_[0].x = -1.5f;
    source.world_[1].y = 2.f;
    source.world_[3]   = {1e7f, -2e7f, 1e7f, 1.f};
    CheckQuad(source);
    const auto low = RemeshObject(source, {.limit_ = 1});
    Check(!low.candidate_ && !low.comparison_, "over-budget result escaped");
    const auto voxel = RemeshObject(source, {.voxel_ = true, .spacing_ = 2.f});
    Check(voxel.candidate_ && voxel.comparison_ && voxel.water_ && voxel.spacing_ >= 2.f,
          "voxel reconstruction failed");
    auto open = MakeSource();
    open->corners_.resize(33);
    open->offsets_.pop_back();
    source.cage_ = open;
    const auto rejected = RemeshObject(source, {});
    Check(!rejected.candidate_ && !rejected.comparison_, "open mesh accepted by solid solver");
    Check(open->corners_.size() == 33 && open->points_.size() == 8, "failure modified source");
    source.cage_ = MakeSource();
    std::stop_source stop;
    stop.request_stop();
    Check(!RemeshObject(source, {}, stop.get_token()).candidate_, "cancelled quad published");
    Check(!RemeshObject(source, {.voxel_ = true}, stop.get_token()).candidate_,
          "cancelled voxel published");
    source.locked_ = true;
    Check(!RemeshObject(source, {}).candidate_, "locked object changed");
    std::cout << "Sr3D remesh checks passed\n";
}
