/**
 * @file knife-integrity-test.cc
 * @brief Checks cached and full contact scans, overlapping strokes and isolated previews.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/doctor/inspect-index.h>
#include <surface/operator/face/knife-preview.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string_view>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::FaceOps;
using namespace XOS::TS::Test;

using Path = std::vector<glm::vec3>;
constexpr glm::vec3  kView(0, 0, -1);
constexpr glm::dvec3 kEye(0, 0, 5);

/**
 * @brief Verifies occlusion, positive ray direction and separate versions of stacked solids.
 */
void CheckLayers() {
    Mesh mesh;
    for (int z : {-3, 0, 7}) {
        Solids::Box(mesh, {-1, -1, float(z - 1)}, {1, 1, float(z + 1)});
    }
    LabelSurface(mesh, 99);
    const auto         state = SurfaceState(mesh);
    const KnifePreview preview(mesh);
    const Path         wire{
                {-2, .125, 2},
                { 2, .125, 2}
    };
    auto visible  = preview.ProjectFrom(wire, kEye);
    auto through  = preview.ProjectFrom(wire, kEye, {.through_ = true});
    auto parallel = preview.Project(wire, kView);
    RequireSurface(visible && through && parallel, "Missing depth layers");
    for (auto result : {visible, through, parallel}) {
        CheckTopology(*result, 0, 6);
        RequireSurface(
            Doctor::Inspect(*result).IsClean() && std::abs(Solids::Volume(*result) - 24) < 1.e-5,
            "Bad depth selection");
        for (auto v : result->Vertices()) {
            if (v.Index() < 24) {
                continue;
            }
            const auto p = ToGLM(result->GetPosition(v));
            if (result == parallel) {
                RequireSurface(p.z == 8, "Orthographic view missed first layer");
            } else {
                RequireSurface(
                    (result == through ? p.z <= 1 : p.z == 1) &&
                        std::abs(p.y * 3. / (5 - p.z) - .125) < 1.e-6,
                    "Incorrect ray depth");
            }
        }
    }
    RequireSurface(
        visible->FacesCount() == 19 && through->FacesCount() == 26 &&
            parallel->FacesCount() == 19 && SurfaceState(mesh) == state,
        "Hidden layers or independent versions changed");
    RequireSurface(
        !preview.ProjectFrom(
            Path{
                {0, 0, 4},
                {0, 0, 3}
    },
            kEye) &&
            !preview.ProjectFrom(wire, {NAN, 0, 0}) && !preview.Project(wire, {}) &&
            preview.IsCurrent(mesh),
        "Invalid projection consumed the snapshot");
    auto tag = mesh.GetFaceProperty<uint32_t>("f:sample");
    tag.Set(Face(0), 42);
    RequireSurface(!preview.IsCurrent(mesh), "Property-only edit left preview current");
    auto repeated = preview.ProjectFrom(wire, kEye);
    RequireSurface(
        repeated && SurfaceState(*repeated) == SurfaceState(*visible),
        "A later property change leaked into the preview");
}

/**
 * @brief Tests a stroke that runs over an existing cut in reverse and continues past it.
 */
void CheckRetracing() {
    Mesh mesh;
    Solids::Box(mesh, {-1, -1, -1}, {1, 1, 1});
    const Path path{
        { -2, .25, 1},
        { .6, .25, 1},
        {-.4, .25, 1},
        {  2, .25, 1}
    };
    RequireSurface(Knife::Cut(mesh, path), "Overlapping stroke failed");
    CheckTopology(mesh, 0, 2);
    RequireSurface(
        Doctor::Inspect(mesh).IsClean() && mesh.FacesCount() == 7,
        "Repeated subsegments produced support edges");
    const auto saved = mesh.MakeSnapshot();
    RequireSurface(
        !Knife::Cut(mesh, path) && mesh.SharesStateWith(*saved),
        "Redrawing the same cut created a partial change");
}

/**
 * @brief Requires contact reuse to agree with a separate full inspection on damaged candidates.
 */
