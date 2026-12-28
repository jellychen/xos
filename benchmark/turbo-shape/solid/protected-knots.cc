/**
 * @file protected-knots.cc
 * @brief Compares local constrained tensor sweeps with the unmodified SMLib implementation.
 */

#include "protected-knots.h"

#include "solid/surface/surface.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include <StdAfx.h>
#include <nurbs.h>

namespace XOS::TS::Solid::ProtectedKnots {

/**
 * @brief Accounts for the whole scalar payload, retaining signed zeros.
 * @param native Original scalar.
 * @param local Kernel scalar.
 */
void Totals::Compare(double native, double local) noexcept {
    ++fields_;
    if (std::bit_cast<std::uint64_t>(native) != std::bit_cast<std::uint64_t>(local)) {
        ++different_;
    }
}

}

namespace {

using namespace XOS::TS::Solid;
using ProtectedKnots::Totals;
using Vector = std::vector<double>;
using Knots  = std::span<const double>;
using Rails  = std::array<Vector, 2>;

/**
 * @brief Stops the test if a fixture or a structural invariant is invalid.
 * @param ok Required condition.
 * @throws std::runtime_error When the condition is false.
 */
void Require(bool ok) {
    if (!ok) {
        throw std::runtime_error("invalid constrained knot fixture or output");
    }
}

/**
 * @brief Creates one clamped sequence and a subset to keep, including both endpoint runs.
 * @param rng Deterministic input stream.
 * @param degree Polynomial degree.
 * @param rail Alternate cubic rail breaks with single interpolation knots.
 * @param mode Protection policy, including endpoint-only and all knots.
 * @param keep Receives the full protected subset.
 * @return Expanded basis knots.
 */
[[nodiscard]] Vector
MakeSequence(std::mt19937_64& rng, unsigned degree, bool rail, unsigned mode, Vector& keep) {
    /*
     * Jitter is less than a quarter span. The subdivision stays strictly ordered,
     * leaving distinct interior sites even in the irregular cases.
     */
    const unsigned count = 5 + rng() % 4;
    Vector         knots(degree + 1, 0.);
    keep = knots;
    for (unsigned i = 1; i <= count; ++i) {
        const double   value = (i + double(rng() % 1024) / 4096.) / (count + 1.);
        const unsigned copies =
            rail ? (i % 2 ? degree : 1) : (i == 3 ? degree : 1 + rng() % degree);
        knots.insert(knots.end(), copies, value);

        /*
         * Pass repeated rail coordinates exactly as stored. The compact variant
         * tested separately drops all repeated coordinates and both endpoints.
         */
        if (mode == 1 || (mode >= 2 && (rail ? i % 2 == 1 : i == 3 || rng() % 3 == 0))) {
            keep.insert(keep.end(), copies, value);
        }
    }
    knots.insert(knots.end(), degree + 1, 1.);
    keep.insert(keep.end(), degree + 1, 1.);
    return knots;
}

/**
 * @brief Computes a control's affine coordinate, reproducing linear coordinates over uneven spans.
 * @param space Valid clamped basis.
 * @param index Control index.
 * @return Greville abscissa in the unit domain.
 */
[[nodiscard]] double GrevilleCoordinate(const Basis& space, unsigned index) {
    double sum = 0.;
    for (unsigned i = 1; i <= space.Degree(); ++i) {
        sum += space.Knots()[index + i];
    }
    return sum / space.Degree();
}

/**
 * @brief Generates a U-fast tensor independently of either removal algorithm.
 * @param rng Deterministic generator.
 * @param kind Cubic rails, polynomial nets, or positive rational nets.
 * @param id One-based fixture ID per family.
 * @param keep Receives the protected subsets.
 * @return Original immutable input.
 * @throws std::bad_optional_access If a generated knot vector is invalid.
 */
[[nodiscard]] Tensor MakeFixture(std::mt19937_64& rng, unsigned kind, unsigned id, Rails& keep) {
    /*
     * The rail family exercises the cubic, triple-knot layout used by skinning.
     * The remaining families cover degrees one through five independently.
     */
    const unsigned p = kind == 0 ? 3 : 1 + rng() % 5, q = kind == 0 ? 3 : 1 + rng() % 5;
    const auto     u = MakeSequence(rng, p, kind == 0, id % 13, keep[0]);
    const auto     v = MakeSequence(rng, q, kind == 0, id % 17, keep[1]);
    Tensor         source{
                {Basis::Create(p, u).value(), Basis::Create(q, v).value()},
                {}
    };
    const auto& [a, b] = source.basis_;
    source.controls_.reserve(a.Count() * b.Count());

    /*
     * Vary departure from the affine plane from zero to large local noise.
     * Positive weights are represented in homogeneous coordinates throughout.
     */
    constexpr std::array kNoise{0., 1.e-7, 1.e-4, 1.};
    const auto           unit = [&]() { return double(rng() >> 11) * 0x1p-53; };
    for (unsigned j = 0; j < b.Count(); ++j) {
        const auto y = GrevilleCoordinate(b, j);
        for (unsigned i = 0; i < a.Count(); ++i) {
            const auto x = GrevilleCoordinate(a, i);
            const auto w = kind == 2 ? .5 + unit() : 1.;
            const auto z = x + .25 * y + kNoise[id % 4] * (2. * unit() - 1.);
            source.controls_.emplace_back(x * w, y * w, z * w, w);
        }
    }
    return source;
}

/**
 * @brief Checks degree and counts before addressing the original control net.
 * @param result SMLib output valid until stack teardown.
 * @param local Local tensor.
 * @return True for matching axes and net dimensions.
 */
[[nodiscard]] bool IsCompatible(const NL_SURFACE& result, const Tensor& local) {
    const auto& [a, b] = local.basis_;
    return unsigned(result.p) == a.Degree() && unsigned(result.q) == b.Degree() &&
           std::size_t(result.knu->m + 1) == a.Knots().size() &&
           std::size_t(result.knv->m + 1) == b.Knots().size() &&
           std::size_t(result.net->n + 1) == a.Count() &&
           std::size_t(result.net->m + 1) == b.Count();
}

/**
 * @brief Visits every expanded knot and homogeneous pole in common order.
 * @param result Native tensor in column-major storage.
 * @param local Local U-fast tensor of matching size.
 * @param totals Running field counts.
 */
void CompareFields(const NL_SURFACE& result, const Tensor& local, Totals& totals) {
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto  knots  = local.basis_[axis].Knots();
        const auto* native = axis == 0 ? result.knu : result.knv;
        for (std::size_t i = 0; i < knots.size(); ++i) {
            totals.Compare(native->U[i], knots[i]);
        }
    }

