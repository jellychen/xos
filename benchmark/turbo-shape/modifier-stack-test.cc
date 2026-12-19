/**
 * @file modifier-stack-test.cc
 * @brief Verifies prefix reuse, reordering, preview isolation and failure rollback.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/inspector-troubleshoot.h>
#include <surface/doctor/doctor.h>
#include <surface/modifier/modifier-stack.h>

#include <algorithm>
#include <limits>
#include <random>
#include <stdexcept>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Compares the update validator and independent topology audit on damaged large inputs.
 */
void CheckValidation() {
    for (auto kind : {SampleKind::SHEET, SampleKind::TUBE, SampleKind::TORUS, SampleKind::PRISM}) {
        const bool closed = kind == SampleKind::TORUS || kind == SampleKind::PRISM;
        for (bool triangles : {false, true}) {
            const auto base = MakeSample(kind, 64, 40, triangles, 91, !triangles);
            CheckTopology(*base);
            RequireSurface(
                base->IsManifoldSurface() && base->IsManifoldSurface(true) == closed,
                "Initial manifold policy mismatch");
            for (size_t i = 0; i < 32; ++i) {
                auto           candidate = base->MakeSnapshot();
                const Halfedge h((i * 2411) % base->HalfedgesSize());
                const auto     v     = base->FromVertex(h);
                const auto     point = base->GetPosition(v);
                switch (i % 8) {
                case 0: candidate->SetNextHalfedge(h, h); break;
                case 1: candidate->SetPosition(v, base->ToVertexPosition(h)); break;
                case 2:
                    candidate->SetPosition(v, Point(std::numeric_limits<Scalar>::infinity(), 0, 0));
                    break;
                case 3: candidate->SetHalfedge(v, base->OppositeHalfedge(h)); break;
                case 4: candidate->SetFace(h, base->GetFace(base->OppositeHalfedge(h))); break;
                case 5: candidate->SetVertex(h, v); break;
                case 6: candidate->SetPosition(v, point + Point(0.0001f, 0, 0)); break;
                case 7: candidate->AddVertexProperty<int>("v:paint", 9); break;
                }
                bool valid = true;
                try {
                    CheckTopology(*candidate);
                } catch (const std::runtime_error&) {
                    valid = false;
                }
                RequireSurface(
                    valid == (i % 8 >= 6) && candidate->IsManifoldSurface(closed) == valid &&
                        TroubleshootInspector(candidate.get()).IsValidUpdate(*base, closed) ==
                            valid,
                    "Full and incremental manifold checks disagree with the oracle");
            }
        }
    }
}

/**
 * @brief Exercises ordered insertion, one-step movement, disposal and branch isolation.
 */
