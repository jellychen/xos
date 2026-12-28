/**
 * @file rig-paint-test.cc
 * @brief Exercises weight painting on a moving IK limb against independent geometric references.
 */

#include "rig/rig.h"
#include "soup/doctor/doctor.h"
#include "soup/embedded/shapes.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <random>
#include <source_location>
#include <stdexcept>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Rig;
using Point     = glm::dvec3;
using Rows      = std::vector<std::array<double, 3>>;
using Neighbors = std::vector<std::vector<uint32_t>>;

/**
 * @brief Reproducible generator input and number of completed three-dab strokes.
 */
constexpr unsigned kSeed    = 0x51a7b00u;
constexpr unsigned kStrokes = 1024;

/**
 * @brief One ray with a prescribed hit on a known triangle of the frozen preview.
 */
struct Hit {
    /**
     * @brief Triangle number, interior point, outward unit normal and stylus pressure.
     */
    size_t triangle_;
    Point  center_;
    Point  normal_;
    double pressure_;
};

/**
 * @brief Fails a regression in release builds as well as debug builds.
 * @param valid Expected invariant.
 * @param site Original call site.
 * @throws std::runtime_error If the invariant fails.
 */
void Check(bool valid, std::source_location site = std::source_location::current()) {
    if (!valid) {
        std::fprintf(stderr, "Paint regression seed %u at line %u\n", kSeed, site.line());
        throw std::runtime_error("Invalid weight painting result");
    }
}

/**
 * @brief Reports an unexpected API failure at the originating test line.
 * @param result Required operation.
 * @param site Original call site.
 * @throws std::runtime_error On an unsuccessful operation.
 */
void Check(Result result, std::source_location site = std::source_location::current()) {
    if (!result) {
        std::fprintf(stderr, "status %d vertex %u\n", int(result.status_), result.vertex_);
        Check(false, site);
    }
}

/**
 * @brief Creates a closed ellipsoid centered on the elbow with one locked support group.
 * @param rig Empty session to bind and key.
 * @return Initial dense weights with exact binary fractions, including explicit locked zeros.
 */
Rows BindArm(Session& rig) {
    Soup mesh;
    SoupShapes::Sphere(&mesh, 1, 16, 10);
    const std::array<Bone, 3> bones{
        {{"Upper"}, {"Lower", {0, 1, 0}, {0, 2, 0}, 0}, {"Support"}}
    };
    Rows                 initial;
    std::vector<Weights> sparse;
    for (auto& p : mesh.Vertices().View()) {
        /*
         * Rotate the polar axis onto Y. Keep the support bone at rest so a
         * changed locked contribution has a visible effect on the skin.
         */
        p                   = {0.24f * p.x, 1 + 0.65f * p.z, -0.24f * p.y};
        const double locked = std::round(32 * std::abs(p.z)) / 64;
        const double tip    = std::round(32 * p.y + 20) / 128;
        const double base   = 1 - locked - tip;
        initial.push_back({base, tip, locked});
        sparse.push_back({
            {0,   base},
            {1,    tip},
            {2, locked}
        });
    }
    Check(rig.Bind(mesh, bones, sparse));
    Check(rig.Triangulate());
    Check(rig.Lock(2, true));
    IKConstraint arm;
    arm.root_   = 0;
    arm.target_ = {
        {0, 1.75, 0},
        Point(1, 0, 0)
    };
    Check(rig.SetIK(1, arm));
    Check(rig.KeyIK(1, 0, arm.target_));
    arm.target_.position_.y = 1.9375;
    Check(rig.KeyIK(1, 1, arm.target_));
    return initial;
}

/**
 * @brief Collects undirected one-ring neighborhoods from the indexed triangles.
 * @param mesh Closed triangulated rest mesh.
 * @return Distinct adjacent vertices in numerical order for each vertex.
 */