    /*
     * NLib uses a sentinel instead of storing a unit denominator for a polynomial.
     */
    const auto width = local.basis_[0].Count();
    for (unsigned j = 0; j < local.basis_[1].Count(); ++j) {
        for (unsigned i = 0; i < width; ++i) {
            const auto& h = result.net->Pw[i][j];
            const auto& c = local.controls_[i + j * width];
            totals.Compare(h.x, c.x);
            totals.Compare(h.y, c.y);
            totals.Compare(h.z, c.z);
            totals.Compare(h.w == NL_NOW ? 1. : h.w, c.w);
        }
    }
}

/**
 * @brief Runs the original protected sweep on a fresh native net.
 * @param input Immutable input, with positive weights.
 * @param keep Protected knot vectors with clamped endpoints.
 * @param mode U, V or joint sweep.
 * @param tolerance Maximum displacement requested.
 * @param local Candidate from the local kernel.
 * @param totals Independent parity counters.
 */
void CompareNative(
    const Tensor&  input,
    Rails&         keep,
    unsigned       mode,
    double         tolerance,
    const Surface& local,
    Totals&        totals) {
    /*
     * Copy the knots and transpose the input to NLib's [U][V] layout. In-place
     * removal here matches the call made by N_CreateSkinSrfBoundaryContinuity.
     */
    const auto& [a, b] = input.basis_;
    Vector     u(a.Knots().begin(), a.Knots().end()), v(b.Knots().begin(), b.Knots().end());
    const auto width = a.Count(), height = b.Count();
    std::vector<NL_CPOINT>  points(width * height);
    std::vector<NL_CPOINT*> rows(width);
    const bool              polynomial =
        std::ranges::all_of(input.controls_, [](const auto& c) { return c.w == 1.; });
    for (unsigned i = 0; i < width; ++i) {
        rows[i] = points.data() + i * height;
        for (unsigned j = 0; j < height; ++j) {
            const auto& c = input.controls_[j * width + i];
            rows[i][j]    = {c.x, c.y, c.z, polynomial ? NL_NOW : c.w};
        }
    }

    /*
     * Both counts passed to NLib are last indices, never array lengths.
     * Every active protection list includes both complete endpoint runs.
     */
    NL_KNOTVECTOR ku{NL_INDEX(u.size() - 1), u.data()}, kv{NL_INDEX(v.size() - 1), v.data()};
    NL_CNET       net{NL_INDEX(width - 1), NL_INDEX(height - 1), rows.data()};
    NL_SURFACE    native{&net, NL_DEGREE(a.Degree()), NL_DEGREE(b.Degree()), &ku, &kv};
    NL_STACKS     memory{};
    N_InitNurbs(&memory);
    const auto direction = mode == 0 ? NL_UDIR : mode == 1 ? NL_VDIR : NL_UVDIR;
    const bool failed    = N_SrfRemoveKnotsConstraints(
        &native,
        mode == 1 ? nullptr : keep[0].data(),
        mode == 1 ? 0 : NL_INDEX(keep[0].size() - 1),
        mode == 0 ? nullptr : keep[1].data(),
        mode == 0 ? 0 : NL_INDEX(keep[1].size() - 1),
        tolerance,
        direction,
        &native,
        &memory);

    /*
     * Compare all common successes. Preserve non-comparable outcomes separately.
     */
    totals.native_failed_ += failed;
    totals.local_failed_ += !local;
    if (failed != !local) {
        ++totals.status_;
    } else if (!failed) {
        const auto& result = *local.ControlNet();
        if (!IsCompatible(native, result)) {
            ++totals.shape_;
        } else {
            CompareFields(native, result, totals);
        }
    }
    N_EndNurbs(&memory);
}