void CheckManagement() {
    auto          mesh     = MakeSample(SampleKind::TORUS, 8, 6, true, 0);
    const auto    original = mesh->MakeSnapshot();
    ModifierStack stack(true);
    const auto    pass = [](auto&) { return true; };
    RequireSurface(
        stack.IsEmpty() && !stack.IsEnabled(0) && !stack.Insert(1, pass) && !stack.Insert(0, {}) &&
            !stack.MoveUp(0) && !stack.MoveDown(0) && !stack.Remove(0) && stack.Apply(*mesh) &&
            mesh->SharesStateWith(*original),
        "Empty stack changed its source or accepted an invalid position");
    bool rejected = false;
    try {
        stack.Append({});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    RequireSurface(rejected && stack.IsEmpty(), "An empty callback entered the stack");

    /*
     * Only the inserted stage and its successor may run during the second preview.
     */
    int prefix = 0, suffix = 0;
    stack.Append([&](auto&) {
        ++prefix;
        return true;
    });
    stack.Append([&](auto&) {
        ++suffix;
        return true;
    });
    auto                     owner    = std::make_shared<int>(3);
    const std::weak_ptr<int> observed = owner;
    RequireSurface(
        stack.Preview(*mesh) && stack.Insert(1, [owner](auto&) { return *owner == 3; }) &&
            stack.Preview(*mesh) && prefix == 1 && suffix == 2 && stack.Count() == 3,
        "Insertion reused the wrong prefix");
    owner.reset();
    RequireSurface(
        stack.SetEnabled(1, false) && stack.MoveUp(1) && !stack.IsEnabled(0) && !stack.MoveUp(0) &&
            stack.MoveDown(0) && !stack.IsEnabled(1) && !stack.MoveDown(2) &&
            !stack.MoveDown(size_t(-1)) && stack.IsEnabled(2),
        "A moved stage lost its enable flag");
    {
        auto branch = stack;
        stack.Clear();
        stack.Clear();
        RequireSurface(
            stack.IsEmpty() && branch.Count() == 3 && !observed.expired() &&
                branch.Preview(*mesh) && branch.Remove(1) && observed.expired(),
            "Clearing one branch damaged another or retained its callback");
    }
    RequireSurface(
        stack.Insert(0, pass) && stack.Insert(1, pass) && stack.Remove(1) && stack.Remove(0) &&
            stack.IsEmpty() && stack.Preview(*mesh)->SharesStateWith(*original) &&
            !stack.Preview(*MakeSample(SampleKind::SHEET, 4, 4, false, 0)),
        "Clearing lost the closed-surface policy or changed the input");
}

/**
 * @brief Checks long sequences of noncommuting attribute edits against a plain ordered list.
 */
void CheckSequences() {
    auto mesh = MakeSample(SampleKind::TORUS, 6, 4, false, 4);
    LabelSurface(*mesh, 3);
    const auto original = SurfaceState(*mesh);
    const auto seed     = mesh->GetVertexProperty<uint32_t>("v:sample")[Vertex(0)];

    /*
     * Positive entries apply their identifier. Negative ones retain the same
     * position in the reference list but make no contribution to the result.
     */
    std::mt19937     generator(9721);
    std::vector<int> entries;
    ModifierStack    stack(true);
    for (int step = 1; step <= 4096; ++step) {
        const size_t size   = entries.size();
        const size_t index  = size ? generator() % size : 0;
        const size_t target = size ? generator() % size : 0;
        const auto   edit   = [step](std::shared_ptr<Mesh>& work) {
            auto tag = work->GetVertexProperty<uint32_t>("v:sample");
            tag.Set(Vertex(0), tag[Vertex(0)] * 31u + step);
            return true;
        };
        const auto action = size == 0 ? 0u : size >= 16 ? 3u : generator() % 12;
        if (action < 2) {
            const size_t slot = generator() % (size + 1);
            RequireSurface(stack.Insert(slot, edit), "Insertion rejected");
            entries.insert(entries.begin() + slot, step);
        } else if (action == 2) {
            RequireSurface(stack.Append(edit) == size, "Wrong append index");
            entries.push_back(step);
        } else if (action == 3) {
            RequireSurface(stack.Remove(index), "Removal rejected");
            entries.erase(entries.begin() + index);
        } else if (action < 6) {
            entries[index] = -entries[index];
            RequireSurface(stack.SetEnabled(index, entries[index] > 0), "Toggle rejected");
        } else if (action < 8) {
            RequireSurface(stack.Replace(index, edit), "Replacement rejected");
            entries[index] = entries[index] > 0 ? step : -step;
        } else if (action < 11) {
            RequireSurface(stack.Move(index, target), "Valid move rejected");
            const auto moved = entries[index];
            entries.erase(entries.begin() + index);
            entries.insert(entries.begin() + target, moved);
        } else {
            stack.Clear();
            entries.clear();
        }

        /*
         * Recompute from the seed, independent of the stack's prefix cache.
         */
        uint32_t expected = seed;
        for (size_t i = 0; i < entries.size(); ++i) {
            RequireSurface(stack.IsEnabled(i) == (entries[i] > 0), "Wrong enable state");
            if (entries[i] > 0) {
                expected = expected * 31u + entries[i];
            }
        }
        const auto output = stack.Preview(*mesh);
        RequireSurface(
            output && stack.Count() == entries.size() &&
                output->GetVertexProperty<uint32_t>("v:sample")[Vertex(0)] == expected &&
                SurfaceState(*mesh) == original,
            "Preview diverged from an independent reconstruction");
    }
}

/**
 * @brief Rejects recursion and stale input even if a callback captures the public handles.
 */
void CheckReentry() {
    auto          mesh = MakeSample(SampleKind::TORUS, 8, 6, false, 3);
    ModifierStack stack(true);
    stack.Append([&](auto&) {
        stack.Clear();
        stack.Invalidate();
        return stack.Count() == 1 && !stack.Remove(0) && !stack.Move(0, 0) &&
               !stack.SetEnabled(0, false) && !stack.Apply(*mesh) && !stack.Preview(*mesh);
    });
    RequireSurface(stack.Apply(*mesh) && stack.IsEmpty(), "Recursive mutation damaged iteration");
    stack.Append([&](auto&) {
        mesh->AddVertexProperty<uint32_t>("v:external", 42);
        return true;
    });
    RequireSurface(
        !stack.Apply(*mesh) && stack.Count() == 1 &&
            mesh->GetVertexProperty<uint32_t>("v:external")[Vertex(0)] == 42,
        "A stale preview replaced an intervening edit");
    stack.Clear();
    stack.Append([](auto& candidate) {
        candidate.reset();
        return true;
    });
    RequireSurface(!stack.Apply(*mesh), "An empty result was published");
}

/**
 * @brief Checks deterministic noncommutative edits on a closed labeled torus.
 */
void CheckEvaluation() {
    auto mesh = MakeSample(SampleKind::TORUS, 16, 12, false, 8);
    LabelSurface(*mesh, 8);
    const auto            original = SurfaceState(*mesh);
    auto                  parent   = mesh->MakeSnapshot();
    const auto            x        = mesh->GetPosition(Vertex(0))[0];
    unsigned              first = 0, second = 0;
    std::shared_ptr<Mesh> retained;
    ModifierStack         stack(true);
    stack.Append([&](auto& work) {
        ++first;
        for (auto v : work->Vertices()) {
            work->SetPosition(v, work->GetPosition(v) + Point(1, 0, 0));
        }
        retained = work;
        return true;
    });
    stack.Append([&](auto& work) {
        ++second;
        for (auto v : work->Vertices()) {
            work->SetPosition(v, work->GetPosition(v) * 2.0f);
        }
        return true;
    });

    /*
     * Mutations through either exported handle must leave cached stages intact.
     */
    auto preview = stack.Preview(*mesh);
    RequireSurface(
        preview && preview->GetPosition(Vertex(0))[0] == 2 * (x + 1), "Wrong stack order");
    const auto expected = SurfaceState(*preview);
    preview->SetPosition(Vertex(0), Point(0, 0, 0));
    retained->SetPosition(Vertex(0), Point(0, 0, 0));
    RequireSurface(
        SurfaceState(*stack.Preview(*mesh)) == expected && first == 1 && second == 1,
        "Mutable preview or retained handle leaked into the cache");

    stack.Invalidate(1);
    RequireSurface(
        SurfaceState(*stack.Preview(*mesh)) == expected && first == 1 && second == 2,
        "Invalidation recomputed the independent prefix");
    RequireSurface(
        stack.SetEnabled(1, false) && stack.Preview(*mesh)->GetPosition(Vertex(0))[0] == x + 1,
        "Disabled stage still affected the result");
    RequireSurface(
        stack.SetEnabled(1, true) && stack.Move(1, 0) &&
            stack.Preview(*mesh)->GetPosition(Vertex(0))[0] == 2 * x + 1,
        "Moving a stage left reused stale geometry");
    RequireSurface(
        stack.Move(0, 1) && SurfaceState(*stack.Preview(*mesh)) == expected,
        "Moving a stage right changed the restored sequence");
    RequireSurface(
        SurfaceState(*mesh) == original && stack.Apply(*mesh) && stack.Count() == 0 &&
            SurfaceState(*mesh) == expected && SurfaceState(*parent) == original,
        "Baking the evaluated stack changed its input version");
    *mesh = *parent;
    RequireSurface(SurfaceState(*mesh) == original, "Undo did not recover every original property");
}

/**
 * @brief Exercises rejected and throwing edits, invalidated attributes and closure policy.
 */
void CheckRejection() {
    auto mesh = MakeSample(SampleKind::TORUS, 12, 9, false, 2);
    LabelSurface(*mesh, 2);
    auto          saved = mesh->MakeSnapshot();
    ModifierStack stack(true);
    unsigned      calls = 0;
    stack.Append([&](auto&) {
        ++calls;
        return true;
    });
    stack.Append([](auto& work) {
        work->DeleteFace(Face(0));
        return true;
    });
    RequireSurface(
        !stack.Apply(*mesh) && mesh->SharesStateWith(*saved) && stack.Count() == 2,
        "Open intermediate escaped a closed stack");
    RequireSurface(
        stack.Replace(
            1,
            [](auto& work) {
                work->SetPosition(Vertex(0), work->GetPosition(Vertex(1)));
                return true;
            }) &&
            stack.Preview(*mesh) != nullptr,
        "Coordinate-only stage changed connectivity");
    const auto collapsed = stack.Preview(*mesh);
    RequireSurface(
        collapsed->IsManifoldTopology(true) &&
            !Doctor::Inspect(*collapsed).degenerate_edges_.empty() && mesh->SharesStateWith(*saved),
        "Standalone diagnosis missed the collapsed edge");

    const auto cancel = [](auto& work) -> bool {
        work->DeleteFace(Face(0));
        throw std::runtime_error("cancelled");
    };
    RequireSurface(stack.Replace(1, cancel), "Cannot replace operation");
    bool threw = false;
    try {
        static_cast<void>(stack.Apply(*mesh));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    RequireSurface(
        threw && mesh->SharesStateWith(*saved) && calls == 1,
        "Failed stage modified the input or invalidated a valid prefix");
    mesh->GetVertexProperty<uint32_t>("v:sample").Set(Vertex(0), 77);
    RequireSurface(
        stack.Remove(1) && stack.Preview(*mesh) && calls == 2 && !stack.Remove(2) &&
            !stack.Move(0, 2),
        "Source attribute changes did not invalidate the stack");
}

}

/**
 * @brief Exercises non-destructive evaluation on closed control meshes.
 * @return Zero when all cache and rollback requirements hold.
 */
int main() {
    CheckValidation();
    CheckManagement();
    CheckSequences();
    CheckReentry();
    CheckEvaluation();
    CheckRejection();
    return 0;
}
