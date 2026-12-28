/**
 * @file rig-test.cc
 * @brief Exercises the binding workflow and independent topology and animation invariants.
 */

#include "rig/rig.h"
#include "soup/doctor/doctor.h"
#include "soup/embedded/shapes.h"
#ifdef TS_HAS_SURFACE
#include "surface/operator/edge/op.h"
#include "surface/operator/edge/op-ringcut-context.h"
#include "surface/operator/face/knife.h"
#include "surface/operator/face/op.h"
#include "surface/operator/face/op-extrude-context.h"
#include "surface/operator/vertex/op.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <numbers>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Rig;

/**
 * @brief Fails tests in release builds as well as debug builds.
 * @param valid Required invariant.
 * @param site Calling line.
 * @throws std::runtime_error If an invariant is violated.
 */
void Check(bool valid, std::source_location site = std::source_location::current()) {
    if (!valid) {
        std::fprintf(stderr, "Rig regression at %s:%u\n", site.file_name(), site.line());
        throw std::runtime_error("rig invariant failed");
    }
}

/**
 * @brief Requires publication or reports the failing correspondence.
 * @param result Operation outcome.
 * @param site Calling line.
 * @throws std::runtime_error On an unexpected error.
 */
void Check(Result result, std::source_location site = std::source_location::current()) {
    if (!result) {
        std::fprintf(
            stderr,
            "status %d vertex %u distance %.9g\n",
            int(result.status_),
            result.vertex_,
            result.distance_);
        Check(false, site);
    }
}

/**
 * @brief Produces the same two-bone rest frame used in the independent elbow probe.
 * @return Parent and child pointing along local +Y.
 */
std::array<Bone, 2> Bones() {
    return {
        {{"Base"}, {"Tip", {0, 1, 0}, {0, 2, 0}, 0}}
    };
}

/**
 * @brief Creates a capped polygon cylinder with distinct face-corner UVs.
 * @param sides Number of vertices around the axis.
 * @param rings Axial ring count including both endpoints.
 * @return Fresh closed soup with one color per logical vertex.
 */
Soup Cylinder(uint32_t sides = 12, uint32_t rings = 9) {
    const uint32_t vertices = rings * sides, quads = (rings - 1) * sides;
    const uint32_t corners = quads * 4 + 2 * sides;
    Soup           mesh(vertices, 0, vertices, vertices, 0, corners, 0, quads + 2, corners);
    const auto     ids = mesh.FacesIndices().View();
    for (uint32_t v = 0; v < vertices; ++v) {
        const double theta             = 2 * std::numbers::pi * (v % sides) / sides;
        const float  y                 = 2.f * (v / sides) / (rings - 1);
        mesh.Vertices().Data()[v]      = {0.18 * std::cos(theta), y, 0.18 * std::sin(theta)};
        mesh.VerticesColor().Data()[v] = {y * 0.5f, 1, 0};
        mesh.VerticesUv().Data()[v]    = {float(v % sides) / sides, y * 0.5f};
        if (v < quads) {
            const auto                    next = v % sides + 1 == sides ? v + 1 - sides : v + 1;
            const std::array<uint32_t, 4> face{v, v + sides, next + sides, next};
            std::ranges::copy(face, ids.begin() + 4 * v);
            mesh.FacesVerticesCount().Data()[v] = 4;
        }
    }
    for (uint32_t j = 0; j < sides; ++j) {
        ids[4 * quads + j]         = j;
        ids[4 * quads + sides + j] = vertices - 1 - j;
    }
    mesh.FacesVerticesCount().Data()[quads]     = sides;
    mesh.FacesVerticesCount().Data()[quads + 1] = sides;
    for (uint32_t i = 0; i < corners; ++i) {
        mesh.FacesVerticesUv().Data()[i] = {float(i), float(ids[i])};
    }
    return mesh;
}

// Two valid closed solids intersect each other. They must remain separate
// objects for weights, inspection, posing, cancellation and undo.
void IndependentObjects() {
    auto       one     = Cylinder(12, 5);
    const auto n       = one.Vertices().Count();
    const auto faces   = one.FacesVerticesCount().Count();
    const auto corners = one.FacesIndices().Count();
    Soup       group(2 * n, 0, 0, 0, 0, 2 * corners, 2 * faces, 2 * faces, 0);
    size_t     offset = 0;
    for (size_t part = 0; part < 2; ++part) {
        for (size_t i = 0; i < n; ++i) {
            group.Vertices().Data()[part * n + i] =
                one.Vertices().Data()[i] + glm::vec3(.11f, .05f, 0) * float(part);
        }
        for (size_t i = 0; i < corners; ++i) {
            group.FacesIndices().Data()[part * corners + i] =
                uint32_t(one.FacesIndices().Data()[i] + part * n);
        }
        for (size_t i = 0; i < faces; ++i) {
            auto count = one.FacesVerticesCount().Data()[i];
            group.FacesVerticesStart().Data()[part * faces + i] = uint32_t(offset);
            group.FacesVerticesCount().Data()[part * faces + i] = count;
            offset += count;
        }
    }
    Session                     rig;
    const std::array<size_t, 2> ends{n, 2 * n};
    Check(!SoupDoctor::Inspect(group).IsClean());
    Check(rig.Bind(group, Bones()).status_ == Status::UNSAFE_MESH);
    Check(rig.BindObjects(group, ends, Bones()));
    Check(!rig.Bake() && rig.InspectWeights(4).unweighted_.empty());
    Session alone;
    Check(alone.Bind(one, Bones()));
    for (uint32_t i = 0; i < n; ++i) {
        auto a = alone.GetWeights(i), b = rig.GetWeights(i);
        Check(a.size() == b.size());
        for (size_t j = 0; j < a.size(); ++j) {
            Check(a[j].bone_ == b[j].bone_ && std::abs(a[j].weight_ - b[j].weight_) < 1.e-9);
        }
    }
    const std::array<uint32_t, 4> selection{uint32_t(n + 3), 8, uint32_t(n + 6), 4};
    Check(rig.RefreshWeights(selection));
    const auto snapshot = rig.TakeSnapshot();
    const auto frame    = rig.Preview();
    Pose       p;
    p.translation_.x = .2;
    Check(rig.BeginEdit());
    Check(rig.SetPose(0, p));
    Check(rig.Preview() != frame);
    rig.CancelEdit();
    Check(rig.TakeSnapshot() == snapshot && rig.Preview() == frame);
    Check(rig.SetPose(0, p));
    Check(rig.Undo() && rig.Redo());
    const auto valid   = rig.TakeSnapshot();
    const auto preview = rig.Preview();
    const auto history = rig.UndoCount();
    Check(!rig.BindObjects(group, std::array<size_t, 2>{n - 1, 2 * n}, Bones()));
    Check(!rig.BindObjects(group, std::array<size_t, 2>{n, 2 * n - 1}, Bones()));
    auto damaged                      = group.Duplicate();
    damaged->FacesIndices().Data()[0] = uint32_t(n);
    Check(!rig.BindObjects(*damaged, ends, Bones()));
    damaged                       = group.Duplicate();
    damaged->Vertices().Data()[0] = damaged->Vertices().Data()[1];
    Check(!rig.BindObjects(*damaged, ends, Bones()));
    Check(rig.TakeSnapshot() == valid && rig.Preview() == preview && rig.UndoCount() == history);
}

/**
 * @brief Reads an influence from a borrowed sparse row.
 * @param rig Bound test session.
 * @param vertex Logical vertex.
 * @param bone Bone to inspect.
 * @return Zero when absent.
 */
