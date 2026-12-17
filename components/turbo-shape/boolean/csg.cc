/**
 * @file csg.cc
 * @brief Boolean boundary evaluation using finite face intersections and edge-side classification.
 */

#include "csg.h"

#include "csg-polygon.h"
#include "face-arrangement.h"
#include "shell-topology.h"

namespace XOS::TS {
namespace {
using namespace Detail;
using Vec = glm::dvec3;

/**
 * @brief Computes the measure result for boundary representation booleans.
 * @param mesh Read-only surface mesh.
 * @return Measure.
 */
Bounds Measure(const Boundary& mesh) {
    Bounds box;
    for (const auto& point : mesh.points_) {
        box.Extend(point);
    }

    return box;
}

/**
 * @brief Adds the supplied elements after the existing data.
 * @param target Target of the operation.
 * @param source Source geometry or buffer.
 * @throws std::length_error CSG vertex capacity exceeded.
 */
void Append(Boundary& target, const Boundary& source) {
    const auto base = target.points_.size();
    if (base + source.points_.size() > std::numeric_limits<int>::max()) {
        throw std::length_error("CSG vertex capacity exceeded");
    }
    target.points_.insert(target.points_.end(), source.points_.begin(), source.points_.end());
    for (size_t f = 0; f < source.Count(); ++f) {
        for (int i : source.Loop(f)) {
            target.corners_.push_back(static_cast<int>(base + i));
        }
        target.CloseLoop();
    }
}

/**
 * @brief Evaluates the current representation at the requested input.
 * @param op Operation to perform.
 * @param a First operand.
 * @param b Second operand.
 * @return True if the requested operation succeeds.
 * @throws std::invalid_argument Unknown solid operation.
 */
bool Evaluate(Boolean op, bool a, bool b) {
    switch (op) {
    case Boolean::UNION:        return a || b;
    case Boolean::INTERSECTION: return a && b;
    case Boolean::A_NOT_B:      return a && !b;
    case Boolean::B_NOT_A:      return b && !a;
    case Boolean::XOR:          return a != b;
    }

    throw std::invalid_argument("Unknown solid operation");
}

/**
 * @brief Welds only coincident endpoints. Quantized cells are an index, never output coordinates.
 */
class Collector {
public:

    /**
     * @brief Initializes the collector from the supplied parameters.
     * @param result Destination for the result.
     * @param origin Origin in model coordinates.
     * @param eps Eps.
     */
    Collector(Boundary& result, Vec origin, double eps)
        : result_(result), origin_(origin), eps_(eps) {
    }

    /**
     * @brief Inserts the supplied entry into the current collection.
     * @param ring Ring.
     * @param reverse Flag controlling reverse.
     */
    void Add(std::span<const Vec> ring, bool reverse) {
        const auto begin = result_.corners_.size();
        for (const auto& point : ring) {
            const int id = Index(point);
            if (result_.corners_.size() == begin || result_.corners_.back() != id) {
                result_.corners_.push_back(id);
            }
        }
        auto& ids = result_.corners_;
        if (ids.size() > begin + 1 && ids.back() == ids[begin]) {
            ids.pop_back();
        }
        if (ids.size() < begin + 3) {
            ids.resize(begin);
            return;
        }
        if (reverse) {
            std::reverse(ids.begin() + begin, ids.end());
        }
        result_.CloseLoop();
    }

private:

    /**
     * @brief Computes the index result for boundary representation booleans.
     * @param point Point in model coordinates.
     * @return Zero-based index in the owning container.
     * @throws std::length_error CSG index overflow.
     */
    int Index(const Vec& point) {
        const Vec  p   = (point - origin_) / (eps_ * 8.0);
        const auto key = [](std::int64_t x, std::int64_t y, std::int64_t z) {
            return std::uint64_t(x) * 0x9e3779b185ebca87ULL ^
                   std::uint64_t(y) * 0xc2b2ae3d27d4eb4fULL ^
                   std::uint64_t(z) * 0x165667b19e3779f9ULL;
        };
        for (auto x = static_cast<int64_t>(std::floor(p.x - 0.125)); x <= std::floor(p.x + 0.125);
             ++x) {
            for (auto y = static_cast<int64_t>(std::floor(p.y - 0.125));
                 y <= std::floor(p.y + 0.125);
                 ++y) {
                for (auto z = static_cast<int64_t>(std::floor(p.z - 0.125));
                     z <= std::floor(p.z + 0.125);
                     ++z) {
                    const auto [first, last] = buckets_.equal_range(key(x, y, z));
                    for (auto i = first; i != last; ++i) {
                        const Vec delta = point - result_.points_[i->second];
                        if (glm::dot(delta, delta) <= eps_ * eps_) {
                            return i->second;
                        }
                    }
                }
            }
        }
        if (result_.points_.size() >= std::numeric_limits<int>::max()) {
            throw std::length_error("CSG index overflow");
        }
        int id = static_cast<int>(result_.points_.size());
        result_.points_.push_back(point);
        buckets_.emplace(
            key(static_cast<int64_t>(std::floor(p.x)),
                static_cast<int64_t>(std::floor(p.y)),
                static_cast<int64_t>(std::floor(p.z))),
            id);
        return id;
    }

