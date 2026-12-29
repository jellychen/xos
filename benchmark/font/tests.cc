/**
 * @file tests.cc
 * @brief Verifies face ownership, contour fidelity and closed oriented font solids.
 */

#include "intersections.h"
#include "components/font/pipeline.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

namespace {

using namespace XOS::Font;

/**
 * @brief Keep invariant checks active in optimized builds.
 * @param condition Expected predicate.
 * @param message Failure diagnostic.
 * @throws std::runtime_error On a failed check.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Independently check vertex links, winding, volume and geometric degeneracy.
 * @param mesh Complete closed triangle surface.
 * @param depth Expected thickness centered about the XY plane.
 * @return Positive signed volume in cubic model units.
 * @throws std::runtime_error If any surface invariant is violated.
 * @throws std::bad_alloc If adjacency storage cannot grow.
 */
double Audit(const Mesh& mesh, double depth) {
    /*
     * Each triangle contributes a directed arc to the link of each incident vertex.
     * One cycle per link excludes pinches as well as open and multiply used edges.
     */
    const auto&                               positions = mesh.positions_;
    std::vector<std::map<unsigned, unsigned>> links(positions.size());
    double                                    volume = 0.0;
    Check(!positions.empty(), "empty mesh");
    Check(positions.front()[2] == -depth / 2 && positions.back()[2] == depth / 2, "cap heights");
    Check(
        std::set(positions.begin(), positions.end()).size() == positions.size(), "duplicate point");
    for (const auto& face : mesh.triangles_) {
        for (int i = 0; i < 3; ++i) {
            Check(face[i] < positions.size(), "index out of range");
            Check(
                links[face[i]].emplace(face[(i + 1) % 3], face[(i + 2) % 3]).second,
                "duplicate oriented edge");
        }

        /*
         * Accumulate signed tetrahedra from the origin using unnormalized normals.
         */
        const auto& [ax, ay, az] = positions[face[0]];
        const auto& [bx, by, bz] = positions[face[1]];
        const auto& [cx, cy, cz] = positions[face[2]];
        const double nx          = (by - ay) * (cz - az) - (bz - az) * (cy - ay);
        const double ny          = (bz - az) * (cx - ax) - (bx - ax) * (cz - az);
        const double nz          = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        Check(std::hypot(nx, ny, nz) > 0.0, "degenerate triangle");
        volume += ax * nx + ay * ny + az * nz;
    }
    for (auto& link : links) {
        Check(link.size() >= 3, "isolated vertex or collapsed fan");

        /*
         * Remove each visited arc. A premature return leaves a second fan behind.
         */
        const auto start   = link.begin()->first;
        auto       current = start;
        do {
            /*
             * An absent successor means the opposite half edge is missing.
             */
            const auto arc = link.find(current);
            Check(arc != link.end(), "open edge");
            current = arc->second;
            link.erase(arc);
        } while (current != start);
        Check(link.empty(), "disconnected vertex link");
    }
    Check(std::isfinite(volume) && volume > 0.0, "invalid orientation or volume");
    Check(!Test::HasIntersection(mesh), "nonincident triangle contact");
    return volume / 6.0;
}

/**
 * @brief Exercise nearly aligned strokes and counters separated by vertical gaps.
 * @throws std::runtime_error If a sweep drops a stroke, hole or rim.
 * @throws std::bad_alloc If the geometry or audit buffers cannot grow.
 */
void CheckSweeps() {
    /*
     * Reduced from a broken cap fan found by the CJK sweep. The narrow tip
     * must survive the alternative sweep direction without an offset repair.
     */
    const Outline tip = {
        {Verb::MOVE,      {525, -102}},
        {Verb::LINE,    {862.75, 240}},
        {Verb::LINE,       {180, 529}},
        {Verb::LINE,       {180, 526}},
        {Verb::LINE, {144.25, 526.25}},
        {Verb::LINE,        {56, 445}},
        {Verb::LINE,       {180, 453}},
        {Verb::LINE,       {180, 124}}
    };
    const auto sharp = Extrude(tip);
    Check(
        sharp && sharp->positions_.size() == 16 && std::abs(Audit(*sharp, 1) - 241407.0) < 0.01,
        "aligned cap fan");

    /*
     * Each block has an outer square and a clockwise hole. Check both the
     * exact straight volume and agreement with one isolated rounded block.
     * The last block sets the same quantization grid as the complete run.
     */
    constexpr unsigned kBlocks = 32;
    Outline            line;
    for (unsigned i = 0; i < kBlocks; ++i) {
        const double x = 8.0 * i + 4;
        line.insert(
            line.end(),
            {
                {Verb::MOVE,     {x, 0}},
                {Verb::LINE, {x + 4, 0}},
                {Verb::LINE, {x + 4, 4}},
                {Verb::LINE,     {x, 4}},
                {Verb::MOVE, {x + 1, 1}},
                {Verb::LINE, {x + 1, 3}},
                {Verb::LINE, {x + 3, 3}},
                {Verb::LINE, {x + 3, 1}}
        });
    }
    for (const unsigned segments : {0U, 1U, 4U}) {
        const Extrusion settings{
            .radius_         = segments ? 0.2 : 0.0,
            .bevel_segments_ = segments,
            .corner_radius_  = segments ? 0.25 : 0.0};
        const auto block = Extrude(std::span(line).last(8), settings);
        const auto run   = Extrude(line, settings);
        Check(block && run && run->rim_segments_ == segments, "separated blocks");
        const auto volume = Audit(*run, 1);
        Check(segments != 0 || std::abs(volume - 12.0 * kBlocks) < 0.001, "lost counter");
        Check(std::abs(volume - Audit(*block, 1) * kBlocks) < 0.001, "changed block volume");
        Check(run->positions_.size() == block->positions_.size() * kBlocks, "lost block vertex");
    }
}

/**
 * @brief Test overlapping shapes, hole winding and the exact half-depth rim.
 * @throws std::runtime_error If volume, sampling or validity checks fail.
 * @throws std::bad_alloc If geometry allocation fails.
 */
void CheckGeometry() {
    /*
     * Positive controls ensure the independent checker finds coplanar overlap and
     * a transverse crossing before relying on it to audit the generated solids.
     */
    Mesh overlap;
    overlap.positions_ = {
        {0, 0, 0},
        {3, 0, 0},
        {0, 3, 0},
        {1, 1, 0},
        {3, 1, 0},
        {1, 3, 0}
    };
    overlap.triangles_ = {
        {0, 1, 2},
        {3, 4, 5}
    };
    Check(Test::HasIntersection(overlap), "missed coplanar contact");
    overlap.positions_[3][2] = -1;
    overlap.positions_[4][2] = 2;
    overlap.positions_[5][2] = 2;
    Check(Test::HasIntersection(overlap), "missed transverse contact");

    /*
     * Two overlapping rectangles form a 6 by 4 block with a 2 by 2 counter.
     */
    const Outline path = {
        {Verb::MOVE, {0, 0}},
        {Verb::LINE, {5, 0}},
        {Verb::LINE, {5, 4}},
        {Verb::LINE, {0, 4}},
        {Verb::MOVE, {4, 0}},
        {Verb::LINE, {6, 0}},
        {Verb::LINE, {6, 4}},
        {Verb::LINE, {4, 4}},
        {Verb::MOVE, {1, 1}},
        {Verb::LINE, {1, 3}},
        {Verb::LINE, {3, 3}},
        {Verb::LINE, {3, 1}}
    };
    const auto straight = Extrude(path);
    Check(straight && std::abs(Audit(*straight, 1) - 20) < 1e-6, "nonzero union or hole");

    /*
     * The middle wall disappears at half depth, so there are exactly seven rings.
     */
    const auto round = Extrude(path, {.radius_ = 10.0, .bevel_segments_ = 3});
    Check(round && round->positions_.size() == 8 * 7, "equator duplication");
    Check(Audit(*round, 1) < 20, "inward bevel");

    /*
     * A synthetic cubic exercises the same path as a CFF glyph on all platforms.
     */
    const Outline arch = {
        {Verb::MOVE, {0, 0}},
        {Verb::CUBIC, {4, 0}, {0, 3}, {4, 3}},
        {Verb::LINE, {0, 0}}
    };
    const auto coarse = Extrude(arch, {.curve_segments_ = 3});
    const auto fine   = Extrude(arch, {.curve_segments_ = 16});
    Check(coarse && fine && Audit(*fine, 1) > Audit(*coarse, 1), "cubic refinement");

    /*
     * Limit both automatic and explicit sampling. Straight commands contribute
     * no interior points even at the highest sampling setting.
     */
    const auto limited = Extrude(arch, {.max_curve_segments_ = 3, .extrude_ = false});
    const auto fixed =
        Extrude(arch, {.curve_segments_ = 32, .max_curve_segments_ = 3, .extrude_ = false});
    Check(
        limited && fixed && limited->positions_.size() == 4 &&
            limited->positions_ == fixed->positions_,
        "curve segment limit");
    const auto rectangle =
        Extrude(std::span(path).first(4), {.curve_segments_ = 1024, .extrude_ = false});
    Check(
        rectangle && rectangle->positions_.size() == 4 && rectangle->triangles_.size() == 2,
        "lines were subdivided");

    /*
     * Equal endpoint tangents on an S curve do not cancel its two interior turns.
     * Lowering the threshold must refine it without violating a non-power-of-two budget.
     */
    const Outline wave = {
        {Verb::MOVE, {0, 0}},
        {Verb::CUBIC, {6, 0}, {2, 2}, {4, -2}},
        {Verb::LINE, {6, -3}},
        {Verb::LINE, {0, -3}}
    };
    const auto loose = Extrude(wave, {.curvature_threshold_ = 4.0, .extrude_ = false});
    const auto tight =
        Extrude(wave, {.max_curve_segments_ = 7, .curvature_threshold_ = 0.01, .extrude_ = false});
    Check(
        loose && tight && loose->positions_.size() == 4 && tight->positions_.size() > 4 &&
            tight->positions_.size() <= 10,
        "inflection budget");
    const Outline bend = {
        {Verb::MOVE, {0, 0}},
        {Verb::QUADRATIC, {4, 0}, {0, 2}},
        {Verb::LINE, {4, -2}},
        {Verb::LINE, {0, -2}}
    };
    const auto mild   = Extrude(bend, {.curvature_threshold_ = 2.5, .extrude_ = false});
    const auto curved = Extrude(bend, {.curvature_threshold_ = 0.2, .extrude_ = false});
    Check(
        mild && curved && mild->positions_.size() == 4 && curved->positions_.size() > 4,
        "quadratic threshold");

    /*
     * All three sampling policies must enforce the absolute sixteen-chord budget.
     */
    for (const auto& settings : {
             Extrusion{.curve_segments_ = 300, .max_curve_segments_ = 300},
             Extrusion{.curvature_threshold_ = 1e-8},
             Extrusion{.tolerance_ = 1e-8}
    }) {
        const auto capped = Extrude(arch, settings);
        Check(capped && capped->positions_.size() == 34, "hard sixteen-chord limit");
    }

    /*
     * Two triangles meeting at the crossing would otherwise share a whole vertical
     * edge. Validate the repaired footprint and the two separate vertex fans.
     */
    const Outline crossing = {
        {Verb::MOVE, {0, 0}},
        {Verb::LINE, {2, 2}},
        {Verb::LINE, {0, 2}},
        {Verb::LINE, {2, 0}}
    };
    const auto split = Extrude(crossing, {.radius_ = 0.15});
    Check(split && split->rim_depth_ > 0 && Audit(*split, 1) > 0, "crossing repair");
    const auto opening = Extrude(path, {.corner_radius_ = 0.25});
    Check(opening && opening->corner_radius_ > 0 && Audit(*opening, 1) < 20, "corner opening");

    /*
     * Invalid settings and contours must never return partially assembled solids.
     */
    Check(!Extrude(path, {.depth_ = 0}), "zero depth");
    Check(!Extrude(path, {.radius_ = -1}), "negative radius");
    Check(!Extrude(path, {.max_curve_segments_ = 0}), "empty curve budget");
    Check(!Extrude(path, {.bevel_segments_ = 257}), "excessive rim sampling");
    Check(!Extrude(std::span(path).subspan(1)), "missing move");
    Check(!Extrude(std::span(path).first(2)), "line without fill");
}

/**
 * @brief Verify cache invalidation and all four surface modes.
 * @param font Loaded Inter fixture retained by the builder.
 * @throws std::runtime_error If an edit returns stale or invalid geometry.
 * @throws std::bad_alloc If geometry cannot be allocated.
 */
void CheckPipeline(const FontHandle& font) {
    /*
     * No face is selected by default. The pipeline owns both font and text once set.
     */
    Pipeline pipeline;
    Check(!pipeline.GetMesh(), "empty builder");
    const auto flat =
        pipeline.SetFont(font).SetSize(24).SetText("B8").SetExtrusion(false).GetMesh();
    Check(flat && !flat->positions_.empty(), "planar fill");
    for (const auto& [a, b, c] : flat->triangles_) {
        /*
         * Planar output must have positive winding and no artificial thickness.
         */
        const auto& p = flat->positions_[a];
        const auto& q = flat->positions_[b];
        const auto& r = flat->positions_[c];
        Check(
            p[2] == 0.0 && q[2] == 0.0 && r[2] == 0.0 &&
                (q[0] - p[0]) * (r[1] - p[1]) > (q[1] - p[1]) * (r[0] - p[0]),
            "flat triangle");
    }

    /*
     * Changing the rim while flat must not trigger any planar work.
     */
    Check(pipeline.SetBevel(Bevel::CHAMFER, 0.25).GetMesh() == flat, "flat cache");
    const auto cut   = pipeline.SetExtrusion(true, 2).GetMesh();
    const auto round = pipeline.SetBevel(Bevel::ROUND, 0.25, 5).GetMesh();
    const auto sharp = pipeline.SetBevel(Bevel::NONE).GetMesh();
    Check(cut && round && sharp, "solid modes");
    Check(
        cut->positions_.size() == 4 * flat->positions_.size() &&
            round->positions_.size() == 12 * flat->positions_.size() &&
            sharp->positions_.size() == 2 * flat->positions_.size(),
        "rim stations");
    Check(
        Audit(*cut, 2) < Audit(*round, 2) && Audit(*round, 2) < Audit(*sharp, 2),
        "rim volume ordering");
    Check(pipeline.SetFont(font).SetText("B8").SetSize(24).GetMesh() == sharp, "mesh cache");

    /*
     * Opening a narrow stroke with an oversized tool must adapt rather than lose a glyph.
     */
    const auto softened = pipeline.SetCornerRadius(30).SetBevel(Bevel::ROUND, 0.2).GetMesh();
    Check(
        softened && softened->corner_radius_ > 0 && softened->corner_radius_ < 30 &&
            softened->rim_depth_ > 0 && Audit(*softened, 2) > 0,
        "adaptive opening");
    const auto changed = pipeline.SetCornerRadius(0).SetCurveSegments(3).SetText("O").GetMesh();
    Check(changed && changed != softened && Audit(*changed, 2) > 0, "resampling");
    /*
     * A lower hard limit supersedes the previously selected fixed count.
     */
    const auto limited = pipeline.SetMaxCurveSegments(2).GetMesh();
    Check(limited && limited->positions_.size() < changed->positions_.size(), "pipeline limit");
    /*
     * Switching from fixed chords to an angular threshold reuses the Béziers.
     */
    const auto angular = pipeline.SetMaxCurveSegments(16).SetCurvatureThreshold(0.04).GetMesh();
    Check(
        angular && angular->positions_.size() > limited->positions_.size() &&
            Audit(*angular, 2) > 0,
        "angular sampling");
    /*
     * One model-space error target controls both automatic curve and rim sampling.
     * For a half-unit radius the least count below 0.02 sagitta is three.
     */
    Pipeline   simple(font, "B8", 24);
    const auto source = simple.GetOutline();
    const auto preview =
        simple.SetTolerance(0.02).SetExtrusion(true, 3).SetBevel(Bevel::ROUND, 0.5).GetMesh();
    Check(preview && preview->rim_segments_ == 3 && Audit(*preview, 3) > 0, "automatic rim");
    const auto planar   = simple.SetExtrusion(false).GetMesh();
    const auto restored = simple.SetExtrusion(true).GetMesh();
    Check(
        planar && restored && restored->positions_ == preview->positions_ &&
            restored->triangles_ == preview->triangles_,
        "restore extrusion");
    const auto precise = simple.SetTolerance(0.002).GetMesh();
    Check(
        source && source == simple.GetOutline() && precise &&
            precise->triangles_.size() > preview->triangles_.size(),
        "error target");
    Check(!simple.SetTolerance(-1).GetMesh(), "negative tolerance");
    Check(simple.SetTolerance(0.02).GetMesh() != nullptr, "recovery after invalid edit");
    /*
     * Default construction from a face and text must match direct extraction.
     * Width follows depth until the caller supplies an explicit radius.
     */
    Pipeline   defaults(font, "B8");
    const auto direct    = font->GetMesh("B8");
    const auto generated = defaults.GetMesh();
    Check(
        direct && generated && direct->positions_ == generated->positions_ &&
            Audit(*generated, 1) > 0,
        "default solid");
    const auto rounded = defaults.SetBevel(Bevel::ROUND).SetExtrusion(true, 3).GetMesh();
    Check(
        rounded && rounded->rim_depth_ == 0.5 && rounded->rim_segments_ >= 2 &&
            Audit(*rounded, 3) > 0,
        "automatic radius");
    const auto wider = defaults.SetExtrusion(true, 6).GetMesh();
    Check(wider && wider->rim_depth_ == 1 && Audit(*wider, 6) > 0, "radius after depth edit");
    const auto custom = defaults.SetBevel(Bevel::CHAMFER, 0.4).SetExtrusion(true, 2).GetMesh();
    Check(
        custom && custom->rim_depth_ == 0.4 && custom->rim_segments_ == 1 && Audit(*custom, 2) > 0,
        "explicit chamfer after depth edit");
    const auto scaled = defaults.SetSize(6).SetText("A").GetMesh();
    Check(scaled && scaled != custom && Audit(*scaled, 2) > 0, "updated text and size");

    Check(!pipeline.SetFont(nullptr).GetMesh(), "cleared face");
}

/**
 * @brief Compare independent file and memory loads of the repository's Inter fixture.
 * @param path Native path of the TrueType test file.
 * @throws std::runtime_error If a font or mesh invariant fails.
 * @throws std::bad_alloc If face or geometry storage cannot grow.
 */
void CheckFont(const std::filesystem::path& path) {
    /*
     * Overwrite the caller's original buffer before the first glyph lookup.
     */
    std::ifstream             input(path, std::ios::binary);
    std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>{input}, {});
    const auto                file   = Face::FromFile(path);
    const auto                memory = Face::FromMemory(bytes);
    Check(file && memory, "open Inter");
    auto truncatedName = path;
    truncatedName += std::filesystem::path::value_type{};
    truncatedName += ".other";
    Check(!Face::FromFile(truncatedName), "embedded NUL in font path");
    CheckPipeline(file);
    Check(
        !Face::FromMemory({}) && !Face::FromMemory(std::span(bytes).first(bytes.size() / 2)),
        "truncated font");
    Check(!Face::FromMemory(bytes, 1), "invalid collection index");
    std::fill(bytes.begin(), bytes.end(), 0);