double Contribution(const Session& rig, uint32_t vertex, BoneId bone = 1) {
    for (const auto& entry : rig.GetWeights(vertex)) {
        if (entry.bone_ == bone) {
            return entry.weight_;
        }
    }
    return 0;
}

/**
 * @brief Assigns an analytical gradient across the elbow.
 * @param mesh Rest cylinder.
 * @return Normalized per-vertex weights including explicit zeros.
 */
std::vector<Weights> Gradient(const Soup& mesh) {
    std::vector<Weights> rows;
    for (const auto& p : mesh.Vertices().View()) {
        const double tip = std::clamp(double(p.y) - 0.5, 0.0, 1.0);
        rows.push_back({
            {0, 1 - tip},
            {1,     tip}
        });
    }
    return rows;
}

/**
 * @brief Compares every deformed vertex with the native Armature modifier.
 * @param path Output of the optional skin capture in rig-blender.py.
 */
void CompareSkin(const char* path) {
    std::ifstream file(path);
    Check(file.is_open());
    const auto mesh = Cylinder();
    for (int dual : {0, 1}) {
        Session rig;
        Check(rig.Bind(mesh, Bones(), Gradient(mesh)));
        Check(rig.SetSkinning(dual ? Skinning::DUAL_QUATERNION : Skinning::LINEAR));
        double maximum = 0;
        for (int i = 0; i < 64; ++i) {
            int mode, index;
            file >> mode >> index;
            Check(file && mode == dual && index == i);
            for (BoneId bone : {0, 1}) {
                Pose  pose;
                auto& r = pose.rotation_;
                file >> r.x >> r.y >> r.z;
                Check(file.good());
                Check(rig.SetPose(bone, pose));
            }
            for (const auto& p : rig.Preview()->Vertices().View()) {
                glm::dvec3 expected;
                file >> expected.x >> expected.y >> expected.z;
                Check(!file.fail());
                const double error = glm::distance(glm::dvec3(p), expected);
                Check(error < 3e-6);
                maximum = std::max(maximum, error);
            }
        }
        std::printf(
            "Blender skin %s: %zu vertices, maximum error %.9g\n",
            dual ? "DQ" : "linear",
            64 * mesh.Vertices().Count(),
            maximum);
    }
    Check((file >> std::ws).eof());
}

/**
 * @brief Measures candy-wrapper collapse, validates mode transitions and checks rollback.
 */
void Twist() {
    Session    rig;
    const auto mesh = Cylinder(24, 33);
    Check(rig.Bind(mesh, Bones(), Gradient(mesh)));
    Check(rig.GetSkinning() == Skinning::LINEAR);
    Pose pose;
    pose.rotation_.y = std::numbers::pi / 2;
    Check(rig.SetPose(1, pose));
    const size_t middle = 16 * 24;
    const auto   radius = [&]() {
        const auto p = rig.Preview()->GetPosition(middle);
        return std::hypot(double(p.x), double(p.z)) / mesh.GetPosition(middle).x;
    };
    Check(std::abs(radius() - std::sqrt(0.5)) < 1e-6);
    Check(rig.SetSkinning(Skinning::DUAL_QUATERNION));
    Check(std::abs(radius() - 1) < 1e-6);
    Check(rig.Undo() && rig.GetSkinning() == Skinning::LINEAR);
    Check(std::abs(radius() - std::sqrt(0.5)) < 1e-6);
    Check(rig.Redo() && rig.GetSkinning() == Skinning::DUAL_QUATERNION);
    const auto saved = rig.TakeSnapshot();
    Check(!rig.SetSkinning(static_cast<Skinning>(99)) && rig.TakeSnapshot() == saved);

    /*
     * An independent circle test detects collapse and unexpected changes in the
     * twist direction, including negative angles and nearly opposite rotations.
     */
    double maximum = 0;
    for (int step = -180; step <= 180; ++step) {
        pose.rotation_.y = glm::radians(double(step));
        Check(rig.SetPose(1, pose));
        const auto shown = rig.Preview();
        for (uint32_t i = 0; i < mesh.Vertices().Count(); ++i) {
            const glm::dvec3 p(mesh.GetPosition(i));
            const double     w    = std::clamp(p.y - 0.5, 0.0, 1.0);
            const double     half = pose.rotation_.y / 2;
            const double     turn = 2 * std::atan2(w * std::sin(half), 1 - w + w * std::cos(half));
            const glm::dvec3 expected(
                p.x * std::cos(turn) + p.z * std::sin(turn),
                p.y,
                p.z * std::cos(turn) - p.x * std::sin(turn));
            const double error = glm::distance(expected, glm::dvec3(shown->GetPosition(i)));
            Check(error < 1e-6);
            maximum = std::max(maximum, error);
        }
    }
    std::printf(
        "DQ twist %zu vertices, maximum error %.9g\n", 361 * mesh.Vertices().Count(), maximum);
    const auto valid   = rig.TakeSnapshot();
    const auto preview = rig.Preview();
    Check(rig.SetSkinning(Skinning::LINEAR).status_ == Status::UNSAFE_MESH);
    Check(rig.TakeSnapshot() == valid && rig.Preview() == preview);
    Check(rig.Rollback(saved) && std::abs(radius() - 1) < 1e-6);

    /*
     * Pure positive stretch has a closed form, including its displaced pivot.
     */
    pose        = {};
    pose.scale_ = {1.3, 1.1, 0.8};
    Check(rig.SetPose(1, pose));
    for (uint32_t i = 0; i < mesh.Vertices().Count(); ++i) {
        const glm::dvec3 p(mesh.GetPosition(i));
        const auto       pivot    = glm::dvec3(0, 1, 0);
        const auto       scaled   = pivot + (p - pivot) * pose.scale_;
        const auto       expected = glm::mix(p, scaled, std::clamp(p.y - 0.5, 0.0, 1.0));
        Check(glm::distance(expected, glm::dvec3(rig.Preview()->GetPosition(i))) < 1e-6);
    }
}

/**
 * @brief Exercises matched switches and re-keying on a closed skin with a pose correction.
 */
void MatchSkin() {
    const auto mesh = Cylinder(16, 17);
    for (const auto mode : {Skinning::LINEAR, Skinning::DUAL_QUATERNION}) {
        Session rig;
        Check(rig.Bind(mesh, Bones(), Gradient(mesh)));
        Check(rig.SetSkinning(mode));
        IKConstraint limb;
        limb.root_             = 0;
        limb.target_.pole_     = glm::dvec3(1, 0, 0);
        limb.target_.position_ = {0, 1.65, 0};
        limb.target_.roll_     = {0.12, -0.17};
        Check(rig.SetIK(1, limb));
        const auto             source = rig.Preview()->Vertices().View();
        std::vector<glm::vec3> corrected(source.begin(), source.end());
        for (auto& p : corrected) {
            p.z += 0.004f;
        }
        Check(rig.SetCorrective(1, corrected, 0.2));
        const auto original = rig.TakeSnapshot();
        const auto check    = [&]() {
            const auto shown = rig.Preview();
            Check(shown->IsManifoldSurface(true) && SoupDoctor::Inspect(*shown).IsClean());
            for (uint32_t i = 0; i < corrected.size(); ++i) {
                Check(glm::distance(shown->GetPosition(i), corrected[i]) < 1e-6);
            }
        };
        Check(rig.BeginEdit());
        Check(rig.MatchIK(1, false));
        check();
        for (BoneId i : {0, 1}) {
            Check(rig.GetPose(i)->quaternion_.has_value());
            Check(rig.KeyPose(i, rig.Frame(), *rig.GetPose(i)));
        }
        Check(rig.MatchIK(1, true));
        Check(rig.KeyIK(1));
        Check(rig.EndEdit());
        check();
        Check(rig.SetFrame(17.25));
        check();
        Check(rig.Undo() && rig.TakeSnapshot() == original);
        check();
        Check(rig.Redo());
        check();
    }
}

