/**
 * @file history-limit-test.cc
 * @brief Exercises arbitrary rollback, bounded retention and destruction of owned attributes.
 */

#include "surface-operator-rollback.h"

#include <surface/history.h>
#include <surface/operator/edge/op.h>

#include <cstdio>
#include <deque>
#include <memory>
#include <random>
#include <string>
#include <utility>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Independent flat words for every domain, including deleted slots.
 */
struct Evidence {
    History::SnapshotId id_;
    HistoryEvidence     data_;
};

/**
 * @brief Verifies that snapshot identifiers never extend the lifetime of released pages.
 */
void CheckOwnership() {
    auto mesh = MakeSample(SampleKind::SHEET, 4, 4, false, 0);
    LabelSurface(*mesh, 13);
    AddHistoryAttributes(*mesh);
    History      history(mesh, 2);
    History      other(mesh);
    const Vertex v(0);
    using Value      = std::shared_ptr<int>;
    const auto write = [&](int n) {
        const auto token = std::make_shared<int>(n);
        mesh->EnsureVertexProperty<Value>("v:lifetime").Set(v, token);
        CheckManifold(*mesh, 1, 1);
        return std::weak_ptr<int>(token);
    };
    const auto first = write(1);
    const auto a     = history.MakeSnapshot();
    CheckManifold(*mesh, 1, 1);
    const auto            second = write(2);
    const HistoryEvidence savedSecond(*mesh);
    const auto            b = history.MakeSnapshot();
    CheckManifold(*mesh, 1, 1);
    const auto third = write(3);
    RequireSurface(!first.expired() && !second.expired(), "Premature page release");
    const HistoryEvidence savedThird(*mesh);
    auto                  external = mesh->MakeSnapshot();
    const auto            c        = history.MakeSnapshot();
    savedThird.Verify(*mesh);
    RequireSurface(
        first.expired() && !history.Rollback(a) && !other.Rollback(c) &&
            mesh->SharesStateWith(*external),
        "Expired or foreign id accepted");
    savedThird.Verify(*mesh);
    RequireSurface(
        history.Rollback(b) && mesh->GetVertexProperty<Value>("v:lifetime")[v] == second.lock(),
        "Restored wrong custom value");
    savedSecond.Verify(*mesh);
    history.SetMaxSnapshots(1);
    savedSecond.Verify(*mesh);
    RequireSurface(!history.Rollback(b) && !second.expired(), "Evicted active storage");
    RequireSurface(
        history.Rollback() && second.expired() &&
            mesh->GetVertexProperty<Value>("v:lifetime")[v] == third.lock(),
        "Old active page leaked");
    savedThird.Verify(*mesh);
    history.SetMaxSnapshots(0);
    savedThird.Verify(*mesh);
    RequireSurface(
        !history.MakeSnapshot() && history.SnapshotCount() == 0 && !history.Rollback(c) &&
            !history.Rollback(),
        "Zero-capacity history retained an entry");
    auto column = mesh->GetVertexProperty<Value>("v:lifetime");
    mesh->RemoveVertexProperty(column);
    CheckManifold(*mesh, 1, 1);
    const HistoryEvidence noColumn(*mesh);
    RequireSurface(!third.expired(), "Destroyed an externally owned page");
    external.reset();
    RequireSurface(third.expired(), "History retained the external page");
    history.SetMaxSnapshots(1);
    noColumn.Verify(*mesh);
    const auto d = history.MakeSnapshot();
    noColumn.Verify(*mesh);
    write(4);
    RequireSurface(
        d && history.Rollback(d) && !mesh->HasVertexProperty("v:lifetime"),
        "Rollback failed to restore the property schema");
    noColumn.Verify(*mesh);
    history.Clear();
    noColumn.Verify(*mesh);
    RequireSurface(!history.Rollback(d) && history.MaxSnapshots() == 1, "Clear left a live id");
    std::weak_ptr<int> last;
    {
        History temporary(mesh);
        last = write(5);
        RequireSurface(temporary.MakeSnapshot() != 0, "Unbounded snapshot rejected");
        CheckManifold(*mesh, 1, 1);
        write(6);
    }
    RequireSurface(last.expired(), "History destruction kept its saved mesh");
}

/**
 * @brief Varies the limit and branches at arbitrary retained states on a cross-page torus.
 * @param steps Number of generated decisions.
 */