    /*
     * A composite accent, counters and spaces exercise distinct extraction paths.
     */
    constexpr std::string_view kText    = "AV B8 O i\xc3\xa9";
    const auto                 pathData = memory->GetOutline(kText, 24);
    Check(
        pathData && std::ranges::find(*pathData, Verb::QUADRATIC, &Curve::verb_) != pathData->end(),
        "missing quadratic");
    const Extrusion options{.depth_ = 3.0, .radius_ = 0.6};
    const auto      staged = Extrude(*pathData, options);
    const auto      direct = file->GetMesh(kText, 24, options);
    Check(
        staged && direct && staged->positions_ == direct->positions_ &&
            staged->triangles_ == direct->triangles_,
        "memory and file disagree");
    Check(Audit(*direct, 3) > 0, "text volume");

    /*
     * The figure eight is a single solid with two through holes, hence Euler number -2.
     */
    const auto eight = file->GetMesh("8", 24);
    Check(eight && eight->triangles_.size() == 2 * eight->positions_.size() + 4, "lost counters");
    Check(Audit(*eight, 1) > 0, "figure eight");

    /*
     * Blanks advance the next pen but do not produce standalone geometry.
     */
    const auto plain  = file->GetOutline("A", 24);
    const auto spaced = file->GetOutline(" A", 24);
    Check(plain && spaced && spaced->front().end_.x_ > plain->front().end_.x_, "space advance");
    const auto blank = file->GetTextAdvance(" ", 24);
    Check(blank && *blank == spaced->front().end_.x_ - plain->front().end_.x_, "measure space");
    Check(file->GetTextAdvance("") == 0.0, "measure empty line");

