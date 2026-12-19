/**
 * @file surface-context-drag.cc
 * @brief Measures repeated rail edits on a large mesh without timing initialization or validation.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/edge/op.h>
#include <surface/operator/edge/op-drift-context.h>
#include <surface/operator/edge/op-ringcut-context.h>

#include <bit>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string_view>

namespace {

using namespace XOS::TS::Test;
using namespace XOS::TS::Surface;

/**
 * @brief Includes every UV seam and interpolated vertex color in the reference state.
 * @param mesh Labeled mesh with optional continuous channels.
 * @return State digest for comparison across independent executables.
 */
uint64_t Digest(const Mesh& mesh) {
    if (!mesh.HasVertexProperty("v:sample")) {
        auto copy = mesh.MakeSnapshot();
        LabelSurface(*copy, 59);
        return SurfaceDigest(SurfaceState(*copy));
    }
    auto       state = SurfaceState(mesh);
    const auto uv    = mesh.GetVertexProperty<glm::vec2>("v:topo:uv");
    if (uv) {
        const auto color  = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
        const auto corner = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
        const auto append = [&](const auto& v) {
            for (int i = 0; i < v.length(); ++i) {
                state.push_back(std::bit_cast<uint32_t>(v[i]));
            }
        };
        for (auto v : mesh.Vertices()) {
            append(uv[v]);
            append(color[v]);
        }
        for (auto h : mesh.Halfedges()) {
            append(corner[h]);
        }
    }
    return SurfaceDigest(state);
}

/**
 * @brief Alternates absolute targets and checks both final states outside the timed region.
 * @param name Rail operation and attribute layout.
 * @param mesh Initialized control mesh.
 * @param tool Live session on the same mesh.
 * @param count Number of consecutive operations per timed batch.
 */
void Record(const char* name, Mesh& mesh, auto& tool, unsigned count) {
    using Clock        = std::chrono::steady_clock;
    const auto first   = mesh.MakeSnapshot();
    const auto initial = Digest(*first);
    const auto faces   = mesh.FacesCount();
    for (unsigned pass = 0; pass <= 31; ++pass) {
        bool       ok    = true;
        const auto start = Clock::now();
        for (unsigned i = 0; i < count; ++i) {
            const float t = i % 2 ? .25f : .75f;
            tool.SetPercentOffset(t);
            ok &= tool.PercentOffset() == t;
        }
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        RequireSurface(ok && mesh.FacesCount() == faces, "Invalid rail update");
        if (pass) {
            std::printf("%s,%u,%u,%lld\n", name, pass, count, static_cast<long long>(ns.count()));
        }
    }
    CheckTopology(mesh, 1, 1);
    const auto left = Digest(mesh);
    tool.SetPercentOffset(.75f);
    CheckTopology(mesh, 1, 1);
    const auto right = Digest(mesh);
    tool.SetPercentOffset(.25f);
    RequireSurface(
        left != right && initial != left && initial != right && left == Digest(mesh) &&
            initial == Digest(*first),
        "Control moved the original or accumulated error");
    std::fprintf(
        stderr,
        "%s,%llu,%llu,%llu\n",
        name,
        static_cast<unsigned long long>(initial),
        static_cast<unsigned long long>(left),
        static_cast<unsigned long long>(right));
}

/**
 * @brief Assigns vertex coordinates, colors and discontinuous UV islands across adjacent faces.
 * @param source Uncut reference surface.
 */
void Channels(Mesh& source) {
    auto uv     = source.AddVertexProperty<glm::vec2>("v:topo:uv");
    auto color  = source.AddVertexProperty<glm::vec3>("v:topo:color");
    auto corner = source.AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto vertex : source.Vertices()) {
        const auto p = ToGLM(source.GetPosition(vertex));
        uv.Set(vertex, {p.x, p.y});
        color.Set(vertex, {p.x, p.y, 1 - p.x});
    }
    for (auto face : source.Faces()) {
        for (auto h : source.Halfedges(face)) {
            corner.Set(h, uv[source.ToVertex(h)] + glm::vec2(face.Index() % 3, 0));
        }
    }
}

/**
 * @brief Checks each frame and emits exact states for differential testing of the context.
 */
void Verify() {
    std::puts("seed,edge,initial,left,right,near,return");
    for (unsigned seed = 0; seed < 1024; ++seed) {
        const auto kind   = static_cast<SampleKind>(seed % 4);
        auto       source = MakeSample(
            kind, 4 + (seed / 4) % 13, 4 + (seed / 52) % 9, false, seed * 67, (seed / 4) % 3 == 0);
        LabelSurface(*source, seed);
        Channels(*source);
        const auto original = Digest(*source);
        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            const Edge edge((seed * 173 + attempt * 211) % source->EdgesSize());
            auto       mesh = source->MakeSnapshot();
            auto       tool = std::make_shared<EdgeOps::OPRingcutContext>(mesh);
            std::printf("%u,%u", seed, static_cast<unsigned>(edge.Index()));
            if (!EdgeOps::OP(mesh).RingCut(edge, tool).IsValid()) {
                RequireSurface(mesh->SharesStateWith(*source), "Refused cut changed its input");
                std::puts(",,,,,");
                continue;
            }
            const auto middle  = mesh->MakeSnapshot();
            const auto initial = Digest(*middle);
            for (float t : {.5f, .231f, .782f, .41f, .5f}) {
                tool->SetPercentOffset(t);
                CheckTopology(*mesh);
                const auto result = Digest(*mesh);
                RequireSurface(
                    tool->PercentOffset() == t && (result == initial) == (t == .5f),
                    "Inexact, stationary or cumulative ring drag");
                std::printf(",%llu", static_cast<unsigned long long>(result));
            }
            std::puts("");
            RequireSurface(
                Digest(*source) == original && Digest(*middle) == initial,
                "Changed a retained branch");
        }
    }
}

/**
 * @brief Measures a 320-edge strip and a single slide on a 320 by 320 quad grid.
 */
void Measure() {
    auto         source = MakeSample(SampleKind::SHEET, 320, 320, false, 13);
    const Vertex v(160 * 321 + 160);
    const auto   side = source->FindHalfedge(v, Vertex(v.Index() + 1));
    const auto   edge = source->GetEdge(side);
    for (int layout = 0; layout < 3; ++layout) {
        if (layout == 1) {
            LabelSurface(*source, 59);
        } else if (layout == 2) {
            Channels(*source);
        }
        auto mesh = source->MakeSnapshot();
        auto tool = std::make_shared<EdgeOps::OPRingcutContext>(mesh);
        RequireSurface(
            EdgeOps::OP(mesh).RingCut(edge, tool).IsValid() && mesh->FacesCount() == 102720,
            "Wrong ring size");
        Record(layout == 0 ? "Ring" : layout == 1 ? "Ring.labels" : "Ring.uv", *mesh, *tool, 8);
    }
    auto mesh = source->MakeSnapshot();
    auto tool = std::make_shared<EdgeOps::OPDriftContext>(mesh);
    RequireSurface(EdgeOps::OP(mesh).Drift(side, tool, .5f), "Invalid slide setup");
    Record("Drift", *mesh, *tool, 128);
}

}

/**
 * @brief Emits batch durations to standard output and verification digests to standard error.
 * @param argc Number of command line entries.
 * @param argv Pass --verify to run the multi-topology regression.
 * @return Zero for consistent repeated control updates.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--verify") {
        Verify();
        return 0;
    }
    std::puts("entry,sample,batch,ns");
    Measure();
    return 0;
}
