/**
 * @file quad-test.cc
 * @brief Covers watertight publication, constrained features, reduction and rejection paths.
 */

#include "quad-cases.h"
#include "quad-traces.h"
#include "surface-topology.h"

#include <convert/soup.h>
#include <soup/embedded/shapes.h>
#include <soup/packed-contact.h>
#include <surface/doctor/doctor.h>
#include <tris/quad-async.h>
#include <tris/quad-audit.h>
#include <tris/quad-factor.h>
#include <tris/quad-field.h>
#include <tris/quad-resample.h>
#include <tris/quad.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

#include <Eigen/SparseCholesky>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;

/**
 * @brief Verifies final halfedges and positions independently from the triangle converter.
 * @param soup Accepted all-quad output.
 * @param limit Hard maximum number of faces.
 */
void Inspect(const std::shared_ptr<Soup>& soup, size_t limit) {
    RequireSurface(soup && soup->Check() && soup->IsManifoldSurface(true), "Invalid quad shell");
    RequireSurface(soup->FacesCount() && soup->FacesCount() <= limit, "Quad budget exceeded");
    for (const auto count : soup->FacesVerticesCount().View()) {
        RequireSurface(count == 4, "Non-quad face");
    }
    auto mesh = Convert::SoupConversion::ToMesh(soup.get());
    RequireSurface(mesh && mesh->FacesCount() == soup->FacesCount(), "Changed face count");
    CheckTopology(*mesh, 0);
    RequireSurface(Surface::Doctor::Inspect(*mesh).IsClean(), "Contact in final shell");
}

/**
 * @brief Checks sparse branches, a dense supernode and repeated right hand sides independently.
 */
void Factorization() {
    using Detail::Grid::GridFactor;
    using Sparse = GridFactor::Sparse;
    GridFactor factor;
    Sparse     singular(4, 4);
    RequireSurface(!factor.Compute(singular, 0.), "Accepted zero pivot");
    RequireSurface(!factor.Compute(Sparse(3, 4), 1.), "Accepted nonsquare system");

    /*
     * The last grid spans several worker subtrees. Compare against an
     * independently factored system and check the residual in input order.
     */
    for (int width : {1, 9, 47, 98}) {
        const int                           n = width * width;
        std::vector<Eigen::Triplet<double>> entries;
        const auto                          couple = [&](int i, int j) {
            const double weight = -.15 - (i + 3 * j) % 13 * .013;
            entries.emplace_back(i, j, weight);
            entries.emplace_back(j, i, weight);
        };
        for (int i = 0; i < n; ++i) {
            entries.emplace_back(i, i, width == 9 ? 30. : 2.);
            if (width == 9) {
                for (int j = 0; j < i; ++j) {
                    couple(i, j);
                }
            } else {
                if (i % width) {
                    couple(i, i - 1);
                }
                if (i >= width) {
                    couple(i, i - width);
                }
            }
        }
        Sparse system(n, n);
        system.setFromTriplets(entries.begin(), entries.end());
        constexpr double              kShift = 1.e-10;
        Eigen::SimplicialLDLT<Sparse> reference;
        reference.setShift(kShift);
        reference.compute(system);
        RequireSurface(
            reference.info() == Eigen::Success && factor.Compute(system, kShift),
            "Failed positive definite grid factorization");
        for (double start : {-.7, 1.3, 2.8}) {
            const Eigen::VectorXd rhs      = Eigen::VectorXd::LinSpaced(n, start, .125);
            const Eigen::VectorXd x        = factor.Solve(rhs);
            const Eigen::VectorXd expected = reference.solve(rhs);
            RequireSurface(
                x.allFinite() && (x - expected).norm() <= 1.e-13 * rhs.norm() &&
                    (system * x + kShift * x - rhs).norm() <= 1.e-12 * rhs.norm(),
                "Inaccurate permuted solve");
        }
    }
}

/**
 * @brief Checks preview isolation, in-place source edits and acceptance limits on reused layouts.
 */