Neighbors Adjacency(const Soup& mesh) {
    Check(mesh.IsAllFacesTriangle());
    Neighbors  neighbors(mesh.Vertices().Count());
    const auto ids = mesh.FacesIndices().View();
    for (size_t i = 0; i < ids.size(); i += 3) {
        for (size_t j = 0; j < 3; ++j) {
            const auto a = ids[i + j], b = ids[i + (j + 1) % 3];
            neighbors[a].push_back(b);
            neighbors[b].push_back(a);
        }
    }
    for (auto& ring : neighbors) {
        std::ranges::sort(ring);
        ring.erase(std::unique(ring.begin(), ring.end()), ring.end());
        Check(ring.size() >= 3);
    }
    return neighbors;
}

/**
 * @brief Chooses a surface point strictly inside a random posed triangle.
 * @param mesh Frozen preview at stroke start.
 * @param random Seeded generator advanced by this sample.
 * @return Ray target weighted toward the first corner and a pressure in [0.25, 1].
 */
Hit Pick(const Soup& mesh, std::mt19937& random) {
    const size_t face = random() % mesh.FacesCount();
    const auto   ids  = mesh.FacesIndices().View().subspan(3 * face, 3);
    const Point  a(mesh.GetPosition(ids[0])), b(mesh.GetPosition(ids[1])),
        c(mesh.GetPosition(ids[2]));
    const auto normal = glm::normalize(glm::cross(b - a, c - a));
    return {face, (6.0 * a + b + c) / 8.0, normal, (16 + random() % 49) / 64.0};
}

/**
 * @brief Computes a reference dab using repeated edge relaxation on the frozen geometry.
 * @param mesh Posed mesh before any sample of this stroke.
 * @param neighbors Distinct logical neighbors of each vertex.
 * @param hit Known point and triangle, independent of the production ray tracer.
 * @param brush Tool, radius and opacity.
 * @param active One of the two unlocked bone indices.
 * @param rows Expected weights updated from the preceding sample.
 */
void Reference(
    const Soup&      mesh,
    const Neighbors& neighbors,
    const Hit&       hit,
    const Brush&     brush,
    BoneId           active,
    Rows&            rows) {
    const auto          points = mesh.Vertices().View();
    std::vector<double> distance(rows.size(), brush.radius_);
    for (auto v : mesh.FacesIndices().View().subspan(3 * hit.triangle_, 3)) {
        distance[v] = std::min(brush.radius_, glm::distance(Point(points[v]), hit.center_));
    }

    /*
     * Truncate distances at the radius. Nonnegative edge lengths prevent
     * a longer path from leaving the brush and later reentering it.
     */
    bool changed;
    do {
        changed = false;
        for (size_t v = 0; v < rows.size(); ++v) {
            if (distance[v] >= brush.radius_) {
                continue;
            }
            for (auto w : neighbors[v]) {
                const double next = distance[v] + glm::distance(Point(points[v]), Point(points[w]));
                if (next < distance[w]) {
                    distance[w] = next;
                    changed     = true;
                }
            }
        }
    } while (changed);

    /*
     * Smooth uses the previous weights for every neighbor. With exactly two
     * editable groups the other one receives the entire remaining budget.
     */
    const auto before = rows;
    for (size_t v = 0; v < rows.size(); ++v) {
        if (distance[v] >= brush.radius_) {
            continue;
        }
        const double start = before[v][active];
        double       delta = brush.weight_ - start;
        if (brush.tool_ == Tool::ADD) {
            delta = brush.weight_;
        } else if (brush.tool_ == Tool::SUBTRACT) {
            delta = -brush.weight_;
        } else if (brush.tool_ == Tool::SMOOTH) {
            double sum = 0;
            for (auto w : neighbors[v]) {
                sum += before[w][active] - start;
            }
            delta = sum / neighbors[v].size();
        }
        const double u         = distance[v] / brush.radius_;
        const double opacity   = hit.pressure_ * brush.strength_ * (1 - u * u * (3 - 2 * u));
        const double available = 1 - before[v][2];
        rows[v][active]        = std::clamp(start + opacity * delta, 0.0, available);
        rows[v][1 - active]    = available - rows[v][active];
    }
}