/**
 * @brief Verifies byte limits, eviction order and invalidation of validated timeline samples.
 */
void Playback() {
    Session    rig;
    const auto mesh = Cylinder();
    Check(rig.Bind(mesh, Bones(), Gradient(mesh)));
    {
        auto       clip          = rig.CaptureClip();
        auto       track         = std::make_shared<Track>();
        const auto a             = glm::dquat(glm::dvec3(.2, .1, 3.));
        const auto b             = glm::dquat(glm::dvec3(.4, .3, -3.));
        (*track)[0].quaternion_  = a;
        (*track)[10].quaternion_ = b;
        auto mask                = std::make_shared<Pose::Curves>();
        for (auto& h : *mask) {
            h.keyed_ = false;
        }
        (*mask)[7].keyed_    = true;
        (*track)[5].curves_  = mask;
        (*track)[5].scale_.y = 1.5;
        clip.keys_[1]        = track;
        std::vector<Pose> sampled;
        for (double frame : {2.5, 5., 7.5}) {
            Check(rig.SampleAction(clip, frame, sampled));
            auto q = sampled[1].quaternion_;
            Check(q && std::abs(glm::dot(*q, glm::slerp(a, b, frame / 10.))) > 1. - 1e-10);
            Check(sampled[1].scale_.y == (frame == 5 ? 1.5 : 1.25));
        }
        auto before      = rig.TakeSnapshot();
        (*mask)[7].in_.x = 2;
        Check(!rig.SetClip(clip));
        Check(before == rig.TakeSnapshot());
    }
    Pose pose;
    pose.rotation_.y = 1;
    Check(rig.KeyPose(1, 0, {}));
    Check(rig.KeyPose(1, 1, pose));
    Check(rig.SetFrame(0.2) && !rig.PlaybackBytes());
    rig.SetPlaybackCache(1);
    Check(rig.SetFrame(0.3) && !rig.PlaybackBytes());
    rig.SetPlaybackCache(1024 * 1024);
    Check(rig.SetFrame(0.5));
    const auto bytes = rig.PlaybackBytes();
    Check(bytes > mesh.Vertices().View().size_bytes());
    rig.SetPlaybackCache(2 * bytes);
    Check(rig.SetFrame(0.25));
    const auto first = rig.Preview();
    Check(rig.SetFrame(0.5));
    const auto second = rig.Preview();
    Check(rig.SetFrame(0.25) && rig.Preview() == first);
    Check(rig.SetFrame(0.75) && rig.PlaybackBytes() == 2 * bytes);
    Check(rig.SetFrame(0.5) && rig.Preview() != second);
    Check(std::ranges::equal(second->Vertices().View(), rig.Preview()->Vertices().View()));

    /*
     * Replacing a key, changing the deformation policy, recovering an edit or
     * restoring history must never show an image from a different animation.
     */
    const auto original = rig.TakeSnapshot();
    pose.rotation_.y    = 1.2;
    Check(rig.KeyPose(1, 1, pose) && !rig.PlaybackBytes());
    Check(rig.SetFrame(0.5));
    Check(!std::ranges::equal(second->Vertices().View(), rig.Preview()->Vertices().View()));
    Check(rig.Undo() && !rig.PlaybackBytes());
    Check(rig.SetFrame(0.5));
    Check(std::ranges::equal(second->Vertices().View(), rig.Preview()->Vertices().View()));
    Check(rig.Redo() && !rig.PlaybackBytes());
    Check(rig.SetFrame(0.75));
    Check(rig.BeginEdit());
    Check(rig.SetSkinning(Skinning::DUAL_QUATERNION) && !rig.PlaybackBytes());
    Check(rig.SetFrame(0.5) && rig.PlaybackBytes() == bytes);
    rig.CancelEdit();
    Check(!rig.PlaybackBytes() && rig.GetSkinning() == Skinning::LINEAR);
    Check(rig.SetFrame(1));
    Check(rig.Rollback(original) && !rig.PlaybackBytes());
    Check(rig.SetFrame(0.25));
    const auto    oldPoint = rig.Preview()->GetPosition(48);
    const Weights changed{
        {0, 0.55},
        {1, 0.45}
    };
    Check(rig.SetWeights(48, changed) && !rig.PlaybackBytes());
    Check(rig.SetFrame(0.25) && rig.Preview()->GetPosition(48) != oldPoint);
    Check(rig.Bind(mesh, Bones(), Gradient(mesh)) && !rig.PlaybackBytes());
    Check(rig.SetFrame(0.25) && rig.Preview() == rig.Rest());

    /*
     * A collapsing future key is legal to author while displaying the rest
     * frame. A failed evaluation must never replace or cache its geometry.
     */
    Check(rig.SetFrame(0));
    Check(rig.KeyPose(1, 0, {}));
    pose.rotation_.y = std::numbers::pi;
    Check(rig.KeyPose(1, 1, pose));
    Check(rig.SetFrame(0.25));
    const auto shown   = rig.Preview();
    const auto version = rig.TakeSnapshot();
    for (int i = 0; i < 2; ++i) {
        Check(rig.SetFrame(1).status_ == Status::UNSAFE_MESH);
        Check(
            rig.Preview() == shown && rig.TakeSnapshot() == version &&
            rig.PlaybackBytes() == bytes);
    }
    rig.SetPlaybackCache(0);
    Check(!rig.PlaybackBytes() && rig.Preview() == shown);
}

/**
 * @brief Replays the independent elbow probe, including the out-of-order sample.
 */