    /*
     * Locate the second glyph independently in the kerned outline. The measured pen
     * also includes its advance and a trailing space, which have no visible endpoint.
     */
    const auto pair    = file->GetOutline("AV", 24);
    const auto second  = file->GetOutline("V", 24);
    const auto advance = memory->GetTextAdvance("AV ", 24);
    const auto last    = file->GetTextAdvance("V", 24);
    Check(pair && second && pair->size() > plain->size() && advance && last, "measure AV");
    const auto origin = (*pair)[plain->size()].end_.x_ - second->front().end_.x_;
    Check(*advance == origin + *last + *blank, "advance and outlines disagree");
    Check(file->GetTextAdvance("AV ") == *advance / 2, "default measurement scale");
    Check(!file->GetTextAdvance("A", 0) && !file->GetTextAdvance("A", -1), "invalid em size");
    constexpr auto kHuge = std::numeric_limits<double>::max();
    Check(!file->GetOutline("WWWW", kHuge) && !file->GetTextAdvance("WWWW", kHuge), "overflow");
    Check(!file->GetMesh(" ", 24), "empty fill");
    Check(!file->GetOutline("A", std::numeric_limits<double>::infinity()), "infinite size");
    for (const auto text :
         {"\xc0\x80",
          "\xed\xa0\x80",
          "\xf0\x80\x80\x80",
          "\xe2\x82",
          "\xf4\x90\x80\x80",
          "\xf4\x8f\xbf\xbf"}) {
        Check(!file->GetOutline(text, 24), "invalid UTF-8 or missing glyph");
        Check(!file->GetTextAdvance(text, 24), "invalid text measurement");
    }

