/**
 * @file radius-audit.cc
 * @brief Compares scalar radius profiles with independent NVIDIA SMLib curves.
 */

#include "solid/blend/radius-spline.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineCurve.h>
#include <SmFilletExecutive.h>

namespace {

using XOS::TS::Solid::RadiusSpline;
using Reference = std::unique_ptr<SmBSplineCurve>;

/**
 * @brief Stops on any rejection or unexpected tensor dimension.
 * @param ok Required condition.
 * @throws std::runtime_error When the requested condition fails.
 */
void Require(bool ok) {
    if (!ok) {
        throw std::runtime_error("radius reference failed");
    }
}

/**
 * @brief Aggregates every binary64 comparison, retaining the largest difference and a replay ID.
 */
struct Check {
    /**
     * @brief Count of scalar fields, bit differences and cases with differences.
     */
    std::uint64_t total_{}, changed_{}, cases_{};

    /**
     * @brief Last differing ID, worst case ID, and maximum absolute and relative errors.
     */
    unsigned previous_{}, worst_{};
    double   peak_{}, relative_{};

    /**
     * @brief Pair at the largest absolute difference, zeroed when identical.
     */
    double original_{}, local_{};

    /**
     * @brief Compares a scalar from the two evaluators.
     * @param id One-based input ID.
     * @param source Original result.
     * @param actual Local result.
     * @throws std::runtime_error When either value is nonfinite.
     */
    void Add(unsigned id, double source, double actual) {
        Require(std::isfinite(source) && std::isfinite(actual));
        ++total_;
        if (std::bit_cast<std::uint64_t>(source) == std::bit_cast<std::uint64_t>(actual)) {
            return;
        }

        /*
         * Count each changed profile once, even when several of its fields differ.
         */
        ++changed_;
        if (previous_ != id) {
            previous_ = id;
            ++cases_;
        }

        /*
         * Keep the first occurrence at the peak, including a signed-zero difference.
         */
        const auto error = std::abs(source - actual);
        if (!worst_ || error > peak_) {
            peak_     = error;
            worst_    = id;
            original_ = source;
            local_    = actual;
        }

        /*
         * Use the larger magnitude so that the relative error stays symmetric at a taper.
         */
        const auto scale = std::max(std::abs(source), std::abs(actual));
        if (scale > 0.) {
            relative_ = std::max(relative_, error / scale);
        }
    }
};

/**
 * @brief Creates the original scalar curve using its own canonical constructor.
 * @param context SMLib allocator.
 * @param degree Common polynomial degree.
 * @param knots Full knot sequence.
 * @param radii Original input ordinates.
 * @return An independent native B-spline.
 * @throws std::runtime_error When the canonical constructor rejects the input.
 */
[[nodiscard]] Reference Native(
    SmContext&                 context,
    unsigned                   degree,
    const std::vector<double>& knots,
    const std::vector<double>& radii) {
    /*
     * Convert the scalar polygon to a 3D curve with radius on X. Compress equal
     * knots into the unique values and multiplicities required by the native API.
     */
    SmTArray<SmPoint3d> points;
    SmTArray<double>    unique;
    SmTArray<ULONG>     multiplicity;
    for (auto r : radii) {
        points.Add(SmPoint3d(r, 0., 0.));
    }
    for (std::size_t i = 0; i < knots.size();) {
        const auto first = i++;
        while (i < knots.size() && knots[i] == knots[first]) {
            ++i;
        }
        unique.Add(knots[first]);
        multiplicity.Add(i - first);
    }

    /*
     * Request a non-rational curve and transfer the returned pointer to its sole owner.
     */
    SmBSplineCurve* p = nullptr;
    Require(
        SmBSplineCurve::CreateCanonical(
            context,
            3,
            degree,
            points,
            SM_CF_UNSPECIFIED,
            multiplicity,
            unique,
            SM_KT_UNSPECIFIED,
            nullptr,
            nullptr,
            p) == SM_SUCCESS &&
        p);
    return Reference(p);
}

/**
 * @brief Inspects the full normalized curve and all unit-weight poles.
 * @param id One-based input ID.
 * @param native Independent curve.
 * @param local Local law.
 * @param out Aggregate for this operation.
 * @throws std::runtime_error If a read fails, dimensions differ or a field is nonfinite.
 */
void Profile(unsigned id, SmBSplineCurve& native, const RadiusSpline& local, Check& out) {
    /*
     * Read the expanded sequence so repeated interior knots cannot be hidden.
     */
    const auto&      curve = local.Profile();
    const auto       knots = curve.Space().Knots();
    SmTArray<double> full;
    Require(native.GetKnotsAll(full) == SM_SUCCESS && full.GetSize() == knots.size());
    Require(
        native.GetNumberControlPoints() == curve.Controls().size() &&
        native.GetDegree() == curve.Space().Degree());
    for (unsigned i = 0; i < full.GetSize(); ++i) {
        out.Add(id, full[i], knots[i]);
    }

    /*
     * Compare Cartesian coordinates and weight, including the two zero coordinates.
     */
    for (unsigned i = 0; i < native.GetNumberControlPoints(); ++i) {
        SmPoint3d p;
        double    w;
        Require(native.GetControlPoint(SM_CP_EUCLIDIAN_RATIONAL, i, p, w) == SM_SUCCESS);
        const auto& pole = curve.Controls()[i];
        out.Add(id, p.x, pole.x);
        out.Add(id, p.y, pole.y);
        out.Add(id, p.z, pole.z);
        out.Add(id, w, pole.w);
    }
}

/**
 * @brief Evaluates the native fillet law at shared input parameters.
 * @param id One-based input ID.
 * @param native Native curve transferred to the native radius law.
 * @param local Local profile.
 * @param samples Endpoints, breaks, midspans and independent edit parameter.
 * @param out Scalar comparison aggregate.
 * @throws std::runtime_error If native evaluation fails or either value is nonfinite.
 * @throws std::bad_optional_access If the local evaluation fails.
 */
void Evaluate(
    unsigned                   id,
    Reference                  native,
    const RadiusSpline&        local,
    const std::vector<double>& samples,
    Check&                     out) {
    /*
     * Use the full law on one edge with increasing parameter and unit scale.
     */
    const SmExtent1d   domain(0., 1.);
    SmBSplineFilletLaw law(native.release(), domain);

    /*
     * Only the radius of the native three-component jet belongs to this scalar query.
     */
    for (double t : samples) {
        double jet[3];
        Require(law.Evaluate(t, domain, FALSE, jet) == SM_SUCCESS);
        out.Add(id, jet[0], local.Evaluate(t).value());
    }
}

/**
 * @brief Times position-only queries on canonical profiles, rejecting any bit difference.
 * @param context Reference allocator.
 * @param degree Shared degree of both curves.
 * @param count Number of retained control points.
 * @throws std::runtime_error If evaluation fails or a value changes.
 */
void TimePoints(SmContext& context, unsigned degree, unsigned count) {
    constexpr unsigned  kPoints = 2048, kRepeat = 32;
    std::vector<double> knots(degree + 1, 0.), radii(count);
    for (unsigned j = 1; j < count - degree; ++j) {
        const auto u = double(j) / (count - degree);
        knots.push_back(u * u);
    }
    knots.insert(knots.end(), degree + 1, 1.);
    for (unsigned i = 0; i < count; ++i) {
        radii[i] = 1. + ((17 * i) % 57) * .25;
    }
    const auto local    = RadiusSpline::Create(degree, knots, radii).value();
    const auto native   = Native(context, degree, knots, radii);
    const auto original = [&](double t) {
        SmPoint3d p;
        Require(native->EvaluatePoint(t, p) == SM_SUCCESS);
        return p.x;
    };
    const auto                  current = [&](double t) { return local.Evaluate(t).value(); };
    std::array<double, kPoints> parameters{};
    std::mt19937_64             rng(420531);
    for (auto& t : parameters) {
        t = double(rng() >> 11) * 0x1p-53;
        Require(
            std::bit_cast<std::uint64_t>(original(t)) == std::bit_cast<std::uint64_t>(current(t)));
    }

    /*
     * Alternate the timing order. Keep the same sequence and checksum in
     * each pass, excluding curve construction and parameter generation.
     */
    double     sum     = 0.;
    const auto measure = [&](auto point) {
        const auto start = std::chrono::steady_clock::now();
        double     total = 0.;
        for (unsigned k = 0; k < kRepeat; ++k) {
            for (double t : parameters) {
                total += point(t);
            }
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        Require(sum == 0. || sum == total);
        sum = total;
        return std::chrono::duration<double, std::nano>(elapsed).count() / (kPoints * kRepeat);
    };
    std::array<double, 9> reference{}, candidate{};
    for (unsigned j = 0; j < reference.size(); ++j) {
        if (j % 2) {
            candidate[j] = measure(current);
            reference[j] = measure(original);
        } else {
            reference[j] = measure(original);
            candidate[j] = measure(current);
        }
    }
    std::ranges::sort(reference);
    std::ranges::sort(candidate);
    std::cout << degree << ',' << count << ',' << kPoints * kRepeat << ',' << reference[4] << ','
              << candidate[4] << ',' << reference[4] / candidate[4] << '\n';
}

/**
 * @brief Checks one law and both independent immutable edits.
 * @param context SMLib allocator.
 * @param id One-based input ID.
 * @param degree Polynomial degree.
 * @param knots Expanded clamped input.
 * @param radii Unit-weight ordinates.
 * @param edit Strictly interior insertion parameter.
 * @param checks Profile, abscissa, radius, reversal and refinement metrics.
 * @throws std::runtime_error On an invalid reference, incompatible shape or input mutation.
 * @throws std::bad_optional_access When a local operation rejects the input.
 */
void Compare(
    SmContext&                 context,
    unsigned                   id,
    unsigned                   degree,
    const std::vector<double>& knots,
    const std::vector<double>& radii,
    double                     edit,
    std::array<Check, 7>&      checks) {
    /*
     * Start both constructors from the same independent input arrays.
     */
    auto local  = RadiusSpline::Create(degree, knots, radii).value();
    auto native = Native(context, degree, knots, radii);
    Profile(id, *native, local, checks[0]);

    /*
     * Read the entire Greville array before transferring curve ownership.
     */
    SmTArray<double> referenceNodes;
    Require(native->GetGrevilleAbscissae(referenceNodes) == SM_SUCCESS);
    const auto localNodes = local.Greville();
    Require(localNodes.size() == referenceNodes.GetSize());
    for (unsigned i = 0; i < referenceNodes.GetSize(); ++i) {
        checks[1].Add(id, referenceNodes[i], localNodes[i]);
    }

    /*
     * Visit the first endpoint, insertion site and each nonempty span once.
     * Equal neighboring knots generate neither a new span nor another sample.
     */
    std::vector<double> samples{0., edit};
    for (std::size_t i = 1; i < knots.size(); ++i) {
        if (knots[i] > knots[i - 1]) {
            samples.push_back((knots[i - 1] + knots[i]) * .5);
            samples.push_back(knots[i]);
        }
    }
    Evaluate(id, std::move(native), local, samples, checks[2]);

    /*
     * Reverse a fresh native curve over the complete interval. Mirror each original
     * parameter to visit the same stations on both reversed laws.
     */
    auto       backward = Native(context, degree, knots, radii);
    SmExtent1d interval;
    Require(backward->ReverseParameterization(SmExtent1d(0., 1.), interval) == SM_SUCCESS);
    Require(interval.GetMin() == 0. && interval.GetMax() == 1.);
    const auto reversed = local.Reversed().value();
    Profile(id, *backward, reversed, checks[3]);
    auto mirrored = samples;
    for (auto& t : mirrored) {
        t = 1. - t;
    }
    Evaluate(id, std::move(backward), reversed, mirrored, checks[4]);

    /*
     * Use a single insertion on an unmodified copy of the original curve.
     */
    auto             refined = Native(context, degree, knots, radii);
    SmTArray<double> addition;
    addition.Add(edit);
    Require(refined->InsertKnots(addition) == SM_SUCCESS);
    const auto inserted = local.Insert(edit).value();
    Profile(id, *refined, inserted, checks[5]);

    /*
     * The edit lies strictly inside a span. Check each of the two new midpoints.
     */
    const auto upper = std::upper_bound(knots.begin(), knots.end(), edit);
    samples.push_back((*(upper - 1) + edit) * .5);
    samples.push_back((edit + *upper) * .5);
    Evaluate(id, std::move(refined), inserted, samples, checks[6]);

    /*
     * Each edit used a new native curve. Check the original local law again
     * after both edits to detect mutation of the shared input.
     */
    const auto& source = local.Profile();
    Require(std::ranges::equal(source.Space().Knots(), knots));
    Require(source.Controls().size() == radii.size());
    for (std::size_t i = 0; i < radii.size(); ++i) {
        Require(source.Controls()[i] == glm::dvec4(radii[i], 0., 0., 1.));
    }
}

/**
 * @brief Builds deterministic uniform, perturbed, clustered and repeated knot vectors.
 * @param context Native allocator.
 * @param count Cases per degree.
 * @param degree Degree of the batch.
 * @return All fields grouped by operation.
 * @throws std::runtime_error On an invalid reference, incompatible shape or input mutation.
 * @throws std::bad_optional_access When a local operation rejects the input.
 */
[[nodiscard]] std::array<Check, 7> Run(SmContext& context, unsigned count, unsigned degree) {
    /*
     * A separate seed per degree and a fixed 53-bit conversion keep shorter
     * replays independent of the number of samples in other batches.
     */
    std::mt19937_64      rng(0x4D57414CULL + degree);
    const auto           unit = [&]() { return double(rng() >> 11) * 0x1p-53; };
    std::array<Check, 7> checks{};
    for (unsigned id = 1; id <= count; ++id) {
        /*
         * Reserve the final control slot for insertion. Group every fourth trial
         * into repeated interior knots, truncating the last group if necessary.
         */
        const unsigned n      = degree + 1 + rng() % (99 - degree);
        const unsigned inner  = n - degree - 1;
        const unsigned repeat = id % 4 == 0 ? degree : 1;
        const unsigned spans  = (inner + repeat - 1) / repeat + 1;

        /*
         * Clamp both ends and use uniform, jittered or quadratic spacing between
         * the distinct knots. Limit jitter to keep each span strictly positive.
         */
        std::vector<double> knots(degree + 1, 0.);
        for (unsigned j = 1; j < spans; ++j) {
            const double t = (j + (id % 4 == 2 ? .6 * (unit() - .5) : 0.)) / spans;
            knots.insert(
                knots.end(), std::min<unsigned>(repeat, n - knots.size()), id % 4 == 3 ? t * t : t);
        }
        knots.insert(knots.end(), degree + 1, 1.);

        /*
         * Generate positive ordinates, tapering one end on every ninth trial.
         */
        std::vector<double> radii(n);
        for (auto& r : radii) {
            r = .25 + 32. * unit();
        }
        if (id % 9 == 0) {
            radii[id % 2 ? 0 : n - 1] = 0.;
        }

        /*
         * Reject samples too near any knot so both insertion policies apply.
         */
        double edit;
        do {
            edit = unit();
        } while (
            std::ranges::any_of(knots, [edit](double t) { return std::abs(edit - t) < 1.e-5; }));
        Compare(context, id, degree, knots, radii, edit, checks);
    }
    return checks;
}

}

/**
 * @brief Runs the independent comparison, preserving all numeric differences in CSV.
 * @param argc Argument count.
 * @param argv Optional number of profiles per degree or --time for position-only queries.
 * @return Success when all requested operations completed and all values were finite.
 * @throws std::exception When the count is invalid or a required operation fails.
 */
int main(int argc, char** argv) {
    /*
     * Bound the requested workload and retain the recorded default batch size.
     */
    if (argc == 2 && std::string_view(argv[1]) == "--time") {
        SmContext allocator;
        std::cout << "degree,controls,queries_per_round,native_median_ns,local_median_ns,ratio\n";
        for (unsigned degree = 1; degree <= 3; ++degree) {
            for (unsigned count : {4u, 32u, 99u}) {
                TimePoints(allocator, degree, count);
            }
        }
        return 0;
    }
    const auto count = argc == 2 ? std::stoul(argv[1]) : 36000;
    Require(count > 0 && count <= 100000);

    /*
     * One native allocator outlives all curves. Labels follow the order of the
     * independent aggregates in Compare.
     */
    SmContext            context;
    constexpr std::array kNames{
        "Create",
        "Greville",
        "Evaluate",
        "Reversed.profile",
        "Reversed.value",
        "Insert.profile",
        "Insert.value"};
    std::cout << std::setprecision(17)
              << "degree,operation,cases,fields,changed_fields,changed_cases,peak_absolute,peak_"
                 "relative,worst_case,native_at_peak,local_at_peak\n";

    /*
     * Report all degrees and every operation, including rows with numeric drift.
     */
    for (unsigned d = 1; d <= 3; ++d) {
        const auto checks = Run(context, count, d);
        for (unsigned j = 0; j < checks.size(); ++j) {
            const auto& c = checks[j];
            std::cout << d << ',' << kNames[j] << ',' << count << ',' << c.total_ << ','
                      << c.changed_ << ',' << c.cases_ << ',' << c.peak_ << ',' << c.relative_
                      << ',' << c.worst_ << ',' << c.original_ << ',' << c.local_ << '\n';
        }
    }
}