void Elbow() {
    auto    mesh  = Cylinder();
    auto    bones = Bones();
    auto    rows  = Gradient(mesh);
    Session rig;
    Check(!rig.Preview() && !rig.Undo() && !rig.SetFrame(1));
    Check(rig.Bind(mesh, bones, rows));
    mesh.Vertices().Data()[0].x = 100;
    Check(rig.Rest()->GetPosition(0).x == 0.18f);
    Pose bend;
    bend.rotation_.z = std::numbers::pi / 2;
    Check(rig.KeyPose(1, 1, {}));
    Check(rig.KeyPose(1, 25, bend));
    Check(rig.SetFrame(13));
    const auto action = rig.GetKeys(1);
    Check(action && action->size() == 2 && rig.Bones().size() == 2);
    Check(!rig.GetKeys(20) && !rig.GetPose(20));
    Check(rig.GetPose(1) && rig.GetPose(1)->rotation_.z == std::numbers::pi / 4);
    const auto before = rig.Preview();
    Check(glm::distance(before->GetPosition(48), glm::vec3(0.1536396, 1.0636396, 0)) < 1e-6f);
    Check(rig.SetWeights(
        48,
        Weights{
            {0, 0.25},
            {1, 0.75}
    }));
    Check(
        glm::distance(rig.Preview()->GetPosition(48), glm::vec3(0.1404594, 1.0954595, 0)) < 1e-6f);
    Check(rig.SetFrame(25));
    Check(glm::distance(rig.Preview()->GetPosition(48), glm::vec3(0.045, 1.135, 0)) < 1e-6f);
    Check(rig.SetFrame(1));
    Check(std::ranges::equal(rig.Rest()->Vertices().View(), rig.Preview()->Vertices().View()));
    Check(rig.Undo());
    Check(rig.Frame() == 13 && Contribution(rig, 48) == 0.5);
    Check(std::ranges::equal(before->Vertices().View(), rig.Preview()->Vertices().View()));
    Check(rig.Redo());
    Check(rig.Frame() == 1 && Contribution(rig, 48) == 0.75);

    /*
     * Replacing the same correction twice must not accumulate displacements.
     */
    Check(rig.SetFrame(13));
    auto corrected = rig.Bake();
    corrected->Vertices().Data()[48].z += 0.0125f;
    Check(rig.SetCorrective(1, corrected->Vertices().View(), 0.4));
    Check(rig.SetCorrective(1, corrected->Vertices().View(), 0.4));
    Check(glm::distance(rig.Preview()->GetPosition(48), corrected->GetPosition(48)) < 1e-6f);
    const auto saved = rig.TakeSnapshot();
    Check(rig.SetFrame(1));
    Check(std::ranges::equal(rig.Rest()->Vertices().View(), rig.Preview()->Vertices().View()));
    Check(rig.SetFrame(25));
    Check(rig.Preview()->GetPosition(48).z == 0);
    Check(rig.Rollback(saved));
    Check(rig.Frame() == 13);
    Check(rig.ClearCorrective(1));
    Check(rig.Preview()->GetPosition(48).z == 0);
    Check(rig.Undo());
    Check(rig.Triangulate());
    Check(rig.Rest()->IsAllFacesTriangle() && rig.Rest()->FacesCount() == 212);
    Check(rig.Preview()->GetPosition(48).z == 0.0125f);
    const auto uv      = rig.Rest()->FacesVerticesUv().View();
    const auto indices = rig.Rest()->FacesIndices().View();
    Check(uv.size() == indices.size());
    for (size_t i = 0; i < uv.size(); ++i) {
        Check(uv[i].y == float(indices[i]));
        Check(rig.Rest()->FacesIndices().Data()[i] == mesh.FacesIndices().Data()[size_t(uv[i].x)]);
    }
    const auto stable = rig.TakeSnapshot();
    Pose       invalid;
    invalid.scale_.x = 0;
    Check(!rig.SetPose(1, invalid));
    Check(!rig.SetFrame(std::numeric_limits<double>::quiet_NaN()));
    Check(!rig.SetWeights(
        9,
        Weights{
            {0, 1},
            {0, 0}
    }));
    Check(!rig.SetWeights(
        9,
        Weights{
            {3, 1}
    }));
    Check(!rig.DeleteKey(1, 2));
    Check(stable == rig.TakeSnapshot());
    Check(rig.DeleteKey(1, 25));
    Check(action->size() == 2 && rig.GetKeys(1)->size() == 1);
    Check(rig.Preview()->GetPosition(48) == rig.Rest()->GetPosition(48));
}

/**
 * @brief Compares a skinned cylinder against the two unit circles meeting at its elbow.
 * @param rig Bound cylinder with a pole on positive X and its tip on positive Y.
 * @param rest Independently retained rest coordinates and vertex order.
 * @param height Expected tip height in mesh units, in (0, 2].
 * @param offset Expected axial correction at the outer elbow vertex in mesh units.
 * @return Maximum Euclidean vertex error in mesh units.
 */
double CheckBentCylinder(const Session& rig, const Soup& rest, double height, double offset = 0) {
    const auto mesh = rig.Preview();
    Check(mesh && mesh->Vertices().Count() == rest.Vertices().Count());
    Check(mesh->IsManifoldSurface(true) && SoupDoctor::Inspect(*mesh).IsClean());

    /*
     * The elbow lies on the perpendicular bisector of the root and tip.
     * Both bones rotate in the XY plane by equal and opposite angles.
     */
    const double c     = height / 2;
    const double s     = std::sqrt(1 - c * c);
    const auto   bones = rig.EvaluatedBones();
    Check(bones.size() == 2);
    Check(glm::distance(bones[0].tail_, glm::dvec3(s, c, 0)) < 1e-9);
    Check(glm::distance(bones[1].tail_, glm::dvec3(0, height, 0)) < 1e-9);
    double maximum = 0;
    for (uint32_t v = 0; v < rest.Vertices().Count(); ++v) {
        const glm::dvec3 p(rest.GetPosition(v));
        const glm::dvec3 upper(c * p.x + s * p.y, c * p.y - s * p.x, p.z);
        const glm::dvec3 lower(s + c * p.x - s * (p.y - 1), c * p.y + s * p.x, p.z);
        const double     tip      = std::clamp(p.y - 0.5, 0.0, 1.0);
        auto             expected = (1 - tip) * upper + tip * lower;
        if (v == 48) {
            expected.z += offset;
        }
        Check(Contribution(rig, v) == tip);
        const double error = glm::distance(glm::dvec3(mesh->GetPosition(v)), expected);
        Check(error < 2e-6);
        maximum = std::max(maximum, error);
    }
    return maximum;
}

/**
 * @brief Exercises keyed IK, underlying FK, driver corrections and mesh edits on a blended elbow.
 */
