/**
 * @file mirror-sequence-test.cc
 * @brief Replays independent seam, extrusion and bevel histories with analytic volume checks.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/modifier/mirror-editor.h>
#include <surface/operator/chamfer/e/op.h>

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <exception>
#include <random>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Audits the halfedge graph and records every corner, including deleted slots.
 * @param mesh Published or archived version.
 * @return Exact position, connectivity, tag and UV words.
 */
std::vector<uint32_t> State(const Mesh& mesh) {
    CheckManifold(mesh);
    auto       words = SurfaceState(mesh);
    const auto uv    = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    RequireSurface(bool(uv), "Missing UV channel");
    for (size_t i = 0; i < mesh.HalfedgesSize(); ++i) {
        const Halfedge h(i);
        words.push_back(std::bit_cast<uint32_t>(uv[h].x));
        words.push_back(std::bit_cast<uint32_t>(uv[h].y));
    }
    return words;
}

/**
 * @brief Checks the source patch, the single closed shell and the expected signed volume.
 * @param control Authored sector without mirror lids.
 * @param display Complete evaluated geometry.
 * @param expected Independently calculated solid volume.
 * @return Relative error in the measured volume.
 */
double Inspect(const Mesh& control, const Mesh& display, double expected) {
    CheckManifold(control, 1, 1);
    CheckManifold(display, 0, 2);
    const auto error = std::abs(Solids::Volume(display) - expected) / expected;
    RequireSurface(error < 2.e-6, "Incorrect volume");
    return error;
}

/**
 * @brief Builds a signed box sector with one, two or three open symmetry planes.
 * @param mirror Selected axes and their model-space origins.
 * @param far Outer corner opposite all seam lids.
 * @param seed Tag sequence.
 * @return Authored sector with a single continuous rim and independent corner UVs.
 */
std::shared_ptr<Mesh> Sector(const Mirror& mirror, glm::vec3 far, unsigned seed) {
    auto            source = std::make_shared<Mesh>();
    const glm::vec3 start(mirror.origin_);
    Solids::Box(*source, glm::min(start, far), glm::max(start, far));

    /*
     * Remove all lids together so their shared edges never leave a transient pinch.
     */
    std::vector<Face> lids;
    for (auto f : source->Faces()) {
        auto plane = mirror.axes_;
        for (auto v : source->Vertices(f)) {
            for (int i = 0; i < 3; ++i) {
                plane[i] = plane[i] && source->GetPosition(v)[i] == start[i];
            }
        }
        if (glm::any(plane)) {
            lids.push_back(f);
        }
    }
    RequireSurface(source->TryDeleteFaces(lids), "Could not expose the seam");
    LabelSurface(*source, seed);
    auto uv = source->AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto h : source->Halfedges()) {
        uv.Set(h, {float(h.Index()) / 32, float(seed % 17) / 32});
    }
    return source;
}

/**
 * @brief Checks each committed step against an undo, a redo and an invalid follow-up.
 * @tparam Action One legal operator on the bound editor.
 * @param control Live authoring mesh.
 * @param editor Editor carrying the most recent preview.
 * @param expected Analytic volume after this step.
 * @param digest Running signature of published control and display words.
 * @param action Prescribed successful edit.
 * @param message Label for deterministic replay diagnostics.
 * @return Relative volume error at this step.
 */
template <class Action>
double Step(
    Mesh&         control,
    MirrorEditor& editor,
    double        expected,
    uint64_t&     digest,
    Action        action,
    const char*   message) {
    /*
     * Keep independent words as well as snapshots to catch a write through shared pages.
     */
    const auto prior   = State(control);
    const auto before  = control.MakeSnapshot();
    const auto initial = editor.Preview();
    RequireSurface(initial != nullptr, "Lost initial display");
    const auto previous = State(*initial);
    RequireSurface(action(), message);
    const auto output = editor.Preview();
    RequireSurface(
        output && State(*before) == prior && State(*initial) == previous, "Edited parent");

    /*
     * Record both the open sector and the closed result before testing invalid input.
     */
    const double error   = Inspect(control, *output, expected);
    const auto   changed = State(control);
    const auto   after   = control.MakeSnapshot();
    const auto   shown   = State(*output);
    RequireSurface(changed != prior && shown != previous, "No effect");
    digest = std::rotl(digest, 17) ^ SurfaceDigest(changed);
    digest = std::rotl(digest, 17) ^ SurfaceDigest(shown);
    RequireSurface(
        !editor.Extrude(std::array{Face{}}, .125f) && control.SharesStateWith(*after) &&
            State(control) == changed,
        "Invalid face changed the branch");

    /*
     * Re-evaluate after each switch to expose stale editor caches.
     */
    control         = *before;
    const auto undo = editor.Preview();
    RequireSurface(undo && State(control) == prior && State(*undo) == previous, "Undo drift");
    control         = *after;
    const auto redo = editor.Preview();
    RequireSurface(redo && State(control) == changed && State(*redo) == shown, "Redo drift");
    return error;
}