/**
 * @brief Reads exact weights and checks sorted membership, normalization and lock bits.
 * @param rig Session with a possibly pending stroke.
 * @param expected Independent dense weight reference.
 * @return Actual rows for exact comparison after undo or rollback.
 */
Rows Read(const Session& rig, const Rows& expected) {
    Rows actual(expected.size());
    for (uint32_t v = 0; v < actual.size(); ++v) {
        const auto row = rig.GetWeights(v);
        Check(row.size() == 3);
        double total = 0;
        for (BoneId b = 0; b < 3; ++b) {
            const auto value = row[b].weight_;
            Check(row[b].bone_ == b && value >= 0 && value <= 1);
            Check(std::abs(value - expected[v][b]) < 1e-12);
            actual[v][b] = value;
            total += value;
        }
        Check(std::abs(total - 1) < 1e-14);
        Check(std::bit_cast<uint64_t>(actual[v][2]) == std::bit_cast<uint64_t>(expected[v][2]));
    }
    return actual;
}

/**
 * @brief Evaluates the two unit circles meeting at the elbow on the positive X side.
 * @param p Original mesh point.
 * @param w Arm, forearm and stationary support contributions.
 * @param height Distance from root to target along Y, in mesh units.
 * @return Blended position from the two opposite rotations and the stationary influence.
 */
Point Position(const Point& p, const std::array<double, 3>& w, double height) {
    const double c = height / 2, s = std::sqrt(1 - c * c);
    const Point  upper(c * p.x + s * p.y, c * p.y - s * p.x, p.z);
    const Point  lower(c * p.x + s * (2 - p.y), c * p.y + s * p.x, p.z);
    return upper * w[0] + lower * w[1] + p * w[2];
}

/**
 * @brief Validates the closed skin and computes its coordinates from the analytic elbow solution.
 * @param rig Committed rig with the arm pointing along positive Y.
 * @param weights Independently computed vertex influences.
 */
void CheckSkin(const Session& rig, const Rows& weights) {
    const auto rest = rig.Rest(), mesh = rig.Preview();
    Check(mesh->IsManifoldSurface(true) && SoupDoctor::Inspect(*mesh).IsClean());
    Check(mesh->IsAllFacesTriangle() && mesh->Vertices().Count() == weights.size());
    Check(std::ranges::equal(rest->FacesIndices().View(), mesh->FacesIndices().View()));

    const double height = 1.75 + rig.Frame() * 0.1875;
    Check(glm::distance(rig.EvaluatedBones()[1].tail_, Point(0, height, 0)) < 1e-9);
    for (uint32_t v = 0; v < weights.size(); ++v) {
        const auto expected = Position(Point(rest->GetPosition(v)), weights[v], height);
        Check(glm::distance(Point(mesh->GetPosition(v)), expected) < 2e-6);
    }
}

/**
 * @brief Forces an independently confirmed self-intersection and verifies atomic rejection.
 * @param rig Newly keyed arm at frame zero.
 * @param neighbors Triangle adjacency for the reference brush.
 * @param initial Original sparse values, retained across the failed operation.
 */