void AnimatedElbow() {
    auto    mesh = Cylinder();
    Session rig;
    Check(rig.Bind(mesh, Bones(), Gradient(mesh)));
    Pose turn;
    turn.rotation_.z = 0.2;
    Check(rig.KeyPose(1, 0, {}));
    Check(rig.KeyPose(1, 10, turn));
    const auto poses = rig.GetKeys(1);

    /*
     * Animate only the endpoint height. Replacing the fallback goal while
     * keys exist must retain the animation and leave the FK track untouched.
     */
    IKConstraint arm;
    arm.root_             = 0;
    arm.target_.position_ = {0, 1.8, 0};
    arm.target_.pole_     = glm::dvec3(2, 0, 0);
    Check(rig.SetIK(1, arm));
    CheckBentCylinder(rig, mesh, 1.8);
    auto target        = arm.target_;
    target.position_.y = 2;
    Check(rig.KeyIK(1, 0, target));
    target.position_.y = 1.6;
    Check(rig.KeyIK(1, 10, target));
    const auto goals        = rig.GetIKKeys(1);
    arm.target_.position_.y = 1.9;
    Check(rig.SetIK(1, arm));
    Check(goals && goals->size() == 2 && rig.GetIKKeys(1) == goals);
    for (double time : {10.0, 0.0, 2.5, 7.5, 5.0}) {
        Check(rig.SetFrame(time));
        Check(
            rig.GetKeys(1) == poses && std::abs(rig.GetPose(1)->rotation_.z - time * 0.02) < 1e-12);
        CheckBentCylinder(rig, mesh, 2 - time * 0.04);
    }

    /*
     * A timeline conflict must leave both tracks and the current preview
     * intact. A successful FK retime changes the channel beneath the IK pose.
     */
    const auto saved   = rig.TakeSnapshot();
    const auto preview = rig.Preview();
    Check(rig.MoveKey(1, 10, 0).status_ == Status::CONFLICT);
    Check(rig.MoveIKKey(1, 0, 10).status_ == Status::CONFLICT);
    Check(rig.TakeSnapshot() == saved && rig.Preview() == preview);
    Check(rig.MoveKey(1, 10, 20));
    const auto moved = rig.GetKeys(1);
    Check(moved->contains(20) && !moved->contains(10) && poses->contains(10));
    Check(rig.GetIKKeys(1) == goals && rig.GetPose(1)->rotation_.z == 0.05);
    CheckBentCylinder(rig, mesh, 1.8);
    Check(rig.Undo() && rig.TakeSnapshot() == saved && rig.GetKeys(1) == poses);
    Check(rig.Redo() && rig.GetKeys(1) == moved && rig.GetIKKeys(1) == goals);

    /*
     * The correction radius exceeds the authored FK angle of 0.1 radians.
     * Only a driver using the solved elbow angle can reproduce this edit.
     */
    Check(rig.SetFrame(10));
    auto corrected = rig.Bake();
    corrected->Vertices().Data()[48].z += 0.0125f;
    Check(rig.SetCorrective(1, corrected->Vertices().View(), 0.3));
    CheckBentCylinder(rig, mesh, 1.6, 0.0125);
    Check(rig.SetFrame(0));
    CheckBentCylinder(rig, mesh, 2);
    Check(rig.SetFrame(10));
    CheckBentCylinder(rig, mesh, 1.6, 0.0125);

    /*
     * Preserve the solved pose and its correction across a wider rest shape
     * and a change from polygon faces to indexed triangles.
     */
    for (auto& p : mesh.Vertices().View()) {
        p.x *= 1.125f;
    }
    Check(rig.UpdateRest(mesh));
    CheckBentCylinder(rig, mesh, 1.6, 0.0125);
    Check(rig.Triangulate());
    Check(rig.Rest()->IsAllFacesTriangle() && rig.Preview()->IsAllFacesTriangle());
    Check(rig.GetIKKeys(1) == goals && rig.GetKeys(1) == moved);
    CheckBentCylinder(rig, mesh, 1.6, 0.0125);
    Check(rig.ClearCorrective(1));
    CheckBentCylinder(rig, mesh, 1.6);
    Check(rig.SetFrame(5));
    CheckBentCylinder(rig, mesh, 1.8);
    Check(rig.DeleteIKKey(1, 10));
    CheckBentCylinder(rig, mesh, 2);
    Check(rig.DeleteIKKey(1, 0));
    CheckBentCylinder(rig, mesh, 1.9);

    /*
     * Removing IK reveals the retimed FK pose without rekeying. The final
     * ring is fully assigned to the forearm and rotates about (0, 1, 0).
     */
    Check(rig.ClearIK(1));
    Check(!rig.GetIK(1) && !rig.GetIKKeys(1) && rig.GetKeys(1) == moved);
    const double     x = mesh.GetPosition(96).x;
    const glm::dvec3 tip(
        x * std::cos(0.05) - std::sin(0.05), 1 + x * std::sin(0.05) + std::cos(0.05), 0);
    Check(glm::distance(glm::dvec3(rig.Preview()->GetPosition(96)), tip) < 2e-6);
    Check(rig.Undo() && rig.GetIK(1));
    CheckBentCylinder(rig, mesh, 1.9);
    Check(rig.Redo() && !rig.GetIK(1));
    Check(glm::distance(glm::dvec3(rig.Preview()->GetPosition(96)), tip) < 2e-6);
}

/**
 * @brief Checks same-order edits, same-count reordering and mapping version identity.
 */
void RestAndRemap() {
    auto    mesh = Cylinder();
    Session rig;
    Check(rig.Bind(mesh, Bones(), Gradient(mesh)));
    const auto first = rig.TakeSnapshot();
    auto       moved = mesh;
    for (auto& p : moved.Vertices().View()) {
        p.x *= 1.25f;
    }
    Check(rig.SetPositions(moved.Vertices().View()));
    Check(Contribution(rig, 48) == 0.5);
    Check(rig.Rest()->VerticesColor().Data()[48].x == 0.5f);
    moved.VerticesUv().Data()[48] = {1, 1};
    Check(rig.UpdateRest(moved));
    Check(rig.Rest()->VerticesUv().Data()[48].x == 1);

    /*
     * Reordering two vertex IDs preserves the solid while invalidating the old index order.
     */
    auto swapped = moved;
    std::swap(swapped.Vertices().Data()[48], swapped.Vertices().Data()[60]);
    for (auto& v : swapped.FacesIndices().View()) {
        v = v == 48 ? 60 : v == 60 ? 48 : v;
    }
    Check(rig.UpdateRest(swapped).status_ == Status::MAPPING_REQUIRED);
    VertexMap map(*rig.Rest());
    Check(!map.Copy(108));
    Check(!map.Edge(0, 1, 1.1));
    Check(!map.Edge(0, 1, std::numeric_limits<double>::quiet_NaN()));
    Check(!rig.Remap(swapped, map));
    for (uint32_t v = 0; v < 108; ++v) {
        Check(map.Copy(v == 48 ? 60 : v == 60 ? 48 : v));
    }
    Check(rig.Remap(swapped, map));
    Check(Contribution(rig, 48) == 0.75 && Contribution(rig, 60) == 0.5);
    Check(!rig.Remap(swapped, map));
    Check(rig.Undo());
    Check(rig.Remap(swapped, map));
    Check(!rig.Redo());
    Check(rig.Rollback(first));
    const auto snapshot      = rig.TakeSnapshot();
    auto       bad           = mesh;
    bad.Vertices().Data()[0] = bad.GetPosition(1);
    Check(rig.SetPositions(bad.Vertices().View()).status_ == Status::UNSAFE_MESH);
    bad                          = mesh;
    bad.FacesIndices().Data()[0] = 888;
    Check(!rig.UpdateRest(bad));
    auto bones       = Bones();
    bones[0].parent_ = 1;
    Check(!rig.Bind(mesh, bones, Gradient(mesh)));
    Check(snapshot == rig.TakeSnapshot());
}

/**
 * @brief Compares the native heat distribution against sampled reference values.
 */
void Heat() {
    Session rig;
    auto    mesh = Cylinder();
    Check(rig.Bind(mesh, Bones()));
    const double left = Contribution(rig, 36), middle = Contribution(rig, 48),
                 right = Contribution(rig, 60);
    std::printf("heat y=0.75,1,1.25: %.8f %.8f %.8f\n", left, middle, right);
    Check(std::abs(left - 0.051976) < 1e-6);
    Check(std::abs(middle - 0.5) < 1e-6);
    Check(std::abs(right - 0.948024) < 1e-6);
    for (uint32_t i = 0; i < mesh.Vertices().Count(); ++i) {
        Check(std::abs(Contribution(rig, i, 0) + Contribution(rig, i) - 1) < 1e-12);
    }
}

/**
 * @brief Creates an outward tetrahedron, optionally with a split edge.
 * @param split Replace edge 0-1 with a common midpoint in both incident triangles.
 * @return Independent mesh.
 */
Soup Tetrahedron(bool split) {
    const std::vector<uint32_t> ids =
        split ? std::vector<uint32_t>{0, 2, 4, 4, 2, 1, 0, 4, 3, 4, 1, 3, 0, 3, 2, 1, 2, 3}
              : std::vector<uint32_t>{0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3};
    const std::array<glm::vec3, 5> points{
        {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.5, 0, 0}}
    };
    Soup mesh(split ? 5 : 4, 0, 0, 0, 0, ids.size(), 0, ids.size() / 3, 0);
    std::copy_n(points.begin(), mesh.Vertices().Count(), mesh.Vertices().Data());
    std::ranges::copy(ids, mesh.FacesIndices().Data());
    std::ranges::fill(mesh.FacesVerticesCount().View(), 3u);
    return mesh;
}

/**
 * @brief Tests explicit editor provenance, closest-triangle inheritance and ambiguity.
 */