    /*
     * Exercise each printable ASCII glyph with a radius wider than many strokes.
     */
    for (char ch = '!'; ch <= '~'; ++ch) {
        const auto glyph = file->GetMesh(std::string_view(&ch, 1), 12, {.depth_ = 2, .radius_ = 1});
        Check(glyph && Audit(*glyph, 2) > 0, "ASCII stress");
    }
}

/**
 * @brief Replay ten materially different edits on each glyph or on an entire run.
 * @param font Loaded face shared across all edits.
 * @param text Nonempty UTF-8 input without standalone space glyphs.
 * @param whole True to keep all contours in one mesh for the long-run smoke test.
 * @return True when each case produces the requested surface and passes the independent audit.
 * @throws std::bad_alloc If the pipeline cannot allocate its buffers.
 */
bool Stress(const FontHandle& font, std::string_view text, bool whole) {
    /*
     * Include the original stress parameters, a reduced sampling limit, a vanishing
     * wall, oversized offsets, and scales spanning three orders of magnitude.
     */
    constexpr std::array<Extrusion, 10> kCases = {
        {{.depth_               = 3,
          .radius_              = 0.5,
          .curvature_threshold_ = 0.12,
          .bevel_segments_      = 4,
          .corner_radius_       = 0.12},
         {},
         {.depth_ = 0.015, .radius_ = 0.003, .bevel_segments_ = 1, .tolerance_ = 0.0001},
         {.depth_ = 2, .radius_ = 1, .curvature_threshold_ = 0.25, .bevel_segments_ = 3},
         {.depth_ = 3, .radius_ = 0.4, .curve_segments_ = 16, .bevel_segments_ = 1},
         {.depth_ = 3, .radius_ = 100, .max_curve_segments_ = 3, .bevel_segments_ = 4},
         {.depth_ = 0.05, .radius_ = 0.01, .curvature_threshold_ = 0.06, .bevel_segments_ = 6},
         {.depth_          = 4,
          .radius_         = 0.6,
          .curve_segments_ = 4,
          .bevel_segments_ = 2,
          .corner_radius_  = 0.35},
         {.depth_          = 40,
          .radius_         = 8,
          .bevel_segments_ = 1,
          .corner_radius_  = 0.8,
          .tolerance_      = 0.15},
         {.depth_               = 2,
          .radius_              = 0.4,
          .curvature_threshold_ = 0.08,
          .bevel_segments_      = 8,
          .corner_radius_       = 0.05}}
    };
    constexpr std::array<double, kCases.size()> kSizes = {24, 12, 0.12, 12, 24, 24, 1, 32, 240, 18};

    /*
     * Keep one builder alive so invalidation bugs are observable between edits.
     * Report failures after the sweep to retain coverage of the remaining cases.
     */
    Pipeline pipeline;
    pipeline.SetFont(font);
    std::size_t   tested    = 0;
    std::size_t   failed    = 0;
    std::uint64_t triangles = 0;
    while (!text.empty()) {
        /*
         * Keep each scalar intact, leaving UTF-8 validation to the reader.
         */
        std::size_t length = whole ? text.size() : 1;
        while (length < text.size() && (text[length] & 0xc0) == 0x80) {
            ++length;
        }

        /*
         * Preserve the exact replay input until all ten variants have been audited.
         */
        const auto run = text.substr(0, length);
        pipeline.SetText(run);
        for (std::size_t i = 0; i < kCases.size(); ++i) {
            /*
             * Start each edit with a known sampling policy before selecting overrides.
             */
            const auto& settings = kCases[i];
            const auto  mode     = settings.radius_ == 0           ? Bevel::NONE
                                   : settings.bevel_segments_ == 1 ? Bevel::CHAMFER
                                                                   : Bevel::ROUND;
            pipeline.SetSize(kSizes[i])
                .SetTolerance(settings.tolerance_)
                .SetMaxCurveSegments(settings.max_curve_segments_)
                .SetCornerRadius(settings.corner_radius_)
                .SetExtrusion(true, settings.depth_)
                .SetBevel(mode, settings.radius_, settings.bevel_segments_);
            if (settings.curve_segments_ != 0) {
                pipeline.SetCurveSegments(settings.curve_segments_);
            } else if (settings.curvature_threshold_ != 0) {
                pipeline.SetCurvatureThreshold(settings.curvature_threshold_);
            }
            ++tested;
            try {
                /*
                 * Audit geometry before checking that a requested feature survived.
                 */
                using Clock      = std::chrono::steady_clock;
                const auto start = whole ? Clock::now() : Clock::time_point{};
                const auto mesh  = pipeline.GetMesh();
                Check(mesh != nullptr, "no mesh");
                if (whole) {
                    /*
                     * Separate mesh construction time from the independent intersection audit.
                     */
                    const std::chrono::duration<double> elapsed = Clock::now() - start;
                    std::cerr << "run " << i + 1 << " built " << mesh->triangles_.size()
                              << " triangles in " << elapsed.count() << "s\n";
                }
                Audit(*mesh, settings.depth_);
                triangles += mesh->triangles_.size();
                Check(
                    mesh->rim_depth_ == std::min(settings.depth_ / 2, settings.radius_),
                    "unexpected rim depth");
                Check(mesh->corner_radius_ > 0 || settings.corner_radius_ == 0, "lost opening");
                Check(
                    mesh->rim_segments_ == (settings.radius_ > 0 ? settings.bevel_segments_ : 0),
                    "rim count");
            } catch (const std::runtime_error& error) {
                ++failed;
                std::cerr << "case " << i + 1 << " [" << run << "] " << error.what() << '\n';
            }
        }
        text.remove_prefix(length);
    }
    std::cout << tested << " tested, " << failed << " failed, " << triangles << " triangles\n";
    return tested > 0 && failed == 0;
}

}