/**
 * @brief Checks the value and multiplicity of every input and protected knot.
 * @param original Original basis.
 * @param edited Edited basis.
 * @param keep Full sequence of protected coordinates.
 * @param active Whether removal is permitted in this direction.
 * @return Number of removed knots, including all copies.
 * @throws std::runtime_error If protected multiplicities or the inactive axis changed.
 */
[[nodiscard]] unsigned
CountRemoved(const Basis& original, const Basis& edited, Knots keep, bool active) {
    const auto before = original.Knots(), after = edited.Knots();
    Require(
        original.Degree() == edited.Degree() && std::ranges::includes(before, after) &&
        std::ranges::includes(after, keep));
    Require(active || before.size() == after.size());
    return unsigned(before.size() - after.size());
}

/**
 * @brief Builds an independent sampling grid at the distinct knots and each nonempty span's
 * midpoint.
 * @param space Original clamped basis.
 * @return Grid coordinates in increasing order.
 */
[[nodiscard]] Vector MakeSamples(const Basis& space) {
    const auto knots = space.Knots();
    Vector     values{knots.front()};
    for (std::size_t i = 1; i < knots.size(); ++i) {
        if (knots[i] > knots[i - 1]) {
            values.push_back(.5 * (knots[i - 1] + knots[i]));
            values.push_back(knots[i]);
        }
    }
    return values;
}

/**
 * @brief Compares untouched source data and the two local constraint encodings.
 * @param a Borrowed input tensor.
 * @param b Independently generated copy.
 * @return True on identical knot vectors and homogeneous control values.
 */
[[nodiscard]] bool IsSame(const Tensor& a, const Tensor& b) {
    for (unsigned axis = 0; axis < 2; ++axis) {
        if (a.basis_[axis].Degree() != b.basis_[axis].Degree() ||
            !std::ranges::equal(a.basis_[axis].Knots(), b.basis_[axis].Knots())) {
            return false;
        }
    }
    return a.controls_ == b.controls_;
}