void RejectFold(Session& rig, const Neighbors& neighbors, const Rows& initial) {
    const auto  saved  = rig.TakeSnapshot();
    const auto  frozen = rig.Preview();
    const Brush brush{Tool::DRAW, 0.012, 1, 1};
    auto        candidate = rig.Bake();

    /*
     * Find a local fold by painting a single corner at full strength. Only a
     * separately confirmed contact is evidence that the stroke should fail.
     */
    for (size_t face = 0; face < frozen->FacesCount(); ++face) {
        const auto  ids = frozen->FacesIndices().View().subspan(3 * face, 3);
        const Point a(frozen->GetPosition(ids[0])), b(frozen->GetPosition(ids[1]));
        const Point c(frozen->GetPosition(ids[2]));
        const Hit   hit{
            face, 0.998 * a + 0.001 * (b + c), glm::normalize(glm::cross(b - a, c - a)), 1};
        auto pending = initial;
        Reference(*frozen, neighbors, hit, brush, 0, pending);
        for (uint32_t v = 0; v < pending.size(); ++v) {
            candidate->Vertices().Data()[v] =
                Position(Point(rig.Rest()->GetPosition(v)), pending[v], 1.75);
        }
        if (SoupDoctor::CheckSelfIntersections(*candidate) !=
            SoupDoctor::IntersectionStatus::INTERSECTING) {
            continue;
        }
        Check(rig.BeginStroke(0, brush));
        Check(rig.Dab(hit.center_ + 0.001 * hit.normal_, -hit.normal_));
        Check(Read(rig, pending) != initial);
        Check(rig.EndStroke().status_ == Status::UNSAFE_MESH);
        Check(rig.TakeSnapshot() == saved && rig.Preview() == frozen);
        Check(Read(rig, initial) == initial);
        Check(rig.Undo() && rig.GetIKKeys(1)->size() == 1);
        Check(rig.Redo() && rig.TakeSnapshot() == saved);
        return;
    }
    Check(false);
}

/**
 * @brief Paints three samples as a single timed transaction, then navigates its history.
 * @param rig Bound, posed limb.
 * @param neighbors Logical one-ring neighbors.
 * @param expected Independent reference updated for this stroke.
 * @param index Zero-based stroke number selecting the brush tool.
 * @param random Reproducible control and ray generator.
 * @return Time in milliseconds spent on the complete public brush transaction.
 */
double Stroke(
    Session&         rig,
    const Neighbors& neighbors,
    Rows&            expected,
    unsigned         index,
    std::mt19937&    random) {
    const auto   saved    = rig.TakeSnapshot();
    const auto   frozen   = rig.Preview();
    const auto   original = Read(rig, expected);
    const BoneId bone     = random() % 2;
    const Brush  brush{
        Tool(index % 4),
        (10 + random() % 9) / 100.0,
        0.08,
        index % 4 == 0 ? (24 + random() % 33) / 100.0 : 0.08};
    const std::array hits{Pick(*frozen, random), Pick(*frozen, random), Pick(*frozen, random)};

    /*
     * Exercise a cancelled sample and a failed second sample outside the
     * measured interval. Neither may leak changes into the published version.
     */
    if (index % 31 == 0) {
        Check(rig.BeginStroke(2, brush).status_ == Status::LOCKED);
        Check(rig.BeginStroke(bone, brush));
        const auto& hit = hits.front();
        Check(rig.Dab(hit.center_ + 0.001 * hit.normal_, -hit.normal_, hit.pressure_));
        auto pending = expected;
        Reference(*frozen, neighbors, hit, brush, bone, pending);
        Check(rig.Dab({5, 5, 5}, {0, 1, 0}).status_ == Status::NO_MATCH);
        Check(rig.SetFrame(0).status_ == Status::STROKE_ACTIVE && !rig.Undo());
        Check(rig.TakeSnapshot() == saved && rig.Preview() == frozen);
        const auto drawn = Read(rig, pending);
        Check(drawn != original);
        Check(!rig.CanUndo() && !rig.CanRedo() && rig.InspectWeights().IsValid());
        Check(rig.RefreshWeights().status_ == Status::STROKE_ACTIVE);
        std::vector<float>    overlay(drawn.size());
        std::vector<uint32_t> changes;
        Check(rig.CopyWeights(bone, overlay));
        for (uint32_t v = 0; v < drawn.size(); ++v) {
            Check(overlay[v] == static_cast<float>(drawn[v][bone]));
            if (drawn[v] != original[v]) {
                changes.push_back(v);
            }
        }
        Check(rig.ChangedWeights(saved) == changes);
        rig.CancelStroke();
        Check(rig.ChangedWeights(saved).empty());
        Check(rig.TakeSnapshot() == saved && Read(rig, expected) == original);
    }

    const auto start = std::chrono::steady_clock::now();
    Check(rig.BeginStroke(bone, brush));
    for (const auto& hit : hits) {
        Check(rig.Dab(hit.center_ + 0.001 * hit.normal_, -hit.normal_, hit.pressure_));
    }
    Check(rig.EndStroke());
    const auto elapsed = std::chrono::steady_clock::now() - start;

    /*
     * The entire stroke must undo in one step. Compare both sparse values
     * and recomputed float positions exactly on both sides of the operation.
     */
    for (const auto& hit : hits) {
        Reference(*frozen, neighbors, hit, brush, bone, expected);
    }
    const auto painted = rig.TakeSnapshot();
    const auto shown   = rig.Preview();
    const auto actual  = Read(rig, expected);
    Check(painted != saved && actual != original);
    std::vector<uint32_t> changed;
    for (uint32_t v = 0; v < actual.size(); ++v) {
        if (actual[v] != original[v]) {
            changed.push_back(v);
        }
    }
    Check(rig.ChangedWeights(saved) == changed && rig.InspectWeights().IsValid());
    CheckSkin(rig, expected);
    Check(rig.Undo() && rig.TakeSnapshot() == saved && Read(rig, original) == original);
    Check(std::ranges::equal(rig.Preview()->Vertices().View(), frozen->Vertices().View()));
    Check(rig.Redo() && rig.TakeSnapshot() == painted && Read(rig, actual) == actual);
    Check(std::ranges::equal(rig.Preview()->Vertices().View(), shown->Vertices().View()));
    return std::chrono::duration<double, std::milli>(elapsed).count();
}

}