void CheckBranches(unsigned steps) {
    auto mesh = MakeSample(SampleKind::TORUS, 23, 23, false, 0);
    LabelSurface(*mesh, 311);
    AddHistoryAttributes(*mesh);
    const HistoryEvidence initial(*mesh);
    const auto            original = mesh->MakeSnapshot();
    initial.Verify(*original);
    History              history(mesh, 9);
    std::deque<Evidence> expected;
    std::mt19937         random(347);
    unsigned             restores = 0, evictions = 0, disabled = 0;
    const auto           check = [&](const Evidence& entry) {
        RequireSurface(history.Rollback(entry.id_), "Retained checkpoint unavailable");
        entry.data_.Verify(*mesh);
        ++restores;
    };
    for (unsigned step = 0; step < steps; ++step) {
        HistoryEvidence before(*mesh);
        if (step % 17 == 0) {
            history.SetMaxSnapshots(random() % 13);
            before.Verify(*mesh);
        }
        const auto id = history.MakeSnapshot();
        before.Verify(*mesh);
        while (expected.size() + (id != 0) > history.MaxSnapshots()) {
            RequireSurface(!history.Rollback(expected.front().id_), "Restored an evicted state");
            before.Verify(*mesh);
            expected.pop_front();
            ++evictions;
        }
        if (id) {
            expected.push_back({id, std::move(before)});
        } else {
            RequireSurface(history.MaxSnapshots() == 0, "Snapshot disabled unexpectedly");
            ++disabled;
        }
        RequireSurface(history.SnapshotCount() == expected.size(), "Incorrect history capacity");
        if (step % 19 == 0) {
            *mesh = *original;
            initial.Verify(*mesh);
            const auto side = mesh->GetHalfedge(Face(0));
            RequireSurface(
                EdgeOps::OP(mesh).RingCut(mesh->GetEdge(side), nullptr).IsValid(),
                "Closed strip was rejected");
            CheckManifold(*mesh, 0, 0);
        } else if (step % 19 == 1) {
            const auto edge = mesh->GetEdge(mesh->GetHalfedge(*mesh->Faces().begin()));
            RequireSurface(EdgeOps::OP(mesh).Dissolve(edge), "Shared edge was rejected");
            CheckManifold(*mesh, 0, 0);
        }
        const Vertex   v(random() % mesh->VerticesSize());
        const Halfedge h(random() % mesh->HalfedgesSize());
        const Edge     e(random() % mesh->EdgesSize());
        const Face     f(random() % mesh->FacesSize());
        mesh->SetPosition(v, mesh->GetPosition(v) + Point(0, 0, .00001));
        mesh->GetVertexProperty<uint32_t>("v:sample").Set(v, random());
        mesh->GetEdgeProperty<uint32_t>("e:sample").Set(e, random());
        mesh->GetFaceProperty<uint32_t>("f:sample").Set(f, random());
        mesh->GetHalfedgeProperty<uint32_t>("h:sample").Set(h, random());
        mesh->GetHalfedgeProperty<glm::vec2>("h:topo:uv").Set(h, {float(step), .25f});
        mesh->GetVertexProperty<glm::vec2>("v:topo:uv").Set(v, {-0.0f, float(step)});
        mesh->GetVertexProperty<glm::vec3>("v:topo:color").Set(v, {float(step), .5f, .25f});
        const auto toggle = [](auto column, auto handle) { column.Set(handle, !column[handle]); };
        toggle(mesh->GetVertexProperty<bool>("v:selected"), v);
        toggle(mesh->GetHalfedgeProperty<bool>("h:selected"), h);
        toggle(mesh->GetEdgeProperty<bool>("e:selected"), e);
        toggle(mesh->GetFaceProperty<bool>("f:selected"), f);
        mesh->GetVertexProperty<Normal>("v:normal").Set(v, Normal(1, 0, 0));
        mesh->GetFaceProperty<Normal>("f:normal").Set(f, Normal(0, 1, 0));
        CheckManifold(*mesh, 0, 0);
        if (id) {
            /*
             * Prove every enabled undo, including versions that would otherwise be evicted
             * before random selection. Continue from a sibling or from the captured result.
             */
            const HistoryEvidence after(*mesh);
            const auto            edited = mesh->MakeSnapshot();
            after.Verify(*edited);
            check(expected.back());
            if (random() % 3 == 0) {
                check(expected[random() % expected.size()]);
            } else {
                *mesh = *edited;
                after.Verify(*mesh);
            }
        }
    }
    for (const auto& entry : expected) {
        check(entry);
    }
    initial.Verify(*original);
    std::printf(
        "restores=%u evictions=%u disabled=%u retained=%zu\n",
        restores,
        evictions,
        disabled,
        expected.size());
}
}

/**
 * @brief Runs the ownership and rollback regressions.
 * @param argc Number of command-line arguments.
 * @param argv Optional number of generated history decisions.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    const unsigned steps = argc > 1 ? std::stoul(argv[1]) : 256;
    CheckOwnership();
    CheckBranches(steps);
    std::printf("%u history steps verified\n", steps);
}