void AtlasPreview() {
    QuadCases::Geometry fixture(12, 20261219);
    auto                input = fixture.Build();
    TrisQuad            converter(input);
    QuadPreview         preview;
    QuadOptions         options;
    options.atlas_triangles_  = 980;
    options.max_faces_        = 2000;
    options.preserve_sharp_   = false;
    options.max_deviation_    = .45;
    options.max_volume_error_ = .30;
    RequireSurface(
        !preview.Matches(*input, 980) && converter.Convert(options, preview) &&
            preview.Matches(*input, 980) && !preview.Matches(*input, 981),
        "Missing isolated preview");
    const auto first     = converter.GetSoup();
    const auto reference = first->MakeSnapshot();
    const auto report    = converter.Report();
    first->Vertices().View()[0].x += 1.f;
    first->FacesIndices().View()[0] = UINT32_MAX;
    options.max_volume_error_       = report.volume_error_ * .5;
    RequireSurface(
        !converter.Convert(options, preview) && !converter.GetSoup() &&
            converter.Report().status_ == QuadStatus::DEVIATION,
        "Preview bypassed volume test");
    options.max_volume_error_ = .30;
    options.max_deviation_    = .5 * std::max(report.source_error_, report.result_error_);
    RequireSurface(
        !converter.Convert(options, preview) && !converter.GetSoup() &&
            converter.Report().status_ == QuadStatus::DEVIATION,
        "Preview bypassed distance test");
    options.max_deviation_ = .45;
    options.max_faces_     = report.faces_ - 1;
    RequireSurface(
        !converter.Convert(options, preview) && !converter.GetSoup() &&
            converter.Report().status_ == QuadStatus::BUDGET,
        "Preview bypassed budget");
    options.max_faces_ = report.faces_;
    RequireSurface(converter.Convert(options, preview), "Failed to reuse audited layout");
    const auto saved = converter.GetSoup();
    RequireSurface(
        std::ranges::equal(reference->FacesIndices().View(), saved->FacesIndices().View()) &&
            std::ranges::equal(reference->Vertices().View(), saved->Vertices().View()),
        "Caller modified saved candidate");

    /*
     * Transform the existing instance without changing the input size or
     * index sequence. The next layout must equal a fresh independent solve.
     */
    glm::mat4 transform(1.f);
    transform[3][0] = 1.f;
    input->Transform(transform);
    options.max_faces_ = 2000;
    TrisQuad independent(input);
    RequireSurface(
        !preview.Matches(*input, 980) && converter.Convert(options, preview) &&
            independent.Convert(options),
        "Stale preview after in-place source edit");
    RequireSurface(
        std::ranges::equal(
            independent.GetSoup()->Vertices().View(), converter.GetSoup()->Vertices().View()) &&
            std::ranges::equal(
                independent.GetSoup()->FacesIndices().View(),
                converter.GetSoup()->FacesIndices().View()),
        "Preview differs from a fresh conversion");
    preview.Clear();
    RequireSurface(!preview.Matches(*input, 980), "Preview still retained after Clear");
    Inspect(saved, report.faces_);
}

/**
 * @brief Exercises the integer-grid publication path and its independent rejection checks.
 */
void OrganicAtlas() {
    QuadCases::Geometry   fixture(12, 20261219);
    const auto            input  = fixture.Build();
    const auto            source = input->Indices();
    std::vector<uint32_t> original(source.begin(), source.end());
    TrisQuad              converter(input);
    QuadOptions           options;
    options.atlas_triangles_  = 980;
    options.max_faces_        = 2000;
    options.preserve_sharp_   = false;
    options.max_deviation_    = .45;
    options.max_volume_error_ = .30;
    RequireSurface(converter.Convert(options), "Failed regular organic atlas");
    const auto saved = converter.GetSoup();
    Inspect(saved, *options.max_faces_);

    /*
     * A budget rejection must not fall through to an unrelated layout.
     * Previously returned geometry stays independent of the new attempt.
     */
    options.max_faces_ = saved->FacesCount() - 1;
    RequireSurface(
        !converter.Convert(options) && !converter.GetSoup() &&
            converter.Report().status_ == QuadStatus::BUDGET,
        "Atlas ignored budget");
    options.max_faces_       = 2000;
    options.atlas_triangles_ = 0;
    RequireSurface(
        !converter.Convert(options) && !converter.GetSoup() &&
            converter.Report().status_ == QuadStatus::INVALID_INPUT,
        "Invalid density accepted");
    RequireSurface(std::ranges::equal(original, input->Indices()), "Source indices changed");
    Inspect(saved, *options.max_faces_);

    /*
     * Inspect the published single-precision mesh through an independent
     * topology traversal, including the periodic seam in both directions.
     */
    options.atlas_triangles_ = 980;
    TrisQuadAsync worker(input);
    RequireSurface(
        worker.Convert(options) && worker.GetSoup() && worker.IsFinish(), "Async atlas failed");
    const auto result = worker.GetSoup();
    RequireSurface(
        std::ranges::equal(saved->FacesIndices().View(), result->FacesIndices().View()) &&
            std::ranges::equal(saved->Vertices().View(), result->Vertices().View()),
        "Atlas changed across workers");
    auto mesh = Convert::SoupConversion::ToMesh(result.get());
    RequireSurface(bool(mesh), "Missing atlas output");
    CheckTopology(*mesh, 0, 0);
}

/**
 * @brief Produces two tetrahedra crossing, touching, or sharing an indexed vertex.
 * @param offset Offset of the second tetrahedron.
 * @param share Whether to reuse an existing index at the contact.
 * @return Triangle graph with two otherwise closed components.
 */
std::shared_ptr<Tris> Contact(float offset, bool share) {
    TrisBuilder builder;
    for (int i = 0; i < 2; ++i) {
        const auto  a = share && i ? 1 : i * 4;
        const auto  b = i * 4 + 1 - int(share && i);
        const float x = i * offset;
        if (!share || !i) {
            builder.AddVertex(x, 0, 0);
        }
        builder.AddVertex(x + 1, 0, 0);
        builder.AddVertex(x, 1, 0);
        builder.AddVertex(x, 0, 1);
        builder.AddFace(a, b + 1, b);
        builder.AddFace(a, b, b + 2);
        builder.AddFace(b, b + 1, b + 2);
        builder.AddFace(a, b + 2, b + 1);
    }
    return builder.Commit();
}