/**
 * @brief Runs four brush modes with recurring playback, undo, redo and pinned snapshot recovery.
 * @return Zero after all strokes and geometric invariants pass.
 */
int main() {
    Session                      rig;
    const auto                   initial   = BindArm(rig);
    const auto                   baseline  = rig.TakeSnapshot();
    const auto                   first     = rig.Preview();
    const auto                   neighbors = Adjacency(*first);
    std::mt19937                 random(kSeed);
    std::array<double, kStrokes> times;
    auto                         expected = initial;
    RejectFold(rig, neighbors, initial);
    for (unsigned i = 0; i < kStrokes; ++i) {
        if (i % 16 == 0) {
            Check(rig.SetFrame((random() % 1025) / 1024.0));
        }
        times[i] = Stroke(rig, neighbors, expected, i, random);

        /*
         * Each batch exceeds the editor's automatic undo depth. A retained
         * snapshot must still restore the original frame, brush locks and mesh.
         */
        if ((i + 1) % 128 == 0) {
            Check(rig.Rollback(baseline));
            Check(rig.Frame() == 0 && Read(rig, initial) == initial);
            Check(std::ranges::equal(rig.Preview()->Vertices().View(), first->Vertices().View()));
            Check(rig.BeginStroke(2, {}).status_ == Status::LOCKED);
            CheckSkin(rig, initial);
            expected = initial;
        }
    }
    std::ranges::sort(times);
    std::printf(
        "IK paint seed=%u vertices=%zu triangles=%zu strokes=%u dabs=%u "
        "mean=%.6f p50=%.6f p95=%.6f max=%.6f ms/stroke\n",
        kSeed,
        initial.size(),
        size_t(first->FacesCount()),
        kStrokes,
        3 * kStrokes,
        std::accumulate(times.begin(), times.end(), 0.0) / kStrokes,
        times[(kStrokes - 1) / 2],
        times[(95 * kStrokes - 1) / 100],
        times.back());
    return 0;
}