void CheckContacts() {
    auto       source = MakeSample(SampleKind::SHEET, 24, 18, false, 0);
    const auto a      = source->AddVertex(.17, .16, .4);
    const auto b      = source->AddVertex(.36, .17, .4);
    const auto c      = source->AddVertex(.28, .47, .4);
    source->AddTriangle(a, b, c);
    Surface::Detail::ContactIndex index;
    RequireSurface(
        Doctor::Detail::InspectWithIndex(*source, {}, &index).IsCleanSurface(),
        "Invalid reference surface");
    const auto compare = [&](const Mesh& candidate, bool clean) {
        const auto incremental = Doctor::Detail::InspectWithIndex(candidate, {}, nullptr, &index);
        const auto full        = Doctor::Inspect(candidate);
        RequireSurface(
            incremental.IsCleanSurface() == clean && full.IsCleanSurface() == clean &&
                incremental.intersections_.size() == full.intersections_.size(),
            "Contact reuse disagrees with the full inspection");
        for (size_t i = 0; i < full.intersections_.size(); ++i) {
            RequireSurface(
                incremental.intersections_[i].faces_ == full.intersections_[i].faces_,
                "Contact reuse omitted intersecting faces");
        }
    };
    compare(*source, true);

    /*
     * A moved tip can pierce unchanged faces far away from its original
     * triangle box. Changing only the vertex position must invalidate it.
     */
    auto piercing = source->MakeSnapshot();
    piercing->SetPosition(a, Point(.17, .16, -.4));
    compare(*piercing, false);
    RequireSurface(
        KnifePreview(*piercing).IsCurrent(*piercing), "Self-contact blocked cutter preparation");

    /*
     * Two newly appended faces can intersect each other without intersecting
     * the original surface. This must still invoke the ordinary contact pass.
     */
    auto overlap = source->MakeSnapshot();
    for (float x : {2.f, 2.1f}) {
        const auto p = overlap->AddVertex(x, 0, 1), q = overlap->AddVertex(x + 1, 0, 1),
                   r = overlap->AddVertex(x, 1, 1);
        overlap->AddTriangle(p, q, r);
    }
    compare(*overlap, false);

    auto removed = source->MakeSnapshot();
    removed->DeleteFace(Face(0));
    compare(*removed, true);
    auto collapsed = source->MakeSnapshot();
    collapsed->SetPosition(b, collapsed->GetPosition(a));
    compare(*collapsed, false);
}

/**
 * @brief Compares cached and standalone edits across changing grid resolutions and diagonals.
 * @param count Independent source versions to generate.
 */
void CheckGrids(unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
        /*
         * Retain two half-ULP crossings even in the short regression suite.
         */
        const unsigned sample = count < 1000 && i < 2 ? (i ? 829u : 223u) : i;
        const unsigned width = 13 + sample % 26, height = 12 + (sample / 26) % 25;
        auto           mesh =
            MakeSample(SampleKind::SHEET, width, height, sample % 3 == 1, 0, sample % 3 == 2);
        LabelSurface(*mesh, i);
        const KnifePreview preview(*mesh);
        const auto         initial = SurfaceState(*mesh);
        const float        y       = (float((sample * 13) % height) + .37f) / height;
        const Path         wire{
                    {-.2f, y, 0},
                    {1.2f, y, 0}
        };
        auto a = preview.Cut(wire);
        auto b = preview.Project(wire, kView);
        auto c = preview.Bisect({0, y, 0}, {0, 1, 0});
        if (!a || !b || !c || !preview.IsCurrent(*mesh)) {
            std::fprintf(
                stderr,
                "Grid %u, %u x %u, cut %d, projected %d, bisect %d, current %d\n",
                sample,
                width,
                height,
                bool(a),
                bool(b),
                bool(c),
                preview.IsCurrent(*mesh));
            throw std::runtime_error("Lost grid cut");
        }
        RequireSurface(SurfaceState(*a) == SurfaceState(*b), "Projected and free cuts disagree");
        for (auto branch : {a, c}) {
            CheckTopology(*branch, 1, 1);
            RequireSurface(
                Doctor::Inspect(*branch).IsCleanSurface() &&
                    branch->FacesCount() >= mesh->FacesCount() + width,
                "Invalid grid result");
        }
        auto result = mesh->MakeSnapshot();
        RequireSurface(
            Knife::Bisect(*result, {0, y, 0}, {0, 1, 0}) &&
                SurfaceState(*c) == SurfaceState(*result),
            "Prepared section differs from ordinary cut");
        RequireSurface(
            SurfaceState(*mesh) == initial && !preview.IsCurrent(*result),
            "Source changed or preview stale");
    }
    std::printf("%u cached grid sections checked against full inspections\n", count);
}

}

/**
 * @brief Runs direct geometric comparisons on both valid and deliberately invalid inputs.
 * @param argc Number of arguments including the executable.
 * @param argv Optional --stress selects the longer grid sweep.
 * @return Zero when every committed branch passes independent validation.
 */
int main(int argc, char** argv) {
    try {
        CheckLayers();
        CheckRetracing();
        CheckContacts();
        CheckGrids(argc == 2 && std::string_view(argv[1]) == "--stress" ? 1000 : 24);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Knife integrity failure: %s\n", error.what());
        return 1;
    }
}