/**
 * @brief Ensures invalid input cannot leave behind a previously accepted result.
 */
void Reject() {
    Soup plane;
    SoupShapes::PlaneGrid(&plane, 2, 2, 4, 4);
    const auto sheet = Tris::MakeFromSoup(&plane);
    TrisQuad   converter(sheet);
    RequireSurface(converter.Convert(64, true, true, false, false), "Legacy sheet");
    RequireSurface(!converter.Report().watertight_, "Sheet reported as closed");
    RequireSurface(!converter.Convert(64) && !converter.GetSoup(), "Open surface escaped");
    TrisQuadAsync worker(sheet);
    RequireSurface(worker.Convert(64) && !worker.GetSoup() && worker.IsFinish(), "Async sheet");
    RequireSurface(!worker.Convert(0) && !worker.GetSoup() && worker.IsFinish(), "Rejected job");
    for (auto input : {Contact(.4f, false), Contact(1, false), Contact(1, true)}) {
        TrisQuad bad(input);
        RequireSurface(
            !bad.Convert(128) && !bad.GetSoup() &&
                bad.Report().status_ == QuadStatus::INVALID_INPUT,
            "Embeddedness or fan violation");
    }
    TrisBuilder invalid;
    invalid.AddVertex(0, 0, 0);
    invalid.AddVertex(1, 1, 1);
    invalid.AddVertex(1, 2, 0);
    invalid.AddFace(0, 1, 7);
    RequireSurface(!TrisQuad(invalid.Commit()).Convert(8), "Bad triangle index");
}

/**
 * @brief Checks direct reuse, corner seams, volume compensation, ownership and invalid seeds.
 */
void Refit() {
    Soup box;
    SoupShapes::Cube(&box, 2, 2, 2);
    TrisQuad converter(Tris::MakeFromSoup(&box));
    RequireSurface(
        converter.Convert() && converter.Refit(*converter.GetSoup(), 1.e-6), "Exact self-refit");
    const auto saved = converter.GetSoup();
    Soup       seed(*saved);
    for (auto& point : seed.Vertices().View()) {
        point *= .91f;
    }
    std::vector<glm::vec2> uv(seed.FacesIndices().Count());
    for (size_t i = 0; i < uv.size(); ++i) {
        uv[i] = glm::vec2(float(i % 4), float(i / 4));
    }
    seed.SetFacesVerticesUV(uv.data(), uv.size() * sizeof(glm::vec2), true);
    seed.CalcVerticesNormal();
    const Soup original(seed);
    RequireSurface(converter.Refit(seed, .12, .01), "Volume-constrained fit");
    const auto result = converter.GetSoup();
    Inspect(result, 6);
    RequireSurface(
        std::ranges::equal(seed.Vertices().View(), original.Vertices().View()) &&
            std::ranges::equal(result->FacesIndices().View(), seed.FacesIndices().View()) &&
            std::ranges::equal(result->FacesVerticesUv().View(), uv) &&
            !std::ranges::equal(result->Vertices().View(), seed.Vertices().View()) &&
            !result->HasVerticesNormal() && seed.HasVerticesNormal() &&
            converter.Report().volume_error_ < .01,
        "Refit altered seam indices, seed, normals, or volume");
    RequireSurface(!converter.Refit(seed, -1) && !converter.GetSoup(), "Negative refit tolerance");
    seed.FacesIndices().View()[1] = seed.FacesIndices().View()[0];
    RequireSurface(!converter.Refit(seed) && !converter.GetSoup(), "Repeated corner accepted");
    Inspect(saved, 6);
    Inspect(result, 6);
}

/**
 * @brief Tests exact box corners, topology, budgets, invalid options and output ownership.
 */