/**
 * @brief Tries a weld just below, exactly at or just above the strict separation threshold.
 * @param control Live editable control.
 * @param editor Bound editor with explicit drag preparation.
 * @param mirror Independent full evaluation policy.
 * @param axis Active coordinate passing through zero.
 * @param delta Proposed signed displacement away from the mirror.
 * @param volume Volume before the attempted drag.
 * @return True if a clipped or welded update was required.
 */
bool Seam(
    Mesh&         control,
    MirrorEditor& editor,
    const Mirror& mirror,
    int           axis,
    float         delta,
    double        volume) {
    /*
     * The chosen axis passes through zero. The other components stay on their original planes.
     */
    Vertex rim;
    for (auto v : control.Vertices()) {
        if (control.GetPosition(v)[axis] == 0) {
            rim = v;
            break;
        }
    }
    /*
     * A new direct evaluation checks the retained index without sharing cached results.
     */
    const auto state  = State(control);
    const auto before = control.MakeSnapshot();
    RequireSurface(rim.IsValid() && editor.PrepareTransform(), "Cannot prepare seam drag");
    const std::array points{rim};
    glm::mat4        matrix(1);
    matrix[3][axis]    = delta;
    auto target        = control.GetPosition(rim);
    target[axis]       = delta;
    auto       copy    = control.MakeSnapshot();
    const auto fresh   = mirror.Edit(*copy, points, std::array{target});
    const auto preview = editor.PreviewTransform(points, matrix);
    const bool allowed = mirror.clipping_ || 2. * std::abs(delta) < mirror.merge_distance_;
    RequireSurface(
        bool(preview) == allowed && bool(fresh) == allowed && control.SharesStateWith(*before),
        "Unexpected weld threshold");
    RequireSurface(editor.Transform(points, matrix) == allowed, "Preview disagrees with commit");
    if (allowed) {
        const auto display = editor.Preview();
        RequireSurface(
            display && State(*fresh) == State(*preview) && State(*display) == State(*preview) &&
                State(control) == State(*copy) &&
                control.GetPosition(rim)[axis] == (mirror.clipping_ ? 0 : delta),
            "Drag changed a seam point or UV");
        Inspect(control, *display, volume);
    } else {
        RequireSurface(
            control.SharesStateWith(*before) && State(control) == state,
            "Rejected gap changed the cage");
    }
    editor.FinishTransform();
    control = *before;
    RequireSurface(State(control) == state, "Drag changed the parent");
    return allowed;
}

/**
 * @brief Replays two edit branches from one tagged control and a prepared seam drag.
 * @param seed Reproducible case identifier independent of batch size.
 * @param accepted Number of expected welds.
 * @param digest Running signature for comparison between independent builds.
 * @return Largest relative volume error in this history.
 */