/**
 * @brief Run the portable suite or audit a caller-selected face and text.
 * @param argc Argument count including the executable.
 * @param argv Font path, optional text and optional collection index or stress mode.
 * @return Zero on success, one with a diagnostic on failure.
 */
int main(int argc, char** argv) {
    try {
        Check(argc >= 2, "expected font file");
        if (argc == 2) {
            CheckGeometry();
            CheckSweeps();
            CheckFont(argv[1]);
        } else {
            /*
             * Optional native fixtures exercise collections and CFF outlines.
             */
            const std::string_view mode   = argc > 3 ? argv[3] : "";
            const bool             stress = mode == "--stress-10x" || mode == "--run-10x";
            const auto             face =
                Face::FromFile(argv[1], !stress && argc > 3 ? std::stoul(argv[3]) : 0);
            Check(face != nullptr, "open supplied face");
            if (stress) {
                return Stress(face, argv[2], mode == "--run-10x") ? 0 : 1;
            }

            /*
             * The single-run mode keeps the original sample dimensions.
             */
            const auto mesh = face->GetMesh(argv[2], 24, {.depth_ = 3, .radius_ = 0.5});
            Check(mesh.has_value(), "extrude supplied text");
            std::cout << mesh->triangles_.size() << " triangles, volume " << Audit(*mesh, 3)
                      << '\n';
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