    /**
     * @brief Result.
     */
    Boundary& result_;

    /**
     * @brief Origin in model coordinates.
     */
    Vec origin_;

    /**
     * @brief Eps.
     */
    double eps_;

    /**
     * @brief Buckets.
     */
    std::unordered_multimap<std::uint64_t, int> buckets_;
};

/**
 * @brief Gathers the elements that satisfy the selection criteria.
 * @param source Source geometry or buffer.
 * @param other Instance to copy or compare.
 * @param cuts Cuts.
 * @param right Flag controlling right.
 * @param op Operation to perform.
 * @param output Destination for computed values.
 */
void Collect(
    const FaceIndex& source,
    const FaceIndex& other,
    const Cuts&      cuts,
    bool             right,
    Boolean          op,
    Collector&       output) {
    /*
     * Keep a face exactly when crossing it changes material membership. Coincident
     * sheets have one owner, which eliminates internal walls for touching inputs.
     */
    auto emit = [&](std::span<const Vec> loop, int side) {
        if (right && std::abs(side) == 2) {
            return;
        }
        const bool near    = side == 1 || side == 2;
        const bool far     = side == 1 || side == -2;
        const bool inside  = right ? Evaluate(op, near, true) : Evaluate(op, true, near);
        const bool outside = right ? Evaluate(op, far, false) : Evaluate(op, false, far);
        if (inside == outside) {
            return;
        }
        output.Add(loop, outside);
    };
    std::vector<Vec> polygon;
    polygon.reserve(4);
    for (unsigned f = 0; f < source.Count(); ++f) {
        if (source.Parent(f) != f) {
            continue;
        }
        if (auto cut = cuts.find(f); cut != cuts.end()) {
            DivideFace(source, f, other, cut->second, emit);
            continue;
        }
        polygon.clear();
        Vec center(0);
        for (auto id : source.Outline(f)) {
            polygon.push_back(source.Point(id));
        }

        for (auto id : source.Loop(f)) {
            center += source.Point(id);
        }
        center /= static_cast<double>(source.Loop(f).size());
        emit(polygon, other.Classify(center, source.Normal(f)));
    }
}

/**
 * @brief Combines the two inputs into a single result.
 * @param a First operand.
 * @param b Second operand.
 * @param op Operation to perform.
 * @return Shared ownership of the resulting const boundary.
 * @throws std::domain_error Invalid solid extent.
 */
std::shared_ptr<const Boundary> Combine(const Boundary& a, const Boundary& b, Boolean op) {
    auto       result = std::make_shared<Boundary>();
    const auto first = Measure(a), second = Measure(b);
    if (!first.Overlaps(second)) {
        if (Evaluate(op, true, false)) {
            Append(*result, a);
        }
        if (Evaluate(op, false, true)) {
            Append(*result, b);
        }
        CloseShell(*result);
        return result;
    }
    Bounds world = first;
    world.Extend(second);
    const double eps = std::max(
        glm::length(world.high_ - world.low_) * 1e-10,
        std::max(glm::length(world.high_), glm::length(world.low_)) * 1e-14);
    if (!(eps > 0 && std::isfinite(eps))) {
        throw std::domain_error("Invalid solid extent");
    }
    {
        FaceIndex left(a, eps), right(b, eps);
        Cuts      leftCuts, rightCuts;
        Intersections(left, right, leftCuts, rightCuts);
        Collector output(*result, world.low_, eps);
        Collect(left, right, leftCuts, false, op, output);
        Collect(right, left, rightCuts, true, op, output);
    }
    CloseShell(*result);
    return result;
}
}

/**
 * @brief Evaluates the requested operation using the current inputs.
 * @param a First operand.
 * @param b Second operand.
 * @param result Destination for the result.
 * @param op Operation to perform.
 * @return True on success, false if the input or operation is invalid.
 */
bool Compute(CsgPolygon* a, CsgPolygon* b, CsgPolygon* result, Boolean op) {
    if (!a || !b || !result || a->Empty() || b->Empty()) {
        return false;
    }
    try {
        auto first = a->Materialize(), second = b->Materialize();
        auto output       = Combine(*first, *second, op);
        result->boundary_ = std::move(output);
        result->ResetTransform();
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
}