/**
 * @brief Separates geometric displacement from binary agreement with the reference.
 * @param source Local immutable input.
 * @param candidate Reduced tensor.
 * @param keep Full protected knot lists.
 * @param mode Active removal direction.
 * @param tolerance Requested displacement budget.
 * @param totals Counters for this family.
 * @throws std::bad_optional_access If evaluation at a sample location fails.
 * @throws std::runtime_error For invalid edits or nonfinite samples.
 */
void CheckGeometry(
    const Surface& source,
    const Surface& candidate,
    const Rails&   keep,
    unsigned       mode,
    double         tolerance,
    Totals&        totals) {
    const auto& a  = *source.ControlNet();
    const auto& b  = *candidate.ControlNet();
    const auto  du = CountRemoved(a.basis_[0], b.basis_[0], keep[0], mode != 1);
    const auto  dv = CountRemoved(a.basis_[1], b.basis_[1], keep[1], mode != 0);
    totals.removed_u_ += du;
    totals.removed_v_ += dv;
    if (!du && !dv) {
        Require(IsSame(a, b));
        return;
    }
    ++totals.changed_;

    /*
     * Sampling detects some geometric failures even when the two implementations
     * agree bit for bit. It cannot certify a bound between grid locations.
     */
    const auto us = MakeSamples(a.basis_[0]), vs = MakeSamples(a.basis_[1]);
    double     peak = 0.;
    for (double u : us) {
        for (double v : vs) {
            const auto   p = source.Point(u, v).value(), q = candidate.Point(u, v).value();
            const double gap = std::hypot(p.x - q.x, p.y - q.y, p.z - q.z);
            Require(std::isfinite(gap));
            peak = std::max(peak, gap);
            ++totals.samples_;
        }
    }
    totals.peak_ = std::max(totals.peak_, peak);
    totals.over_budget_ += peak > tolerance + 1.e-11;
}

/**
 * @brief Verifies local rejection policies outside the legal native argument domain.
 * @param source A clamped tensor on the unit square.
 * @throws std::runtime_error If any invalid request succeeds.
 */
void CheckRejections(const Surface& source) {
    /*
     * The interior knot offsets are nonnegative. The chosen negative coordinate
     * is absent on every input. Invalid requests must not expose a partial net.
     */
    const std::array kAbsent{-.25};
    const std::array kInterior{.01};
    const std::array kReversed{1., 0.};
    const std::array kInvalid{std::numeric_limits<double>::quiet_NaN()};
    Require(!source.RemoveKnotsConstrained(1., kAbsent, {}));
    Require(!source.RemoveKnotsConstrained(1., {}, kInterior));
    Require(!source.RemoveKnotsConstrained(1., {}, kReversed));
    Require(!source.RemoveKnotsConstrained(1., kInvalid, {}));
    Require(!source.RemoveKnotsConstrained(-1., {}, {}));
    Require(!source.RemoveKnotsConstrained(std::numeric_limits<double>::infinity(), {}, {}));
    Require(!source.RemoveKnotsConstrained(1., {}, {}, 3));
}

/**
 * @brief Runs U, V and combined sweeps on exactly the same original net.
 * @param input Shared raw control net and parameter domains.
 * @param keep Sorted subsets, including endpoints.
 * @param id One-based fixture number in its batch.
 * @param totals One record per direction.
 * @throws std::runtime_error On an invariant failure or inconsistent constraint encodings.
 * @throws std::bad_optional_access If surface evaluation fails.
 */