void Box() {
    Soup box;
    SoupShapes::Cube(&box, 2, 2, 2);
    auto       input   = Tris::MakeFromSoup(&box);
    const auto initial = input->Vertices();
    const auto indices = input->Indices();
    TrisQuad   converter(input);
    RequireSurface(
        converter.Convert() && converter.Report().automatic_ && converter.Report().faces_ == 6,
        "Planar cube should need only six quads");
    RequireSurface(!converter.Convert(0) && !converter.GetSoup(), "Explicit zero became automatic");
    RequireSurface(converter.Convert(100) && !converter.Report().automatic_, "Rejected box");
    auto saved = converter.GetSoup();
    Inspect(saved, 100);
    const auto report = converter.Report();
    RequireSurface(
        report.watertight_ && report.feature_chains_ == 12 && report.faces_ == 96 &&
            report.min_jacobian_ > .999999 && report.volume_error_ < 1.e-7 &&
            report.edge_cv_ < 1.e-7 && report.source_error_ < 1.e-7 && report.result_error_ < 1.e-7,
        "Incorrect box geometry");
    for (size_t budget = 1; budget <= 32; ++budget) {
        RequireSurface(converter.Convert(budget) == (budget >= 6), "Wrong box feasibility");
        if (budget >= 6) {
            Inspect(converter.GetSoup(), budget);
        } else {
            RequireSurface(
                !converter.GetSoup() && converter.Report().status_ == QuadStatus::BUDGET,
                "Stale box");
        }
    }
    for (const QuadOptions& options : {
             QuadOptions{.max_faces_ = 0},
             QuadOptions{.max_faces_ = 100, .sharp_angle_ = 180},
             QuadOptions{
                         .max_faces_ = 100, .max_deviation_ = std::numeric_limits<double>::quiet_NaN()},
             QuadOptions{.max_faces_ = 100, .max_volume_error_ = -1},
             QuadOptions{.max_faces_ = 100, .guides_ = {{1, 99}}}
    }) {
        RequireSurface(!converter.Convert(options) && !converter.GetSoup(), "Bad options");
    }
    RequireSurface(input->Vertices() == initial && input->Indices() == indices, "Source mutation");
    Inspect(saved, 100);
}

/**
 * @brief Checks that a coplanar user guide survives resampling even without a normal jump.
 */
void Guide() {
    QuadCases::Geometry fixture(0, 48392);
    auto                input = fixture.Build();
    const auto          edge  = fixture.triangles_[0];
    QuadOptions         options{
                .max_faces_ = fixture.Budget(), .guides_ = {{edge[0], edge[1]}, {edge[1], edge[0]}}
    };
    TrisQuad converter(input);
    RequireSurface(converter.Convert(options), "Lost guide");
    Inspect(converter.GetSoup(), *options.max_faces_);
    for (auto i : options.guides_[0]) {
        const auto points = converter.GetSoup()->Vertices().View();
        RequireSurface(
            std::find(points.begin(), points.end(), input->Vertices()[i]) != points.end(),
            "Missing guide endpoint");
    }
    TrisQuadAsync worker(input);
    RequireSurface(worker.Convert(options), "Guide worker");
    options.guides_.clear();
    Inspect(worker.GetSoup(), fixture.Budget());
}

/**
 * @brief Requires a continuous surface bound and rejects a one-cell shortage atomically.
 */
void Preserve() {
    QuadCases::Geometry fixture(5169, 20261218);
    const auto          input   = fixture.Build();
    const auto          initial = input->Vertices();
    const auto          indices = input->Indices();
    TrisQuad            converter(input);
    RequireSurface(
        converter.Convert(QuadOptions{.preserve_triangles_ = true}), "Exact subdivision rejected");
    const auto report = converter.Report();
    const auto saved  = converter.GetSoup();
    RequireSurface(
        report.faces_ == 144 && report.surface_bound_ &&
            *report.surface_bound_ <= report.scale_ * 1.e-6,
        "Missing continuous bound");
    const auto points = saved->Vertices().View();
    RequireSurface(
        points.size() >= initial.size() &&
            std::equal(initial.begin(), initial.end(), points.begin()),
        "Moved source vertex");
    RequireSurface(
        !converter.Convert(QuadOptions{.max_faces_ = 143, .preserve_triangles_ = true}) &&
            converter.Report().status_ == QuadStatus::BUDGET && !converter.GetSoup(),
        "Incomplete subdivision published");
    RequireSurface(
        input->Vertices() == initial && input->Indices() == indices, "Changed input geometry");
    Inspect(saved, 144);
}

/**
 * @brief Checks contact localization and clearing of flags between two projections.
 */