double Replay(unsigned seed, unsigned& accepted, uint64_t& digest) {
    /*
     * Cycle through all seven axis masks with clipping off and on. Use dyadic lengths
     * so the expected volumes are independent of rounding at the translated origin.
     */
    std::minstd_rand random(seed + 1);
    const unsigned   mask = 1 + seed % 7;
    Mirror           mirror;
    mirror.clipping_       = (seed / 7) % 2;
    mirror.require_closed_ = true;
    mirror.flip_u_         = seed & 1;
    mirror.flip_v_         = seed & 2;
    const float radius     = 1.f / (512u << (random() % 5));
    mirror.merge_distance_ = 2 * radius;
    glm::vec3 span, sign;
    for (int i = 0; i < 3; ++i) {
        mirror.axes_[i]   = (mask >> i) & 1;
        mirror.origin_[i] = (int(random() % 33) - 16) / 4.;
        sign[i]           = random() % 2 ? 1.f : -1.f;
        span[i]           = .75f + float(random() % 2304) / 1024;
    }
    /*
     * Use one enabled axis at zero so adjacent float values survive translation unchanged.
     */
    int axis = random() % 3;
    while (!mirror.axes_[axis]) {
        axis = (axis + 1) % 3;
    }
    mirror.origin_[axis] = 0;
    const auto   far     = glm::vec3(mirror.origin_) + sign * span;
    auto         control = Sector(mirror, far, seed);
    MirrorEditor editor(control, mirror);
    const double copies       = 1 << std::popcount(mask);
    const double volume       = copies * span.x * span.y * span.z;
    const auto   initialState = State(*control);
    const auto   original     = control->MakeSnapshot();
    const auto   initial      = editor.Preview();
    RequireSurface(initial != nullptr, "No initial output");
    double           peak = Inspect(*control, *initial, volume);
    const std::array offsets{std::nextafter(radius, 0.f), radius, std::nextafter(radius, 1.f)};
    accepted += Seam(*control, editor, mirror, axis, sign[axis] * offsets[(seed / 14) % 3], volume);

    /*
     * Select one outer face and one of its edges running along c. The chosen end
     * is clear of all three mirror planes, including after midpoint insertion.
     */
    const int a = random() % 3, b = (a + 1) % 3, c = (a + 2) % 3;
    Face      cap;
    Vertex    end, other;
    for (auto f : control->Faces()) {
        bool outer = true;
        for (auto v : control->Vertices(f)) {
            const auto p = control->GetPosition(v);
            outer &= p[a] == far[a];
            if (p[a] == far[a] && p[b] == far[b]) {
                (p[c] == far[c] ? end : other) = v;
            }
        }
        if (outer) {
            cap = f;
        }
    }
    RequireSurface(cap.IsValid() && end.IsValid() && other.IsValid(), "Missing outer corner");

    /*
     * An inset skips one strip per open tangent axis unless the border is enabled.
     */
    const std::array selected{cap};
    const bool       border = !mirror.clipping_ || random() % 2;
    const float      width  = float(8 + random() % 119) / 512;
    const float      height = float(1 + random() % 32) / 128;
    const auto       length = [&](int i) {
        return span[i] - width * (border || !mirror.axes_[i] ? 2 : 1);
    };
    const double raised = volume + copies * length(b) * length(c) * height;
    peak                = std::max(
        peak,
        Step(
            *control,
            editor,
            volume,
            digest,
            [&] { return editor.Inset(selected, width, border); },
            "Inset failed"));
    peak = std::max(
        peak,
        Step(
            *control,
            editor,
            raised,
            digest,
            [&] { return editor.Extrude(selected, height); },
            "Extrusion failed"));

    /*
     * Branch from the same parent and retain the raised sibling until after bevel recovery.
     */
    const auto raisedState = State(*control);
    const auto first       = control->MakeSnapshot();
    *control               = *original;
    RequireSurface(State(*control) == initialState, "Original mirror control changed");
    Vertex midpoint;
    peak = std::max(
        peak,
        Step(
            *control,
            editor,
            volume,
            digest,
            [&] {
                midpoint = editor.CenterSplit(control->FindEdge(end, other));
                return midpoint.IsValid();
            },
            "Midpoint split failed"));
    const std::array         edges{control->FindEdge(end, midpoint)};
    Chamfer::E::BevelOptions options;
    options.width_          = std::min(span[a], span[b]) * (float(1 + random() % 243) / 256);
    const unsigned n        = 1u << (random() % 5);
    options.segments_count_ = n;

    /*
     * The sampled quadratic cuts a section of area w²(1/6 + 1/(3n²)) along half an edge.
     */
    const double removed =
        copies * .5 * span[c] * options.width_ * options.width_ * (1. / 6 + 1. / (3 * n * n));
    peak = std::max(
        peak,
        Step(
            *control,
            editor,
            volume - removed,
            digest,
            [&] { return editor.Bevel(edges, options); },
            "Stopped bevel failed"));

    /*
     * Use a fresh edge to ensure the invalid width is tested on a live selection.
     */
    const auto valid = control->MakeSnapshot();
    const auto shown = editor.Preview();
    RequireSurface(shown != nullptr, "No bevel display");
    const std::array bad{0.f, -width, NAN, INFINITY};
    options.width_ = bad[seed % bad.size()];
    const std::array current{*control->Edges().begin()};
    const bool       rejected = !editor.Bevel(current, options);
    const auto       kept     = editor.Preview();
    RequireSurface(
        rejected && control->SharesStateWith(*valid) && kept && State(*kept) == State(*shown),
        "Invalid bevel changed accepted branch");
    *control = *first;
    RequireSurface(State(*control) == raisedState, "Sibling branch changed");
    return peak;
}

/**
 * @brief Parses a seed or count, rejecting partial and overflowing arguments.
 * @param text Entire decimal command line argument.
 * @return Parsed number.
 */
unsigned Parse(std::string_view text) {
    unsigned   value  = 0;
    const auto end    = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    RequireSurface(result.ec == std::errc{} && result.ptr == end, "Expected a nonnegative integer");
    return value;
}

}

/**
 * @brief Runs the requested contiguous seed interval.
 * @param argc Argument count.
 * @param argv Optional count followed by the first seed. Defaults to one full seam cycle.
 * @return Zero after all valid edits, rejection paths, and history checks pass.
 */
int main(int argc, char** argv) {
    unsigned seed = 0;
    try {
        const auto count = argc >= 2 ? Parse(argv[1]) : 42u;
        const auto first = argc >= 3 ? Parse(argv[2]) : 0u;
        RequireSurface(argc <= 3 && count > 0 && count <= UINT32_MAX - first, "Invalid interval");

        /*
         * Feed both committed states of each step into the cross-build signature.
         */
        uint64_t digest   = 0;
        unsigned accepted = 0;
        double   peak     = 0;
        for (seed = first; seed < first + count; ++seed) {
            peak = std::max(peak, Replay(seed, accepted, digest));
        }
        std::printf(
            "first,count,welded,rejected,peak_relative_error,state_digest\n%u,%u,%u,%u,%.10g,%"
            "016" PRIx64 "\n",
            first,
            count,
            accepted,
            count - accepted,
            peak,
            digest);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Mirror history seed=%u: %s\n", seed, error.what());
        return 1;
    }
}