void TransferAndProjection() {
    const auto                   base  = Tetrahedron(false);
    const auto                   split = Tetrahedron(true);
    const std::array<Weights, 4> rows{
        {{{0, 0.8}, {1, 0.2}}, {{0, 0.2}, {1, 0.8}}, {{0, 1}}, {{1, 1}}}
    };
    Session rig;
    Check(rig.Bind(base, Bones(), rows));
    const auto initial = rig.TakeSnapshot();
    VertexMap  map(*rig.Rest());
    Check(map.Identity());
    Check(!map.Identity());
    Check(map.Edge(0, 1, 0.5));
    Check(rig.Remap(split, map));
    Check(std::abs(Contribution(rig, 4) - 0.5) < 1e-12);
    Check(rig.Undo());
    Check(rig.Project(split, {.max_distance_ = 0.001}));
    Check(std::abs(Contribution(rig, 4) - 0.5) < 1e-12);
    Check(rig.Rollback(initial));

    /*
     * Three distinct planes tie at the first point. A large search radius alone
     * must not allow transfer from an arbitrary sheet.
     */
    auto shifted = base;
    shifted.SetPosition(0, {0.125f, 0.125f, 0.125f});
    const auto before = rig.TakeSnapshot();
    const auto far    = rig.Project(shifted, {.max_distance_ = 0.01});
    Check(far.status_ == Status::NO_MATCH && far.vertex_ == 0 && far.distance_ == 0.125);
    const auto tie = rig.Project(shifted, {.max_distance_ = 0.2});
    Check(tie.status_ == Status::AMBIGUOUS && tie.vertex_ == 0);
    Check(!rig.Project(shifted, {.max_distance_ = -1}));
    Check(before == rig.TakeSnapshot());

    /*
     * A split in the interior of an original triangle has three distinct weights.
     * Use a small normal offset to exercise nonzero projection distances.
     */
    auto                           center = split;
    const std::array<uint32_t, 18> fan{
        {0, 2, 4, 2, 1, 4, 1, 0, 4, 0, 1, 3, 0, 3, 2, 1, 2, 3}
    };
    std::ranges::copy(fan, center.FacesIndices().Data());
    center.SetPosition(4, {0.25f, 0.5f, -0.001f});
    const auto result = rig.Project(center, {.max_distance_ = 0.002});
    Check(result);
    Check(
        std::abs(result.distance_ - 0.001) < 1e-8 && std::abs(Contribution(rig, 4) - 0.25) < 1e-12);
    Check(rig.Undo());
    VertexMap blend(*rig.Rest());
    Check(blend.Identity());
    const std::array<Source, 3> sources{
        {{0, 0.25}, {1, 0.25}, {2, 0.5}}
    };
    Check(blend.Blend(sources));
    Check(rig.Remap(center, blend));
    Check(std::abs(Contribution(rig, 4) - 0.25) < 1e-12);
    Check(rig.Undo());
    Check(rig.Redo());

    /*
     * The ninth vertex is just off either possible diagonal of the flat top.
     * Neither an implicit tessellation diagonal nor an explicit coplanar edge
     * is an alternate sheet, even though both halves are in the search band.
     */
    Soup cube;
    SoupShapes::Cube(&cube, 2, 2, 2);
    std::vector<Weights> gradient;
    for (const auto& p : cube.Vertices().View()) {
        const double tip = 0.5 + p.x * 0.25;
        gradient.push_back({
            {0, 1 - tip},
            {1,     tip}
        });
    }
    Soup refined(9, 0, 0, 0, 0, 32, 0, 9, 0);
    std::ranges::copy(cube.Vertices().View(), refined.Vertices().Data());
    refined.SetPosition(8, {0.00005f, 0, 1});
    const std::array<uint32_t, 32> corners{3, 2, 1, 0, 2, 6, 5, 1, 0, 4, 7, 3, 3, 7, 6, 2,
                                           1, 5, 4, 0, 4, 5, 8, 5, 6, 8, 6, 7, 8, 7, 4, 8};
    const std::array<uint32_t, 9>  sizes{4, 4, 4, 4, 4, 3, 3, 3, 3};
    std::ranges::copy(corners, refined.FacesIndices().Data());
    std::ranges::copy(sizes, refined.FacesVerticesCount().Data());
    Check(rig.Bind(cube, Bones(), gradient));
    for (const bool explicitEdges : {false, true}) {
        if (explicitEdges) {
            Check(rig.Triangulate());
        }
        Check(rig.Project(refined, {.max_distance_ = 0.001, .ambiguity_ = 0.0001}));
        Check(std::abs(Contribution(rig, 8) - 0.5000125) < 1e-9);
        Check(rig.Undo());
    }
}

/**
 * @brief Verifies that refining a linear field matches geometric refinement.
 */
void Refinement() {
    auto                 mesh = Cylinder();
    std::vector<Weights> rows;
    for (const auto& p : mesh.Vertices().View()) {
        rows.push_back({
            {0, 1 - p.y * 0.5},
            {1,     p.y * 0.5}
        });
    }
    Session rig;
    Check(rig.Bind(mesh, Bones(), rows));
#ifdef TS_HAS_SUBDIVISION
    const auto before = rig.Rest();
    Check(rig.Subdivide());
    const auto child = rig.Rest();
    Check(child->Vertices().Count() == 410 && child->FacesCount() == 408);
    Check(child->FacesVerticesUv().Count() == 4 * 408 && child->VerticesUv().Count() == 410);
    Check(child->VerticesColor().Count() == 410);
    for (uint32_t v = 0; v < child->Vertices().Count(); ++v) {
        const auto expected = child->GetPosition(v).y * 0.5;
        Check(std::abs(Contribution(rig, v) - expected) < 1e-6);
        Check(std::abs(child->VerticesColor().Data()[v].x - expected) < 1e-6);
    }
    Check(rig.Undo() && rig.Rest() == before);
    Check(rig.Redo() && rig.Rest() == child);
    Check(rig.Subdivide());
    Check(rig.Rest()->FacesCount() == 4 * 408);
#else
    Check(rig.Subdivide().status_ == Status::UNAVAILABLE);
#endif
}

/**
 * @brief Exercises lock preservation and paint transactions after a whole-rig move.
 */