void Contacts() {
    std::array<glm::vec3, 12> points{
        {{0, 0, 0},
         {1, 0, 0},
         {1, 1, 0},
         {0, 1, 0},
         {.5f, .2f, -1},
         {.5f, .8f, -1},
         {.5f, .8f, 1},
         {.5f, .2f, 1},
         {4, 0, 0},
         {5, 0, 0},
         {5, 1, 0},
         {4, 1, 0}}
    };
    constexpr std::array<uint32_t, 12> kIds{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    std::array<unsigned char, 3>       hits{};
    RequireSurface(
        !XOS::TS::Detail::MarkQuadContacts(points, kIds, hits) && hits[0] && hits[1] && !hits[2],
        "Wrong contact region");
    for (size_t i = 4; i < 8; ++i) {
        points[i].x += 2;
    }
    RequireSurface(
        XOS::TS::Detail::MarkQuadContacts(points, kIds, hits) && !hits[0] && !hits[1] && !hits[2],
        "Stale contacts");

    /*
     * Three adjacent quads from a folded scan. Splitting the twist
     * across its other diagonal exposes contact with two neighbors.
     */
    const std::array<glm::vec3, 8> folded{
        {{2.75564671f, -1.36391485f, 1.17543161f},
         {2.8907671f, -1.29206502f, 1.38891053f},
         {2.89600086f, -1.35288846f, 1.38529193f},
         {2.8276248f, -1.43064892f, 1.2006737f},
         {2.82989597f, -1.36607301f, 1.37303853f},
         {2.90248919f, -1.3344053f, 1.42013526f},
         {2.89315295f, -1.39752281f, 1.36872411f},
         {2.94250894f, -1.38573265f, 1.28455174f}}
    };
    constexpr std::array<uint32_t, 12> kFoldedIds{0, 1, 2, 3, 4, 3, 2, 5, 0, 3, 6, 7};
    RequireSurface(
        XOS::TS::Detail::MarkQuadContacts(folded, kFoldedIds, hits) &&
            !XOS::TS::Detail::MarkQuadContacts(folded, kFoldedIds, hits, true) && hits[0] &&
            hits[1] && hits[2],
        "Alternate diagonal hid a folded contact");
}

/**
 * @brief Exercises guarded coarsening and resampling of a twisted shell and multiple islands.
 */
void Scans() {
    for (unsigned id : {2u, 9u, 16u}) {
        QuadCases::Geometry fixture(id, 20261218);
        const auto          input = fixture.Build();
        TrisQuad            converter(input);
        QuadOptions options{.max_faces_ = 48, .max_deviation_ = .4, .preserve_sharp_ = false};
        RequireSurface(converter.Convert(options), "Scan reduction failed");
        Inspect(converter.GetSoup(), 48);
        const auto report = converter.Report();
        RequireSurface(
            report.watertight_ && report.min_jacobian_ > .04 &&
                std::max(report.source_error_, report.result_error_) <= .4,
            "Invalid scan audit");
        options.simplify_singularities_ = true;
        RequireSurface(converter.Convert(options), "Direction cancellation lost the fallback");
        Inspect(converter.GetSoup(), 48);
        const auto after = converter.Report();
        RequireSurface(
            after.faces_ == report.faces_ && after.source_error_ <= report.source_error_ &&
                after.result_error_ <= report.result_error_ &&
                after.irregular_vertices_ <= report.irregular_vertices_,
            "Direction cancellation lost shape or increased pole count");
        options.max_deviation_ = 1.e-7;
        RequireSurface(
            !converter.Convert(options) && !converter.GetSoup(), "Unverified scan escaped");
    }
}

/**
 * @brief Checks two-cap profile sampling, winding, coverage and continuous tracks.
 */
void Profile() {
    constexpr unsigned kRows = 28, kColumns = 52;
    TrisBuilder        builder;
    builder.AddVertex(0, 0, -1.7);
    for (unsigned i = 1; i < kRows; ++i) {
        const auto u      = .5 * QuadCases::kTurn * (double(i) / kRows - .5);
        const auto radius = std::cos(u) * (.68 - .32 * std::cos(4 * u) + .09 * std::sin(u));
        for (unsigned j = 0; j < kColumns; ++j) {
            const auto v = QuadCases::kTurn * j / kColumns;
            builder.AddVertex(radius * std::cos(v), radius * std::sin(v), 1.7 * std::sin(u));
        }
    }
    constexpr unsigned kTop = 1 + (kRows - 1) * kColumns;
    builder.AddVertex(0, 0, 1.7);
    for (unsigned j = 0; j < kColumns; ++j) {
        const auto next = (j + 1) % kColumns;
        builder.AddFace(0, 1 + next, 1 + j);
        builder.AddFace(kTop, kTop - kColumns + j, kTop - kColumns + next);
        for (unsigned i = 0; i < kRows - 2; ++i) {
            const auto a = 1 + i * kColumns + j, b = 1 + i * kColumns + next;
            if ((i + j) % 2) {
                builder.AddFace(a, b, b + kColumns);
                builder.AddFace(a, b + kColumns, a + kColumns);
            } else {
                builder.AddFace(a, b, a + kColumns);
                builder.AddFace(b, b + kColumns, a + kColumns);
            }
        }
    }

    const auto  input = builder.Commit();
    TrisQuad    converter(input);
    QuadOptions options{.max_faces_ = 640, .max_deviation_ = .16, .preserve_sharp_ = false};
    options.refine_shape_ = false;
    RequireSurface(converter.Convert(options), "Failed to produce a preview");
    const auto preview    = converter.GetSoup();
    options.refine_shape_ = true;
    RequireSurface(converter.Convert(options), "Missing capped grid");
    const auto report = converter.Report();
    auto       result = converter.GetSoup();
    Inspect(result, 640);
    Detail::Grid::Field original;
    original.points_.assign(input->Vertices().begin(), input->Vertices().end());
    original.corners_.assign(input->Indices().begin(), input->Indices().end());
    const Detail::TriangleProjector source(input->Vertices(), input->Indices());
    const auto                      before = Detail::Grid::MeasureDense(original, source, *preview);
    const auto                      after  = Detail::Grid::MeasureDense(original, source, *result);
    RequireSurface(
        before && after && after->rms_ <= before->rms_ && after->source_ <= before->source_ &&
            after->result_ <= before->result_ &&
            std::ranges::equal(preview->FacesIndices().View(), result->FacesIndices().View()),
        "Refinement lost shape or changed the profile layout");

    const auto traces = TraceEdges(*result);
    RequireSurface(
        report.irregular_vertices_ == 8 && traces.short_edges_ == 0 && traces.run_mean_ > 20 &&
            report.volume_error_ < 1.e-4 && report.min_jacobian_ > .4,
        "Interrupted profile tracks");
    /*
     * Give the fixed-layout solver a shrunken and uneven copy. A more
     * accurate silhouette must not come at the expense of edge flow.
     */
    Soup seed(*result);
    for (auto& p : seed.Vertices().View()) {
        p *= .92f + .028f * std::sin(p.z * 17.f);
    }
    QuadReport initial;
    RequireSurface(Detail::Grid::MeasureCells(seed, initial), "Invalid profile fixture");
    const auto old = TraceEdges(seed);
    RequireSurface(converter.Refit(seed, .08, .02), "Profile fit outside tolerance");
    const auto fitted  = converter.GetSoup();
    const auto quality = converter.Report();
    const auto flow    = TraceEdges(*fitted);
    RequireSurface(
        std::ranges::equal(seed.FacesIndices().View(), fitted->FacesIndices().View()) &&
            flow.runs_ == old.runs_ && flow.cycles_ == old.cycles_ &&
            flow.turn_rms_deg_ <= old.turn_rms_deg_ && quality.area_cv_ <= initial.area_cv_ &&
            quality.edge_cv_ <= initial.edge_cv_ &&
            quality.min_jacobian_ >= initial.min_jacobian_ &&
            quality.max_aspect_ <= initial.max_aspect_ &&
            std::max(quality.source_error_, quality.result_error_) < .08 &&
            quality.volume_error_ < .02,
        "Refit worsened the layout");
    Inspect(fitted, 640);
    options.max_deviation_ = 1.e-7;
    RequireSurface(
        !converter.Convert(options) && !converter.GetSoup(), "Invalid profile was published");
    Inspect(result, 640);
}

/**
 * @brief Verifies complete periodic transport when no source ring has the same size as its
 * neighbors.
 */
void UnequalRings() {
    constexpr unsigned              kRows = 72;
    TrisBuilder                     builder;
    std::array<unsigned, kRows + 1> offset{};
    for (unsigned i = 0; i < kRows; ++i) {
        const auto count = 16 + i % 3;
        const auto u     = QuadCases::kTurn * i / kRows;
        for (unsigned j = 0; j < count; ++j) {
            const auto v = QuadCases::kTurn * j / count;
            const auto r = 2 + .27 * std::cos(v);
            builder.AddVertex(r * std::cos(u), r * std::sin(u), .27 * std::sin(v));
        }
        offset[i + 1] = offset[i] + count;
    }

    /*
     * Advance each boundary by one vertex at a time. The seam joins
     * two different sample counts and has no matching face diagonal.
     */
    for (unsigned row = 0; row < kRows; ++row) {
        const auto next = (row + 1) % kRows;
        const auto m = offset[row + 1] - offset[row], n = offset[next + 1] - offset[next];
        unsigned   i = 0, j = 0;
        while (i < m || j < n) {
            const auto a = offset[row] + i % m, b = offset[next] + j % n;
            if ((2 * i + 1) * n <= (2 * j + 1) * m) {
                ++i;
                builder.AddFace(a, b, offset[row] + i % m);
            } else {
                ++j;
                builder.AddFace(a, b, offset[next] + j % n);
            }
        }
    }

    TrisQuad          converter(builder.Commit());
    const QuadOptions options{.max_faces_ = 320, .max_deviation_ = .16, .preserve_sharp_ = false};
    RequireSurface(converter.Convert(options), "Unequal contour conversion failed");
    const auto& report = converter.Report();
    const auto  tracks = TraceEdges(*converter.GetSoup());
    RequireSurface(
        report.irregular_vertices_ == 0 && report.volume_error_ < .02 &&
            tracks.runs_ == tracks.cycles_ && tracks.short_edges_ == 0 && tracks.run_mean_ > 12,
        "Interrupted transported tracks");
    Inspect(converter.GetSoup(), 320);
}

/**
 * @brief Exercises a closed winding with deliberately nonplanar, unequal cross sections.
 */
void UnstructuredCover() {
    constexpr unsigned              kRows  = 77;
    constexpr size_t                kLimit = 376;
    std::array<unsigned, kRows + 1> offset{};
    TrisBuilder                     builder;
    for (unsigned i = 0; i < kRows; ++i) {
        const auto count = 15 + i % 4;
        offset[i + 1]    = offset[i] + count;
        for (unsigned j = 0; j < count; ++j) {
            const auto v = QuadCases::kTurn * j / count;
            const auto u = QuadCases::kTurn * (i + .18 * std::cos(3 * v + i)) / kRows;
            const auto r = 2 + .39 * std::cos(v);
            builder.AddVertex(
                r * std::cos(u), r * std::sin(u), .39 * std::sin(v) + .27 * std::cos(3 * u));
        }
    }
    for (unsigned row = 0; row < kRows; ++row) {
        const auto next = (row + 1) % kRows;
        const auto m = offset[row + 1] - offset[row], n = offset[next + 1] - offset[next];
        unsigned   i = 0, j = 0;
        while (i < m || j < n) {
            const auto a = offset[row] + i % m, b = offset[next] + j % n;
            if ((2 * i + 1) * n <= (2 * j + 1) * m) {
                ++i;
                builder.AddFace(a, b, offset[row] + i % m);
            } else {
                ++j;
                builder.AddFace(a, b, offset[next] + j % n);
            }
        }
    }
    const auto          input = builder.Commit();
    Detail::Grid::Field field, domain;
    field.points_.assign(input->Vertices().begin(), input->Vertices().end());
    field.corners_.assign(input->Indices().begin(), input->Indices().end());
    const Detail::TriangleProjector source(input->Vertices(), input->Indices());
    RequireSurface(field.Prepare(kLimit, false, true, false), "Invalid periodic fixture");
    const auto cells = Detail::Grid::CoverGrid(field, kLimit, 1., domain);
    RequireSurface(
        cells.size() > kLimit * .9 && cells.size() <= kLimit &&
            domain.points_.size() == cells.size(),
        "Missing crossings in the periodic chart");
    auto grid = Detail::Grid::Resample(source, domain, cells, false, true, true, cells.size());
    Inspect(grid, kLimit);
    const auto flow = TraceEdges(*grid);
    RequireSurface(
        flow.runs_ == flow.cycles_ && flow.short_edges_ == 0, "Open or discontinuous seam");

    /*
     * Refuse charts which cannot represent the supplied constraints,
     * including a missing twin and an undersampled period. Keep the
     * previous chart intact on rejection.
     */
    const auto saved = domain.points_;
    RequireSurface(Detail::Grid::CoverGrid(field, 8, 1., domain).empty(), "Undersampled grid");
    field.constraints_.insert(Detail::Grid::Key(field.corners_[0], field.corners_[1]));
    RequireSurface(Detail::Grid::CoverGrid(field, kLimit, 1., domain).empty(), "Guide was ignored");
    field.constraints_.clear();
    field.twin_[0] = 0;
    RequireSurface(
        Detail::Grid::CoverGrid(field, kLimit, 1., domain).empty() && domain.points_ == saved,
        "Open chart overwrote its predecessor");

    QuadOptions options{.max_faces_ = kLimit, .max_deviation_ = .18, .preserve_sharp_ = false};
    TrisQuad    job(input);
    RequireSurface(job.Convert(options), "Nonplanar scan rejected");
    const auto result = job.GetSoup();
    Inspect(result, kLimit);
    const auto report = job.Report();
    RequireSurface(
        !report.irregular_vertices_ && report.volume_error_ < 1.e-5 && report.min_jacobian_ > .8 &&
            TraceEdges(*result).run_mean_ > 12,
        "Poor periodic flow");
    options.max_deviation_ = 1.e-8;
    RequireSurface(!job.Convert(options) && !job.GetSoup(), "Over-tolerance grid published");
    Inspect(result, kLimit);
}

/**
 * @brief Verifies periodic resampling on a dense torus with a nonplanar centerline.
 */
void Periodic() {
    constexpr unsigned kRows = 384, kColumns = 144;
    TrisBuilder        builder;
    builder.PreallocVerticesMem(kRows * kColumns);
    builder.PreallocIndicesMem(6 * kRows * kColumns);
    for (unsigned i = 0; i < kRows; ++i) {
        const double u = QuadCases::kTurn * i / kRows;
        for (unsigned j = 0; j < kColumns; ++j) {
            const double v = QuadCases::kTurn * j / kColumns;
            const double r = 3 + std::cos(v);
            builder.AddVertex(
                r * std::cos(u), r * std::sin(u), std::sin(v) + .42 * std::cos(3 * u));
        }
    }
    for (unsigned i = 0; i < kRows; ++i) {
        for (unsigned j = 0; j < kColumns; ++j) {
            const unsigned a = i * kColumns + j, b = ((i + 1) % kRows) * kColumns + j;
            const unsigned c = ((i + 1) % kRows) * kColumns + (j + 1) % kColumns,
                           d = i * kColumns + (j + 1) % kColumns;
            if ((i + j) % 2) {
                builder.AddFace(a, b, c);
                builder.AddFace(a, c, d);
            } else {
                builder.AddFace(a, b, d);
                builder.AddFace(d, b, c);
            }
        }
    }
    TrisQuad converter(builder.Commit());
    RequireSurface(converter.Convert(), "Automatic periodic reduction");
    const auto report = converter.Report();
    RequireSurface(
        report.estimated_faces_ < 4000 && report.irregular_vertices_ == 0 &&
            report.min_jacobian_ > .8 && report.volume_error_ < .01 && report.edge_cv_ < .18,
        "Distorted periodic layout");
    const auto traces = TraceEdges(*converter.GetSoup());
    RequireSurface(
        traces.runs_ && traces.runs_ == traces.cycles_ && traces.short_edges_ == 0 &&
            traces.run_mean_ > 4,
        "Periodic edge loop interrupted");
    Inspect(converter.GetSoup(), report.estimated_faces_);
    RequireSurface(converter.Convert(800), "Budgeted periodic reduction");
    Inspect(converter.GetSoup(), 800);
    const QuadOptions scan{.max_faces_ = 320, .max_deviation_ = .4, .preserve_sharp_ = false};
    RequireSurface(
        converter.Convert(scan) && converter.Report().volume_error_ < .015 &&
            converter.Report().irregular_vertices_ == 0,
        "Periodic scan shrank at a low budget");
    Inspect(converter.GetSoup(), 320);
}

/**
 * @brief Checks angular defects, feature locks and tangent orthogonality separately from
 * extraction.
 */
void Directions() {
    Soup sphere;
    SoupShapes::Sphere(&sphere, 1, 64, 32);
    const auto          input = Tris::MakeFromSoup(&sphere);
    Detail::Grid::Field field;
    const auto&         points  = input->Vertices();
    const auto&         indices = input->Indices();
    field.points_.assign(points.begin(), points.end());
    field.corners_.assign(indices.begin(), indices.end());
    RequireSurface(
        field.Prepare(5000, false, true, false) && field.Optimize(true) > 0,
        "No removable quarter-turn defects");
    for (size_t f = 0; f < field.directions_.size(); ++f) {
        const auto d = field.directions_[f];
        RequireSurface(
            std::abs(glm::length(d) - 1.) < 1.e-9 &&
                std::abs(glm::dot(d, field.normals_[f])) < 1.e-9,
            "Non-tangent field");
    }
    field.guides_.push_back({indices[0], indices[1]});
    RequireSurface(
        field.Prepare(5000, false, true, false) && !field.Optimize(true),
        "Changed a protected direction");
}

/**
 * @brief Exercises aggressive reduction and a geometrically impossible accuracy request.
 */
void Sphere() {
    Soup sphere;
    SoupShapes::Sphere(&sphere, 1, 64, 32);
    auto     input = Tris::MakeFromSoup(&sphere);
    TrisQuad converter(input);
    RequireSurface(converter.Convert(), "Automatic sphere");
    const auto automatic = converter.Report();
    RequireSurface(
        automatic.automatic_ && automatic.estimated_faces_ > 6 &&
            automatic.estimated_faces_ < input->IndicesCount() / 6,
        "Unreasonable sphere estimate");
    Inspect(converter.GetSoup(), automatic.face_limit_);
    TrisQuadAsync worker(input);
    RequireSurface(
        worker.Convert() && worker.Report().faces_ == automatic.faces_ && worker.IsFinish(),
        "Unexpected asynchronous estimate");
    Inspect(worker.GetSoup(), automatic.face_limit_);
    RequireSurface(converter.Convert(100), "Reduced sphere");
    Inspect(converter.GetSoup(), 100);
    const auto report = converter.Report();
    RequireSurface(
        report.faces_ == 96 && report.irregular_vertices_ == 8 && report.min_jacobian_ > .75 &&
            report.volume_error_ < .1 && report.source_error_ < .06,
        "Polar distortion");
    Soup reduced(*converter.GetSoup());
    for (auto& p : reduced.Vertices().View()) {
        p *= .9f;
    }
    RequireSurface(
        converter.Refit(reduced, .12, .01) && converter.Report().volume_error_ < .01 &&
            converter.Report().source_error_ < .12,
        "Curved shell volume recovery");
    Inspect(converter.GetSoup(), 100);
    RequireSurface(
        !converter.Refit(reduced, 1.e-7) && !converter.GetSoup(), "Tight refit tolerance ignored");
    RequireSurface(
        !converter.Convert(QuadOptions{.max_faces_ = 100, .max_deviation_ = 1.e-6}) &&
            !converter.GetSoup(),
        "Impossible deviation accepted");
}

}

/**
 * @brief Runs the solid API checks independently of the legacy surface regression.
 * @return Zero if all checks pass.
 */
int main() {
    Reject();
    Factorization();
    OrganicAtlas();
    AtlasPreview();
    Box();
    Refit();
    Guide();
    Preserve();
    Contacts();
    Scans();
    Directions();
    Sphere();
    Profile();
    UnequalRings();
    UnstructuredCover();
    Periodic();
    for (unsigned id : {5101u, 25217u, 33037u, 51685u, 60977u, 2419u}) {
        QuadCases::Geometry fixture(id, id == 2419 ? 48392 : 20261218);
        TrisQuad            converter(fixture.Build());
        RequireSurface(converter.Convert(fixture.Budget()), "Failed residual-pair regression");
        Inspect(converter.GetSoup(), fixture.Budget());
        RequireSurface(converter.Convert(), "Automatic residual-pair regression");
        Inspect(converter.GetSoup(), converter.Report().face_limit_);
    }
    return 0;
}