void TestDirections(const Tensor& input, Rails& keep, unsigned id, std::array<Totals, 3>& totals) {
    /*
     * Each constraint is either absent or provided with its entire multiplicity.
     * The local shorthand has one entry per interior coordinate.
     */
    Rails               compact;
    std::array<bool, 2> repeated{};
    for (unsigned axis = 0; axis < 2; ++axis) {
        for (const auto t : keep[axis]) {
            if (t == 0. || t == 1.) {
                continue;
            }
            auto& list = compact[axis];
            if (!list.empty() && list.back() == t) {
                repeated[axis] = true;
            } else {
                list.push_back(t);
            }
        }
    }
    const auto source = Surface::Nurbs(input.basis_[0], input.basis_[1], input.controls_);
    Require(bool(source));
    if (id == 1) {
        CheckRejections(source);
    }

    /*
     * Cycle the budgets independently of the four control noise scales.
     */
    constexpr std::array kBudget{0., 1.e-9, 4.e-5, .01, .25, 2., 35.};
    const double         tolerance = kBudget[id % kBudget.size()];
    for (unsigned mode = 0; mode < 3; ++mode) {
        auto& row = totals[mode];
        ++row.calls_;
        row.repeated_ += (mode != 1 && repeated[0]) || (mode != 0 && repeated[1]);
        const auto full = source.RemoveKnotsConstrained(tolerance, keep[0], keep[1], mode);
        const auto shortForm =
            source.RemoveKnotsConstrained(tolerance, compact[0], compact[1], mode);
        Require(bool(full) == bool(shortForm));
        if (full) {
            Require(IsSame(*full.ControlNet(), *shortForm.ControlNet()));
            CheckGeometry(source, full, keep, mode, tolerance, row);
        }

        /*
         * Preserve mismatches instead of skipping them. Neither native input
         * geometry nor the next direction depends on a returned local surface.
         */
        const auto before = row.status_ + row.shape_ + row.different_;
        CompareNative(input, keep, mode, tolerance, full, row);
        if (before != row.status_ + row.shape_ + row.different_) {
            if (!row.first_) {
                row.first_ = id;
            }
            ++row.mismatches_;
        }
        Require(IsSame(input, *source.ControlNet()));
    }
}

}

/**
 * @brief Runs deterministic batches and emits full parity and displacement counters.
 * @param argc Argument count.
 * @param argv Optional number of source tensors per family.
 * @return Zero if every call succeeds and all comparisons pass.
 * @throws std::runtime_error For invalid run sizes or failed geometric invariants.
 * @throws std::bad_optional_access If fixture creation or evaluation fails.
 * @throws std::invalid_argument If the requested count has no digits.
 * @throws std::out_of_range If the count overflows an unsigned long.
 */
int main(int argc, char** argv) {
    /*
     * The separate family seeds make each one-based failure ID reproducible
     * even when an earlier family is rerun with a different batch size.
     */
    Require(argc == 1 || argc == 2);
    const auto count = argc == 2 ? std::stoul(argv[1]) : 4096;
    Require(count > 0 && count <= 100000);
    constexpr std::array kFamily{"rail", "polynomial", "rational"};
    constexpr std::array kDirection{"U", "V", "UV"};
    bool                 ok = true;
    std::cout << std::setprecision(17)
              << "family,axis,calls,protected_repeats,changed,removed_u,removed_v,native_failures,"
                 "local_failures,status_differences,shape_differences,fields,changed_fields,"
                 "mismatches,first_mismatch,samples,over_budget,peak_displacement\n";
    for (unsigned kind = 0; kind < kFamily.size(); ++kind) {
        std::mt19937_64       rng(0x5AFE2481ULL + kind);
        std::array<Totals, 3> totals{};
        for (unsigned id = 1; id <= count; ++id) {
            Rails      keep;
            const auto input = MakeFixture(rng, kind, id, keep);
            TestDirections(input, keep, id, totals);
        }

        /*
         * Report native status and every changed scalar separately from
         * displacement failures so a matching defect cannot count as a pass.
         */
        for (unsigned k = 0; k < totals.size(); ++k) {
            const auto& c = totals[k];
            std::cout << kFamily[kind] << ',' << kDirection[k] << ',' << c.calls_ << ','
                      << c.repeated_ << ',' << c.changed_ << ',' << c.removed_u_ << ','
                      << c.removed_v_ << ',' << c.native_failed_ << ',' << c.local_failed_ << ','
                      << c.status_ << ',' << c.shape_ << ',' << c.fields_ << ',' << c.different_
                      << ',' << c.mismatches_ << ',' << c.first_ << ',' << c.samples_ << ','
                      << c.over_budget_ << ',' << c.peak_ << '\n';
            ok = ok && !c.mismatches_ && !c.over_budget_ && !c.native_failed_ && !c.local_failed_;
        }
    }
    return ok ? 0 : 1;
}