void Painting() {
    const auto                mesh = Cylinder();
    const auto                pair = Bones();
    const std::array<Bone, 3> bones{pair[0], pair[1], Bone{"Lock"}};
    std::vector<Weights>      rows(
        108,
        Weights{
                 {0,  0.5},
                 {1, 0.25},
                 {2, 0.25}
    });
    Session rig;
    Check(rig.Bind(mesh, bones, rows));
    Check(rig.Lock(2, true));
    Check(!rig.SetWeights(
        48,
        Weights{
            {0, 1}
    }));
    Check(rig.BeginStroke(2, {}).status_ == Status::LOCKED);
    Pose shift;
    shift.translation_.y = 0.25;
    Check(rig.SetPose(0, shift));
    const auto       held = rig.TakeSnapshot();
    const glm::dvec3 start(1, rig.Preview()->GetPosition(48).y, 0);
    const Brush      brush{Tool::DRAW, 0.04, 1, 0.5};
    Check(rig.BeginStroke(1, brush));
    Check(!rig.SetFrame(8) && !rig.Undo());
    Check(rig.Dab(start, {1, 0, 0}).status_ == Status::NO_MATCH);
    Check(rig.Dab(start, {-1, 0, 0}));
    Check(std::abs(Contribution(rig, 48) - 0.5) < 1e-9);
    Check(Contribution(rig, 48, 2) == 0.25 && Contribution(rig, 49) == 0.25);
    rig.CancelStroke();
    Check(held == rig.TakeSnapshot() && Contribution(rig, 48) == 0.25);
    Check(rig.BeginStroke(1, brush));
    Check(rig.Dab(start, {-1, 0, 0}, 0.5));
    Check(rig.Dab(start, {-1, 0, 0}, 1));
    Check(rig.EndStroke());
    Check(std::abs(Contribution(rig, 48) - 0.5) < 1e-9 && Contribution(rig, 48, 2) == 0.25);
    Check(rig.Undo() && rig.TakeSnapshot() == held);
    Check(rig.Redo() && Contribution(rig, 48, 2) == 0.25);
    Check(rig.BeginStroke(1, {Tool::SMOOTH, 0.04, 1, 1}));
    Check(rig.Dab(start, {-1, 0, 0}));
    Check(rig.EndStroke());
    Check(std::abs(Contribution(rig, 48) - 0.25) < 1e-9);

    /*
     * Hit the inside of a cap slightly off its diagonals. Every cap corner is
     * inside the brush but there is no budget to travel a full boundary edge.
     */
    for (const auto sides : {4u, 8u}) {
        const auto    cap = Cylinder(sides, 2);
        const Weights initial{
            {0, 0.1},
            {1, 0.1},
            {2, 0.6}
        };
        std::vector<Weights> controls(2 * sides, initial);
        controls[1] = {
            {0, 0},
            {1, 1}
        };
        controls[2] = {
            {0, 1}
        };
        Session edit;
        Check(edit.Bind(cap, bones, controls));
        Check(edit.Lock(0, true));
        const auto saved = edit.TakeSnapshot();
        Check(edit.SetWeights(0, edit.GetWeights(0)));
        Check(edit.TakeSnapshot() == saved);
        Check(
            edit.SetWeights(
                    1,
                    Weights{
                        {1, 1}
        })
                .status_ == Status::LOCKED);
        Check(edit.SetWeights(
            0,
            Weights{
                {0,              0.125},
                {1, 0.7499999999999999},
                {2,              0.125}
        }));
        Check(Contribution(edit, 0, 0) == 0.125);
        const auto before = edit.TakeSnapshot();
        Check(edit.BeginStroke(1, {Tool::DRAW, 0.25, 1, 0.75}));
        Check(edit.Dab({0.001, 3, 0.002}, {0, -1, 0}));
        Check(edit.EndStroke());
        for (uint32_t v = sides; v < 2 * sides; ++v) {
            const glm::dvec3 point(cap.GetPosition(v));
            const double     t = 1 - glm::distance(point, glm::dvec3(0.001, 2, 0.002)) / 0.25;
            const double     expected = 0.125 + (0.75 - 0.125) * t * t * (3 - 2 * t);
            Check(std::abs(Contribution(edit, v) - expected) < 1e-9);
            Check(Contribution(edit, v, 0) == 0.125);
        }
        Check(Contribution(edit, 1) == 1 && Contribution(edit, 2) == 0);
        Check(edit.Undo() && edit.TakeSnapshot() == before);
        Check(edit.Redo());

        /*
         * A fully locked vertex has no spare weight. Painting it is a no-op,
         * including its sparse membership and undo history.
         */
        const auto       painted = edit.TakeSnapshot();
        const glm::dvec3 p(cap.GetPosition(2));
        Check(edit.BeginStroke(1, {Tool::DRAW, 0.04, 1, 1}));
        Check(edit.Dab({p.x * 0.99, -1, p.z * 0.99}, {0, 1, 0}));
        Check(edit.EndStroke());
        Check(edit.TakeSnapshot() == painted && edit.GetWeights(2).size() == 1);
    }
}

/**
 * @brief Rejects both rest intersections and edits that fail only in the current pose.
 */
void RejectBadGeometry() {
    const auto           source = Tetrahedron(false);
    Soup                 mesh(8, 0, 0, 0, 0, 24, 0, 8, 0);
    std::vector<Weights> rows;
    for (uint32_t shell = 0; shell < 2; ++shell) {
        for (uint32_t v = 0; v < 4; ++v) {
            mesh.Vertices().Data()[4 * shell + v] =
                source.GetPosition(v) + glm::vec3(3 * shell, 0, 0);
            rows.push_back({
                {shell, 1}
            });
        }
        for (uint32_t i = 0; i < 12; ++i) {
            mesh.FacesIndices().Data()[shell * 12 + i] =
                4 * shell + source.FacesIndices().Data()[i];
        }
    }
    std::ranges::fill(mesh.FacesVerticesCount().View(), 3u);
    const std::array<Bone, 2> bones{
        {{"A"}, {"B"}}
    };
    Session rig;
    Check(rig.Bind(mesh, bones, rows));
    Pose shift;
    shift.translation_.x = -1.5;
    Check(rig.SetPose(1, shift));
    const auto saved     = rig.TakeSnapshot();
    const auto shown     = rig.Preview();
    shift.translation_.x = -2.75;
    Check(rig.SetPose(1, shift).status_ == Status::UNSAFE_MESH);
    for (size_t i = 4; i < 8; ++i) {
        mesh.Vertices().Data()[i].x -= 1.4f;
    }
    Check(SoupDoctor::Inspect(mesh).IsClean());
    Check(rig.UpdateRest(mesh).status_ == Status::UNSAFE_MESH);
    for (size_t i = 4; i < 8; ++i) {
        mesh.Vertices().Data()[i].x -= 1.4f;
    }
    Check(!SoupDoctor::Inspect(mesh).IsClean());
    Check(rig.UpdateRest(mesh).status_ == Status::UNSAFE_MESH);
    Check(saved == rig.TakeSnapshot() && shown == rig.Preview());
    Check(rig.Undo() && !rig.Undo());
    Check(rig.Redo() && !rig.Redo());
}

/**
 * @brief Compares out-of-order twist and IK frames against independent vertex calculations.
 * @param cases Number of distinct tapered meshes to build and rebind.
 */
void Stress(uint32_t cases) {
    const auto start     = std::chrono::steady_clock::now();
    size_t     verified  = 0;
    double     maximum   = 0;
    size_t     bent      = 0;
    double     bendError = 0;
    for (uint32_t test = 0; test < cases; ++test) {
        const uint32_t sides = 8 + test % 17;
        auto           mesh  = Cylinder(sides, 5 + test % 10);
        for (auto& p : mesh.Vertices().View()) {
            const double scale = 1 + 0.01 * p.y + 0.0001 * test;
            p.x *= scale;
            p.z *= scale;
        }
        Session rig;
        Check(rig.Bind(mesh, Bones(), Gradient(mesh)));
        Pose twist;
        twist.rotation_.y = 0.1 + 0.00025 * test;
        Check(rig.KeyPose(1, -1, {}));
        Check(rig.KeyPose(1, 1, twist));
        const auto saved = rig.TakeSnapshot();
        const auto keys  = rig.GetKeys(1);
        for (const double time : {0.75, -1.0, 1.0, -0.25}) {
            Check(rig.SetFrame(time));
            const double angle = twist.rotation_.y * (time + 1) * 0.5;
            for (uint32_t v = 0; v < mesh.Vertices().Count(); ++v) {
                const glm::dvec3 p = mesh.GetPosition(v);
                const double     w = std::clamp(p.y - 0.5, 0.0, 1.0);
                const glm::dvec3 rotated(
                    p.x * std::cos(angle) + p.z * std::sin(angle),
                    p.y,
                    p.z * std::cos(angle) - p.x * std::sin(angle));
                const auto expected = (1 - w) * p + w * rotated;
                const auto actual   = glm::dvec3(rig.Preview()->GetPosition(v));
                maximum             = std::max(maximum, glm::distance(actual, expected));
                ++verified;
            }
        }
        Check(rig.Triangulate());
        Check(rig.GetKeys(1) == keys);
        Check(rig.Rollback(saved));
        Check(rig.Frame() == 0 && rig.GetKeys(1) == keys);
        Check(rig.Rest()->FacesCount() == mesh.FacesCount());
        Check(maximum < 1e-6);

        /*
         * Scrub a separate wrist track with the FK twist at its neutral key.
         * Check every skin vertex and the complete mesh, then cancel the edit.
         */
        const auto before = rig.TakeSnapshot();
        const auto shown  = rig.Preview();
        Check(rig.BeginEdit());
        Check(rig.SetFrame(-3));
        IKConstraint arm;
        arm.root_   = 0;
        arm.target_ = {
            {0, 2, 0},
            glm::dvec3(2, 0, 0)
        };
        Check(rig.SetIK(1, arm));
        Check(rig.KeyIK(1));
        const double travel = 0.15 + 0.35 * (test % 127) / 126;
        arm.target_.position_.y -= travel;
        Check(rig.KeyIK(1, -1, arm.target_));
        for (const double time : {-1.0, -2.5, -1.25, -3.0}) {
            Check(rig.SetFrame(time));
            const double height = 2 - travel * (time + 3) * 0.5;
            bendError           = std::max(bendError, CheckBentCylinder(rig, mesh, height));
            bent += mesh.Vertices().Count();
        }
        rig.CancelEdit();
        Check(rig.TakeSnapshot() == before && rig.Preview() == shown && !rig.GetIK(1));
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::printf("Rig IK skin %zu vertex samples, maximum error %.9g\n", bent, bendError);
    std::printf(
        "Rig stress %u meshes, %zu samples, maximum error %.9g, %.3f s\n",
        cases,
        verified,
        maximum,
        std::chrono::duration<double>(elapsed).count());
}

#ifdef TS_HAS_SURFACE
/**
 * @brief Exercises real halfedge operations and rejects stale edits across rest versions.
 */
void SurfaceEdits() {
    const auto rest = Cylinder();
    Session    rig;
    Check(rig.Bind(rest, Bones(), Gradient(rest)));
    const auto initial = rig.Rest();
    auto       surface = OpenSurface(rig);
    Check(surface && surface->IsManifoldSurface(true));
    const auto start = Surface::Vertex(48), end = Surface::Vertex(60);
    const auto edge = surface->FindHalfedge(start, end);
    Check(edge.IsValid());
    const auto point = (surface->GetPosition(start) * 3.0f + surface->GetPosition(end)) * 0.25f;
    Check(surface->InsertVertex(edge, point).IsValid());
    Check(CommitSurface(rig, *surface));
    Check(rig.Rest()->Vertices().Count() == 109);
    Check(std::abs(Contribution(rig, 108) - 0.5625) < 1e-6);
    Check(CommitSurface(rig, *surface).status_ == Status::MAPPING_REQUIRED);
    Check(rig.Undo() && rig.Rest() == initial);

    /*
     * Drag a single interactive ring across the midpoint in both directions.
     * The weight must track the sampled location, not the last nearest endpoint.
     */
    surface = OpenSurface(rig);
    Check(bool(surface));
    const auto rail = surface->GetEdge(surface->FindHalfedge(start, end));
    auto       ring = std::make_shared<Surface::EdgeOps::OPRingcutContext>(surface);
    Check(Surface::EdgeOps::OP(surface).RingCut(rail, ring).IsValid());
    for (const auto offset : {0.25f, 0.75f, 0.5f}) {
        ring->SetPercentOffset(offset);
        Check(ring->PercentOffset() == offset);
        Check(CommitSurface(rig, *surface));
        Check(rig.Rest()->Vertices().Count() == 120);
        for (uint32_t v = 108; v < 120; ++v) {
            const double expected = rig.Rest()->GetPosition(v).y - 0.5;
            Check(std::abs(Contribution(rig, v) - expected) < 1e-6);
        }
        Check(rig.Undo() && rig.Rest() == initial);
    }

    /*
     * Extruding a cap must duplicate the source ring even after its vertices move
     * away from the old surface. Projection would be inappropriate here.
     */
    surface = OpenSurface(rig);
    const Surface::Face top(97);
    auto                context = std::make_shared<Surface::FaceOps::OPExtrudeContext>(surface);
    Check(Surface::FaceOps::OP(surface).Extrude(&top, 1, context));
    Check(context->SetOffset(0.25f, true));
    Check(CommitSurface(rig, *surface));
    Check(rig.Rest()->Vertices().Count() == 120);
    for (uint32_t v = 108; v < 120; ++v) {
        Check(Contribution(rig, v) == 1);
    }
    Check(rig.Rest()->FacesVerticesUv().Count() == rig.Rest()->FacesIndices().Count());
    Check(rig.Undo() && rig.Rest() == initial);

    /*
     * Contract two adjacent vertices with different influences. The low-level
     * operator can recycle handles. Locate the new point geometrically.
     */
    surface = OpenSurface(rig);
    const std::array pair{start, end};
    Check(Surface::VertexOps::OP(surface).Merge(pair) == surface);
    Check(CommitSurface(rig, *surface));
    bool merged = false;
    for (uint32_t v = 0; v < rig.Rest()->Vertices().Count(); ++v) {
        if (rig.Rest()->GetPosition(v) == glm::vec3(0.18f, 1.125f, 0)) {
            Check(Contribution(rig, v) == 0.625);
            merged = true;
        }
    }
    Check(merged && rig.Undo() && rig.Rest() == initial);

    /*
     * A projected bend creates both edge and interior points on a planar face.
     * A linear scalar field should be recovered at every one of those points.
     */
    Soup cube;
    SoupShapes::Cube(&cube, 2, 2, 2);
    std::vector<Weights> rows;
    for (const auto& p : cube.Vertices().View()) {
        const double tip = 0.5 + p.x * 0.25 + p.y * 0.125;
        rows.push_back({
            {0, 1 - tip},
            {1,     tip}
        });
    }
    Check(rig.Bind(cube, Bones(), rows));
    surface = OpenSurface(rig);
    Check(bool(surface));
    const std::array<glm::vec3, 3> path{
        {{-2, 0.3, 2}, {0, 0.6, 2}, {2, 0.3, 2}}
    };
    Check(Surface::FaceOps::Knife::Project(*surface, path, {0, 0, -1}));
    Check(CommitSurface(rig, *surface));
    Check(rig.Rest()->Vertices().Count() > 8);
    for (uint32_t v = 0; v < rig.Rest()->Vertices().Count(); ++v) {
        const auto& p = rig.Rest()->GetPosition(v);
        Check(std::abs(Contribution(rig, v) - (0.5 + p.x * 0.25 + p.y * 0.125)) < 1e-6);
    }
}
#endif

}

/**
 * @brief Runs deterministic binding, deformation and editing regressions.
 * @param argc Argument count.
 * @param argv Pass --stress for a thousand bindings or --blender-skin followed by a capture.
 * @return Zero when all invariants hold.
 */
int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--blender-skin") {
        CompareSkin(argv[2]);
    } else if (argc != 1 && !(argc == 2 && std::string_view(argv[1]) == "--stress")) {
        return 2;
    }
    IndependentObjects();
    Twist();
    MatchSkin();
    Playback();
    Elbow();
    AnimatedElbow();
    RestAndRemap();
    Heat();
    TransferAndProjection();
    Refinement();
    Painting();
    RejectBadGeometry();
#ifdef TS_HAS_SURFACE
    SurfaceEdits();
#endif
    Stress(argc == 2 && std::string_view(argv[1]) == "--stress" ? 1000 : 4);
    std::puts("Rig tests passed");
    return 0;
}
