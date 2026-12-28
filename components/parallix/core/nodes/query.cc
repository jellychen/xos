/**
 * @file query.cc
 * @brief Record stackless spatial queries using ordinary portable graph operations.
 */

#include "query.h"

#include "float64-access.h"
#include "linear.h"
#include "point-projection.h"
#include "query-choice.h"
#include "ray-projection.h"
#include "tile.h"
#include "../dispatch.h"
#include "scalar.h"
#include "random.h"

#include "../bvh-layout.h"
#include "../ir/kernel.h"

#include <array>
#include <limits>
#include <numbers>
#include <optional>
#include <stdexcept>

#include "../ir/recording.h"

namespace XOS::Parallix {

namespace {

using namespace Detail;

/**
 * @brief Mask the optional group flag and bound the node array by its storage.
 * @param table Packed word storage.
 * @return Number of valid nodes, or zero for a truncated table.
 * @throws std::logic_error For invalid graph operations.
 */
Value NodeCount(Value table) {
    const auto words     = WordCount(table);
    const auto count     = ReadWord(table, UInt(0)) & UInt(~kGroupedBvh);
    const auto available = Select(words < UInt(kHeaderWords), UInt(0), words - UInt(kHeaderWords));
    return Select(count <= available / UInt(kNodeWords), count, UInt(0));
}

/**
 * @brief Read the length of a sorted directory without trusting external word counts.
 * @param table Packed hierarchy.
 * @param header Encoded node count and optional group flag.
 * @param base First word immediately after the tree.
 * @return Number of valid key and root pairs.
 * @throws std::logic_error For invalid graph operations.
 */
Value GroupCount(Value table, Value header, Value base) {
    const auto size      = WordCount(table);
    const auto count     = ReadWord(table, base);
    const auto available = Select(base < size, (size - base - UInt(1)) / UInt(2), UInt(0));
    return Select(header < UInt(kGroupedBvh), UInt(0), Select(count <= available, count, UInt(0)));
}

/**
 * @brief Locate the face attributes following a possibly grouped tree.
 * @param table Packed hierarchy.
 * @return Word index of the first embedded coordinate.
 * @throws std::logic_error For invalid graph operations.
 */
Value Payload(Value table) {
    const auto header = ReadWord(table, UInt(0));
    const auto nodes  = NodeCount(table);
    const auto size   = WordCount(table);
    const auto base  = Select(UInt(0) < nodes, UInt(kHeaderWords) + nodes * UInt(kNodeWords), size);
    const auto start = Local(Select(header < UInt(1), UInt(kHeaderWords), base));
    If(UInt(kGroupedBvh) <= header, [&] {
        const auto length = GroupCount(table, header, base);
        start.Set(Select(UInt(0) < length, base + UInt(1) + UInt(2) * length, size));
    });
    return start.Get();
}

/**
 * @brief Validate a whole attribute block before narrowing any word offset.
 * @param table Packed mesh storage.
 * @param payload Word address of the first embedded face.
 * @param stride Total required words per face through the last requested attribute.
 * @return Validated face count or zero for truncated coordinates.
 * @throws std::logic_error For incompatible graph operands.
 */
Value FaceCount(Value table, Value payload, std::uint32_t stride = kFaceWords) {
    const auto count     = ReadWord(table, UInt(1));
    const auto size      = WordCount(table);
    const auto available = Select(payload < size, size - payload, UInt(0));
    return Select(count <= available / UInt(stride), count, UInt(0));
}

/**
 * @brief Load three contiguous IEEE coordinates without changing their bits.
 * @param table Packed hierarchy.
 * @param base Word address of the first component.
 * @return Position expression.
 * @throws std::logic_error For incorrect types or scope.
 */
Vector3 Point(Value table, Value base) {
    return {
        AsFloat(ReadWord(table, base)),
        AsFloat(ReadWord(table, base + UInt(1))),
        AsFloat(ReadWord(table, base + UInt(2)))};
}

/**
 * @brief Select a bounded preorder interval for a root or the entire tree.
 * @param table Packed hierarchy.
 * @param root Optional subtree node. UINT32_MAX selects the global root.
 * @return First node and exclusive end. Invalid explicit roots give an empty range.
 * @throws std::logic_error For invalid graph operands.
 */
std::pair<Value, Value> Subtree(Value table, std::optional<Value> root) {
    const auto count = NodeCount(table);
    auto       start = UInt(0);
    auto       limit = count;
    if (root) {
        const auto selected = Select(*root < UInt(UINT32_MAX), *root, UInt(0));
        start               = Select(selected < count, selected, count);
        const auto end      = ReadWord(table, UInt(kHeaderWords + 6) + start * UInt(kNodeWords));
        limit               = Select(start < end, Select(end <= count, end, count), start);
    }
    return {start, limit};
}

/**
 * @brief Walk a preorder interval until its end or an explicit stop.
 * @param table Packed hierarchy.
 * @param cursor Mutable next-node index.
 * @param limit Exclusive subtree end.
 * @param test Predicate built once for each runtime node.
 * @param visit Callback built once with the runtime primitive ID.
 * @param stop Optional u32 local set to one after a terminal hit.
 * @throws std::logic_error For invalid expressions.
 */
void Walk(
    Value                                                       table,
    Value                                                       cursor,
    Value                                                       limit,
    const std::function<Value(const Vector3&, const Vector3&)>& test,
    const std::function<void(Value)>&                           visit,
    std::optional<Value>                                        stop = std::nullopt) {
    /*
     * Bound traversal by the backing allocation, even on a malformed header.
     * Every escape must move forward. A leaf uses a one-based ID on disk.
     */
    While(
        [&] {
            if (stop) {
                return cursor.Get() < Select(UInt(0) < stop->Get(), UInt(0), limit);
            }
            return cursor.Get() < limit;
        },
        [&] {
            const auto index     = cursor.Get();
            const auto base      = UInt(kHeaderWords) + index * UInt(kNodeWords);
            const auto low       = Point(table, base);
            const auto high      = Point(table, base + UInt(3));
            const auto escape    = ReadWord(table, base + UInt(6));
            const auto primitive = ReadWord(table, base + UInt(7));
            const auto overlaps  = test(low, high);
            cursor.Set(Select(overlaps, index + UInt(1), Select(index < escape, escape, limit)));
            If(overlaps, [&] { If(UInt(0) < primitive, [&] { visit(primitive - UInt(1)); }); });
        });
}

/**
 * @brief Visit the global tree from the beginning.
 * @param table Packed hierarchy.
 * @param test Predicate built once for the current node bounds.
 * @param visit Callback built once with the current primitive ID.
 * @param stop Optional terminal flag local.
 * @throws std::logic_error For invalid graph operations.
 */
void Traverse(
    Value                                                       table,
    const std::function<Value(const Vector3&, const Vector3&)>& test,
    const std::function<void(Value)>&                           visit,
    std::optional<Value>                                        stop = std::nullopt) {
    Walk(table, Local(UInt(0)), NodeCount(table), test, visit, stop);
}

/**
 * @brief Compute the signed box separation along the most separated axis.
 * @param lower First minimum.
 * @param upper First maximum.
 * @param low Second minimum.
 * @param high Second maximum.
 * @return True for contact or overlap.
 * @throws std::logic_error For invalid graph operations.
 */
Value BoxesTouch(
    const Vector3& lower,
    const Vector3& upper,
    const Vector3& low,
    const Vector3& high) {
    const auto a = lower - high;
    const auto b = low - upper;
    return Max(Max(Max(a.x_, a.y_), a.z_), Max(Max(b.x_, b.y_), b.z_)) <= 0.0f;
}

/**
 * @brief Clamp a sphere center to the box for an exact distance test.
 * @param center Sphere center.
 * @param squared Nonnegative radius squared.
 * @param low Minimum corner.
 * @param high Maximum corner.
 * @return True for contact or overlap.
 * @throws std::logic_error For invalid graph operations.
 */
Value SphereTouches(const Vector3& center, Value squared, const Vector3& low, const Vector3& high) {
    const auto delta = center - MakeVector(
                                    Min(Max(center.x_, low.x_), high.x_),
                                    Min(Max(center.y_, low.y_), high.y_),
                                    Min(Max(center.z_, low.z_), high.z_));
    return Dot(delta, delta) <= squared;
}

/**
 * @brief Compute reciprocals once per ray, marking parallel axes with zero.
 * @param direction Unnormalized ray displacement.
 * @return Inverse directions for slab tests.
 * @throws std::logic_error For invalid graph operands.
 */
Vector3 InverseDirection(const Vector3& direction) {
    const auto inverse = [](Value d) {
        const auto parallel = Abs(d) <= 0.0f;
        const auto safe     = Select(parallel, Constant(1), d);
        return Select(parallel, Constant(0), Constant(1) / safe);
    };
    return {inverse(direction.x_), inverse(direction.y_), inverse(direction.z_)};
}

/**
 * @brief Intersect a forward ray with three closed slabs, including parallel axes.
 * @param low Minimum box corner.
 * @param high Maximum box corner.
 * @param start Ray origin.
 * @param inverse Reciprocal displacement with zero for parallel axes.
 * @param bound Maximum ray parameter.
 * @param closed Whether to include a contact precisely at the endpoint.
 * @param plain Use Warp plain ray rules for parallel slab boundaries.
 * @return Boolean overlap expression.
 * @throws std::logic_error For invalid expressions.
 */
Value Slabs(
    const Vector3& low,
    const Vector3& high,
    const Vector3& start,
    const Vector3& inverse,
    Value          bound,
    bool           closed = true,
    bool           plain  = false) {
    /*
     * Parallel rays have no finite inverse. Leave the interval unchanged on
     * an inside slab and force an empty interval when outside.
     */
    auto       nearT = plain ? Constant(-std::numeric_limits<float>::max()) : Constant(0);
    auto       farT  = bound;
    const auto clip  = [&](Value lo, Value hi, Value origin, Value dir) {
        const auto parallel = Abs(dir) <= 0.0f;
        const auto a        = (lo - origin) * dir;
        const auto b        = (hi - origin) * dir;
        const auto outside  = Max(lo - origin, origin - hi);
        nearT               = Select(parallel, nearT, Max(nearT, Min(a, b)));
        /*
         * A plain Warp ray on one wall of a nonempty slab has a single
         * infinite endpoint after min/max discard the other NaN. No finite
         * contact survives. Avoid generating any NaN on the device.
         */
        auto clipped = Select(0.0f < outside, Constant(-1), farT);
        if (plain) {
            clipped = Select(lo < hi, Select(0.0f <= outside, Constant(-1), farT), clipped);
        }
        farT = Select(parallel, clipped, Min(farT, Max(a, b)));
    };
    clip(low.x_, high.x_, start.x_, inverse.x_);
    clip(low.y_, high.y_, start.y_, inverse.y_);
    clip(low.z_, high.z_, start.z_, inverse.z_);
    if (plain) {
        nearT = Select(0.0f <= farT, nearT, bound);
    }
    if (!closed) {
        return UInt(0) < Select(nearT < bound, Select(nearT <= farT, UInt(1), UInt(0)), UInt(0));
    }
    return nearT <= farT;
}

/**
 * @brief Share forward triangle tests between nearest, any-hit and counting queries.
 * @param table Word table bound to a triangle hierarchy.
 * @param start Ray origin in mesh space.
 * @param direction Ray direction in mesh space.
 * @param root Optional subtree for grouped meshes.
 * @param bound Builder for the current slab distance limit.
 * @param stop Optional u32 early termination local.
 * @param visit Builder receiving ID, distance, two barycentrics, signed determinant and both
 * triangle edges.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void Intersections(
    Value                         table,
    const Vector3&                start,
    const Vector3&                direction,
    std::optional<Value>          root,
    const std::function<Value()>& bound,
    std::optional<Value>          stop,
    const std::function<void(Value, Value, Value, Value, Value, const Vector3&, const Vector3&)>&
        visit) {
    /*
     * The face payload follows all fixed-width preorder nodes.
     */
    const auto payload        = Payload(table);
    const auto faces          = FaceCount(table, payload);
    const auto inverse        = InverseDirection(direction);
    const auto [first, limit] = Subtree(table, root);
    const auto frame          = ProjectRay(direction);
    const auto begin          = Select(0.0f < Abs(frame.direction_.z_), first, limit);
    Walk(
        table,
        Local(begin),
        limit,
        [&](const Vector3& low, const Vector3& high) {
            return Slabs(low, high, start, inverse, bound());
        },
        [&](Value id) {
            If(id < faces, [&] {
                const auto base = payload + id * UInt(kFaceWords);
                const auto a = Point(table, base), b = Point(table, base + UInt(3)),
                           c = Point(table, base + UInt(6));
                IntersectFace(
                    frame, start, {a, b, c}, [&](Value distance, Value u, Value v, Value det) {
                        visit(id, distance, u, v, det, b - a, c - a);
                    });
            });
        },
        stop);
}

/**
 * @brief Evaluate a triangle field and retain Warp's grouped barycentric derivative.
 * @param a First corner attribute.
 * @param b Second corner attribute.
 * @param c Third corner attribute.
 * @param u First corner weight.
 * @param v Second corner weight.
 * @return Three components with one joint pullback to both coordinates.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
Vector3 InterpolateFace(const Vector3& a, const Vector3& b, const Vector3& c, Value u, Value v) {
    /*
     * Subtraction before multiplication matters for both precision and
     * signed zeros. Summing independent product gradients rounds differently.
     */
    const auto value  = a * u + b * v + c * (1.0f - u - v);
    const auto output = Vec({value.x_, value.y_, value.z_});
    const auto result =
        Recording::Current().WithPullbacks(std::array{u, v}, output, [=](Value seed) {
            const Vector3 g{seed[0], seed[1], seed[2]};
            return std::vector<Value>{Constant(0) + Dot(a - c, g), Constant(0) + Dot(b - c, g)};
        });
    return {result[0], result[1], result[2]};
}

/**
 * @brief Keep squared distance and the first two triangle weights together.
 */
struct Candidate {
    /**
     * @brief Squared distance in mesh coordinates.
     */
    Value squared_;

    /**
     * @brief First vertex weight.
     */
    Value u_;

    /**
     * @brief Second vertex weight.
     */
    Value v_;
};

/**
 * @brief Load three vertices at a previously validated face index.
 * @param table Packed triangle tree.
 * @param payload Start of the position block.
 * @param id Original face number.
 * @return Corners in winding order.
 * @throws std::logic_error For invalid graph operations.
 */
std::array<Vector3, 3> Face(Value table, Value payload, Value id) {
    const auto base = payload + id * UInt(kFaceWords);
    return {Point(table, base), Point(table, base + UInt(3)), Point(table, base + UInt(6))};
}

/**
 * @brief Load a triangle in original vertex order. Invalid face IDs yield zero vertices.
 * @param table Word table bound to a triangle hierarchy.
 * @param face Unsigned triangle index.
 * @return Three positions.
 * @throws std::logic_error For invalid operands or recording scope.
 */
std::array<Vector3, 3> TriangleAt(Value table, Value face) {
    /*
     * ReadWord guards the backing allocation. Mask the ID separately so a miss
     * cannot wrap around and select a real triangle.
     */
    const auto payload = Payload(table);
    const auto valid   = face < FaceCount(table, payload);
    const auto base    = payload + face * UInt(kFaceWords);
    const auto vertex  = [&](std::uint32_t offset) {
        const auto index = Select(valid, base + UInt(offset), WordCount(table));
        return Point(table, index);
    };
    return {vertex(0), vertex(3), vertex(6)};
}

/**
 * @brief Project onto the face or the closest of its three closed edges.
 * @param point Query point.
 * @param a First vertex.
 * @param b Second vertex.
 * @param c Third vertex.
 * @return Closest sample for a nondegenerate triangle.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Candidate Closest(const Vector3& point, const Vector3& a, const Vector3& b, const Vector3& c) {
    /*
     * Warp partitions the plane into vertex, edge and face regions using
     * dot products. Replacing the face weights with cross-product ratios
     * changes the last bits of the reconstructed position.
     */
    const auto zero = Constant(0), one = Constant(1);
    const auto [ab, ac, d1, d2, d3, d4, d5, d6, va, vb, vc, atA, atB, onAB, atC, onAC, onBC] =
        ProjectPoint(point, a, b, c);

    /*
     * Select evaluates both sides. Guard the denominators of inactive
     * regions and preserve Warp's order on shared feature boundaries.
     */
    const auto safe    = [=](Value x) { return Select(zero < Abs(x), x, one); };
    const auto inverse = one / safe(va + vb + vc);
    auto       second = vb * inverse, third = vc * inverse;
    const auto choose = [&](Value test, Value v, Value w) {
        second = Select(test, v, second);
        third  = Select(test, w, third);
    };
    const auto left = d4 - d3, right = d5 - d6;
    const auto edgeBC = left / safe(left + right);
    choose(onBC, one - edgeBC, edgeBC);
    choose(onAC, zero, d2 / safe(d2 - d6));
    choose(atC, zero, one);
    choose(onAB, d1 / safe(d1 - d3), zero);
    choose(atB, one, zero);
    choose(atA, zero, zero);

    const auto first    = one - second - third;
    const auto residual = a * first + b * second + c * (one - first - second) - point;
    return {Dot(residual, residual), first, second};
}

/**
 * @brief Compute the squared distance for the mesh sphere narrow phase.
 * @param center Sphere center.
 * @param a First triangle vertex.
 * @param b Second triangle vertex.
 * @param c Third triangle vertex.
 * @return Squared separation from the closest face, segment or point.
 * @throws std::logic_error For invalid graph operands.
 */
Value TriangleDistanceSquared(
    const Vector3& center,
    const Vector3& a,
    const Vector3& b,
    const Vector3& c) {
    const auto ab = b - a, ac = c - a, normal = Cross(ab, ac);
    const auto squared = Local(Closest(center, a, b, c).squared_);
    If(Dot(normal, normal) <= Constant(0), [&] {
        /*
         * Warp projects onto the longest edge with ties in AB, AC, BC order.
         * Reconstruct the point directly to preserve rounding at zero radius.
         */
        const auto bc = c - b;
        const auto x = Dot(ab, ab), y = Dot(ac, ac), z = Dot(bc, bc);
        const auto useAB = Max(y, z) <= x, useAC = z <= y;
        const auto choose = [&](Value first, Value second, Value third) {
            return Select(useAB, first, Select(useAC, second, third));
        };
        const Vector3 start{
            choose(a.x_, a.x_, b.x_), choose(a.y_, a.y_, b.y_), choose(a.z_, a.z_, b.z_)};
        const Vector3 axis{
            choose(ab.x_, ac.x_, bc.x_), choose(ab.y_, ac.y_, bc.y_), choose(ab.z_, ac.z_, bc.z_)};
        const auto length = choose(x, y, z), zero = Constant(0), one = Constant(1);
        const auto valid = zero < length;
        const auto ratio = Dot(center - start, axis) / Select(valid, length, one);
        const auto t     = Select(valid, Min(one, Max(zero, ratio)), zero);
        const auto delta = start + axis * t - center;
        squared.Set(Dot(delta, delta));
    });
    return squared.Get();
}

/**
 * @brief Select the vertex farthest from the query.
 * @param point Query point.
 * @param a First vertex.
 * @param b Second vertex.
 * @param c Third vertex.
 * @return Maximum squared distance and corner weights.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Candidate Furthest(const Vector3& point, const Vector3& a, const Vector3& b, const Vector3& c) {
    /*
     * Squared distance is convex, so a maximum is always attained at a corner.
     * The last corner wins ties, including identical distances to all three.
     */
    const auto da    = point - a;
    const auto db    = point - b;
    const auto dc    = point - c;
    const auto aa    = Dot(da, da);
    const auto bb    = Dot(db, db);
    const auto cc    = Dot(dc, dc);
    const auto zero  = Constant(0);
    const auto one   = Constant(1);
    const auto first = Max(bb, cc) < aa;
    return {
        Max(aa, Max(bb, cc)),
        Select(first, one, zero),
        Select(first, zero, Select(cc < bb, one, zero))};
}

/**
 * @brief Search a hierarchy with a shrinking or increasing squared distance bound.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Initial nonnegative distance.
 * @param furthest Choose maximum distance at recording time.
 * @param normalMetric Compare rounded distances for the angle-weighted normal query.
 * @return Best valid sample or a miss.
 * @throws std::logic_error For invalid operands or recording scope.
 */
MeshPoint
Search(Value table, const Vector3& point, Value bound, bool furthest, bool normalMetric = false) {
    /*
     * Closest and furthest traversal use opposite conservative box bounds.
     * Choose the search direction once while recording the graph.
     */
    const auto payload = Payload(table);
    const auto count   = FaceCount(table, payload);
    const auto best    = Local(normalMetric ? bound : bound * bound);
    const auto face    = Local(UInt(0xffffffffu));
    const auto u       = Local(Constant(0));
    const auto v       = Local(Constant(0));
    Traverse(
        table,
        [&](const Vector3& low, const Vector3& high) {
            const auto axis = [&](Value x, Value lo, Value hi) {
                return furthest ? Max(Abs(x - lo), Abs(x - hi)) : x - Min(Max(x, lo), hi);
            };
            const auto d = MakeVector(
                axis(point.x_, low.x_, high.x_),
                axis(point.y_, low.y_, high.y_),
                axis(point.z_, low.z_, high.z_));
            /*
             * Visit equal bounds too. An earlier source face can have the
             * same distance even if the BVH visited its sibling first.
             */
            const auto squared = Dot(d, d);
            const auto limit   = best.Get();
            return furthest ? limit <= squared : (normalMetric ? Sqrt(squared) : squared) <= limit;
        },
        [&](Value id) {
            If(id < count, [&] {
                /*
                 * Exclude zero-area and sliver triangles relative to total edge
                 * length squared, matching Warp's unsigned point queries.
                 */
                const auto [a, b, c] = Face(table, payload, id);
                const auto ab        = b - a;
                const auto ac        = c - a;
                const auto bc        = c - b;
                const auto normal    = Cross(ab, ac);
                const auto scale     = Dot(ab, ab) + Dot(ac, ac) + Dot(bc, bc);
                const auto quality   = Length(normal) / Select(0.0f < scale, scale, Constant(1));
                If(1.0e-6f <= quality, [&] {
                    const auto sample =
                        furthest ? Furthest(point, a, b, c) : Closest(point, a, b, c);
                    /*
                     * Prefer the first original primitive for exact ties,
                     * independent of traversal order. A tie with the initial
                     * exclusive bound is still a miss.
                     */
                    const auto metric = normalMetric ? Sqrt(sample.squared_) : sample.squared_;
                    const auto prior = best.Get(), previous = face.Get();
                    const auto improved = furthest ? prior < metric : metric < prior;
                    const auto equal    = (AsUInt(metric) ^ AsUInt(prior)) < UInt(1);
                    const auto tie      = Select(
                        equal,
                        Select(id < previous, Select(previous < count, UInt(1), UInt(0)), UInt(0)),
                        UInt(0));
                    If(UInt(0) < Select(improved, UInt(1), tie), [&] {
                        best.Set(metric);
                        face.Set(id);
                        /*
                         * The query retains the second and third weights
                         * and reconstructs the first at the return boundary.
                         */
                        const auto last = 1.0f - sample.u_ - sample.v_;
                        u.Set(1.0f - sample.v_ - last);
                        v.Set(sample.v_);
                    });
                });
            });
        });
    const auto selected = face.Get();
    const auto hit      = selected < count;
    /*
     * Freeze the winning coordinates together. Both closest and furthest
     * point queries use the closest-feature adjoint of the selected face
     * in Warp 1.20.1, even when the forward result is a furthest vertex.
     */
    const auto outputs = Vec({u.Get(), v.Get()});
    const auto input   = Vec({point.x_, point.y_, point.z_});
    const auto weights =
        Recording::Current().WithPullbacks(std::array{input}, outputs, [=](Value seed) {
            const auto zero = Constant(0);
            const auto x = Local(zero), y = Local(zero), z = Local(zero);
            If(hit, [&] {
                const auto [a, b, c] = Face(table, payload, selected);
                const auto g         = PointDerivative(ProjectPoint(point, a, b, c), seed);
                x.Set(g.x_);
                y.Set(g.y_);
                z.Set(g.z_);
            });
            return std::vector<Value>{Vec({x.Get(), y.Get(), z.Get()})};
        });
    /*
     * The extra unsigned distance is a Parallix convenience. At a hit
     * the selected surface contributes a unit displacement. At a miss
     * distance is the bound, with the identity derivative in that slot.
     */
    const auto distance = Select(hit, normalMetric ? best.Get() : Sqrt(best.Get()), bound);
    const auto metric =
        Recording::Current().WithPullbacks(std::array{input, bound}, distance, [=](Value seed) {
            const auto zero = Constant(0);
            const auto x = Local(zero), y = Local(zero), z = Local(zero);
            If(hit, [&] {
                const auto [a, b, c] = Face(table, payload, selected);
                const auto surface =
                    a * weights[0] + b * weights[1] + c * (1.f - weights[0] - weights[1]);
                const auto g = Normalize(point - surface) * seed;
                x.Set(g.x_);
                y.Set(g.y_);
                z.Set(g.z_);
            });
            return std::vector<Value>{Vec({x.Get(), y.Get(), z.Get()}), Select(hit, zero, seed)};
        });
    return {hit, selected, weights[0], weights[1], metric, Constant(0)};
}

/**
 * @brief Snapshot a discrete inside test without reversing its traversal.
 * @param point Original query position.
 * @param sign Local signed classification computed only on a hit.
 * @return Signed result with a zero spatial derivative.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
Value Classification(const Vector3& point, Value sign) {
    const auto position = Vec({point.x_, point.y_, point.z_});
    return Recording::Current().WithPullback(position, sign.Get(), [](Value) {
        const auto zero = Constant(0);
        return Vec({zero, zero, zero});
    });
}

}

namespace {
/**
 * @brief Initialize a bounded preorder cursor for a global tree or subtree.
 * @param kind Compile-time predicate.
 * @param table Packed hierarchy.
 * @param origin Query corner, center or starting point.
 * @param direction Upper corner or direction.
 * @param radius Nonnegative sphere or sweep radius.
 * @param root Optional subtree node, UINT32_MAX selects the whole hierarchy.
 * @return Per-thread traversal state.
 * @throws std::logic_error For incompatible graph operands.
 */
BvhQuery BeginQuery(
    BvhQuery::Kind       kind,
    Value                table,
    const Vector3&       origin,
    const Vector3&       direction,
    Value                radius,
    std::optional<Value> root) {
    const auto [start, limit] = Subtree(table, root);
    using enum BvhQuery::Kind;
    const bool mesh    = kind == MESH_AABB || kind == MESH_SPHERE;
    const auto payload = mesh ? Payload(table) : Value{};
    const auto faces   = mesh ? FaceCount(table, payload) : Value{};
    const auto extent  = kind == SPHERE || kind == MESH_SPHERE ? radius * radius : radius;
    const auto axis    = kind == RAY || kind == CAPSULE ? InverseDirection(direction) : direction;
    return {kind, table, origin, axis, extent, payload, faces, Local(start), limit};
}

/**
 * @brief Identify the two predicates that return mesh face indices.
 * @param kind Static predicate of the first alternative.
 * @return True for a mesh traversal.
 */
bool IsMeshQuery(BvhQuery::Kind kind) noexcept {
    return kind == BvhQuery::Kind::MESH_AABB || kind == BvhQuery::Kind::MESH_SPHERE;
}

/**
 * @brief Emit guarded walks sharing a single mutable state and completion flag.
 * @param query Traversal including its current cursor and subtree bound.
 * @param id Unsigned local updated only on successful visits.
 * @param bound Optional ray or capsule distance.
 * @param found Local set to one after the first accepted primitive.
 * @throws std::logic_error For invalid handles or recording scopes.
 */
void ResumeQuery(const BvhQuery& query, Value id, std::optional<Value> bound, Value found) {
    /*
     * Only the selected arm may read a hierarchy or advance the cursor.
     * Carry the merged position through nested choices so that consuming
     * this snapshot never changes either input cursor.
     */
    if (query.choice_) {
        const auto choice = Recording::Current().Recall<QueryChoice>(*query.choice_);
        const auto resume = [&](BvhQuery arm) {
            arm.cursor_ = query.cursor_;
            arm.limit_  = query.limit_;
            ResumeQuery(arm, id, bound, found);
        };
        If(choice.condition_, [&] { resume(choice.yes_); });
        If(UInt(0) < Select(choice.condition_, UInt(0), UInt(1)), [&] { resume(choice.no_); });
        return;
    }
    using enum BvhQuery::Kind;
    const auto kind = query.kind_;
    const bool mesh = IsMeshQuery(kind);
    const auto test = [&](const Vector3& low, const Vector3& high) {
        if (kind == AABB || kind == MESH_AABB) {
            return BoxesTouch(query.origin_, query.direction_, low, high);
        }
        if (kind == SPHERE || kind == MESH_SPHERE) {
            return SphereTouches(query.origin_, query.extent_, low, high);
        }
        const auto end = bound ? *bound : AsFloat(UInt(0x7f800000u));
        if (kind == CAPSULE) {
            const Vector3 inflate{query.extent_, query.extent_, query.extent_};
            return Slabs(low - inflate, high + inflate, query.origin_, query.direction_, end);
        }
        return Slabs(low, high, query.origin_, query.direction_, end, false, true);
    };
    const auto accept = [&](Value index) {
        id.Set(index);
        found.Set(UInt(1));
    };
    Walk(
        query.table_,
        query.cursor_,
        query.limit_,
        test,
        [&](Value index) {
            if (!mesh) {
                accept(index);
                return;
            }
            If(index < query.faces_, [&] {
                if (kind == MESH_AABB) {
                    accept(index);
                    return;
                }
                const auto [a, b, c] = Face(query.table_, query.payload_, index);
                If(TriangleDistanceSquared(query.origin_, a, b, c) <= query.extent_,
                   [&] { accept(index); });
            });
        },
        found);
}

/**
 * @brief Advance to a single leaf, retaining the next cursor even on early exit.
 * @param query Per-thread state created by a matching query constructor.
 * @param id Mutable unsigned output, unchanged on exhaustion.
 * @param bound Exclusive ray cutoff or inclusive capsule cutoff.
 * @param mesh Require a mesh cursor instead of a box cursor.
 * @return A recorded boolean indicating whether a candidate was accepted.
 * @throws std::logic_error For incorrect query or output types.
 */
Value AdvanceQuery(const BvhQuery& query, Value id, std::optional<Value> bound, bool mesh) {
    const auto kind = query.kind_;
    if (mesh != IsMeshQuery(kind)) {
        throw std::logic_error("Mismatched spatial query iterator");
    }
    if (bound && Detail::Recording::Current().Resolve(*bound).type_ != "f32") {
        throw std::logic_error("Expected a floating distance limit");
    }
    const auto found = Local(UInt(0));
    ResumeQuery(query, id, bound, found);
    return UInt(0) < found.Get();
}

/**
 * @brief Capture the active width once, before traversing any nodes.
 * @param query Identical per-lane initial state.
 * @return A tile cursor initially marked valid, even for an empty hierarchy.
 * @throws std::logic_error For divergent creation.
 */
TileQuery StartTile(const BvhQuery& query) {
    Detail::Recording::Current().RequireGroup();
    const auto remaining = Count() - (Tid() - TileLane());
    return {
        query, Local(UInt(1)), Select(remaining < UInt(kGroupSize), remaining, UInt(kGroupSize))};
}

/**
 * @brief Use the first matching leaf to anchor a parallel preorder window.
 * @param state Tile cursor advanced identically by every active lane.
 * @param mesh Require a face query when true.
 * @return Unsigned primitive index or UINT32_MAX for an unoccupied slot.
 * @throws std::logic_error For a mismatched cursor or invalid graph operands.
 */
Value AdvanceTile(const TileQuery& state, bool mesh) {
    /*
     * A common stackless search skips empty subtrees. Its first match
     * guarantees a nonempty batch, so validity needs no in-loop barrier.
     * Each other lane independently checks one following node. Internal
     * nodes leave holes. A partial group only consumes its active width.
     */
    const auto& query = state.query_;
    if (query.choice_) {
        throw std::logic_error("Tiled queries require a uniform static traversal");
    }
    const auto invalid = UInt(UINT32_MAX);
    const auto result  = Local(invalid);
    const auto found   = AdvanceQuery(query, result, std::nullopt, mesh);
    state.valid_.Set(Select(found, UInt(1), UInt(0)));
    If(found, [&] {
        const auto first = query.cursor_.Get() - UInt(1);
        const auto next  = first + state.width_;
        query.cursor_.Set(Select(next < query.limit_, next, query.limit_));
        const auto lane = TileLane();
        If(UInt(0) < lane, [&] {
            result.Set(invalid);
            const auto index = first + lane;
            If(index < query.limit_, [&] {
                const auto base      = UInt(kHeaderWords) + index * UInt(kNodeWords);
                const auto primitive = ReadWord(query.table_, base + UInt(7));
                If(UInt(0) < primitive, [&] {
                    const auto low  = Point(query.table_, base);
                    const auto high = Point(query.table_, base + UInt(3));
                    const auto hit  = query.kind_ == BvhQuery::Kind::RAY
                                          ? Slabs(
                                                low,
                                                high,
                                                query.origin_,
                                                query.direction_,
                                                AsFloat(UInt(0x7f800000u)),
                                                false,
                                                true)
                                          : BoxesTouch(query.origin_, query.direction_, low, high);
                    const auto id =
                        mesh ? Select(primitive <= query.faces_, primitive - UInt(1), invalid)
                             : primitive - UInt(1);
                    result.Set(Select(hit, id, invalid));
                });
            });
        });
    });
    return result.Get();
}

}  // namespace

/**
 * @brief Start a workgroup query for overlapping boxes.
 * @param table Immutable hierarchy or a bound device tree.
 * @param lower Common minimum corner.
 * @param upper Common maximum corner.
 * @return A cursor shared logically by the active lanes.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
TileQuery TileBvhQueryAabb(Value table, const Vector3& lower, const Vector3& upper) {
    return StartTile(BvhQueryAabb(table, lower, upper));
}

/**
 * @brief Start a workgroup query for ray and box hits.
 * @param table Immutable hierarchy or a bound device tree.
 * @param origin Common ray origin.
 * @param direction Common nonzero displacement.
 * @return A cursor shared logically by the active lanes.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
TileQuery TileBvhQueryRay(Value table, const Vector3& origin, const Vector3& direction) {
    return StartTile(BvhQueryRay(table, origin, direction));
}

/**
 * @brief Start a workgroup query for overlapping face boxes.
 * @param table Immutable hierarchy or a bound device tree.
 * @param lower Common minimum corner.
 * @param upper Common maximum corner.
 * @return A cursor shared logically by the active lanes.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
TileQuery TileMeshQueryAabb(Value table, const Vector3& lower, const Vector3& upper) {
    return StartTile(MeshQueryAabb(table, lower, upper));
}

/**
 * @brief Advance to a batch of box candidates.
 * @param query Uniform workgroup cursor.
 * @return Original unsigned ID for this lane or UINT32_MAX for an empty slot.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
Value TileBvhQueryNext(const TileQuery& query) {
    return AdvanceTile(query, false);
}

/**
 * @brief Advance to a batch of mesh faces.
 * @param query Uniform workgroup cursor.
 * @return Original unsigned ID for this lane or UINT32_MAX for an empty slot.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
Value TileMeshQueryAabbNext(const TileQuery& query) {
    return AdvanceTile(query, true);
}

/**
 * @brief Read the workgroup continuation flag.
 * @param query Cursor created by a tiled BVH or mesh query.
 * @return True before the first batch or after a nonempty batch.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
Value TileQueryValid(const TileQuery& query) {
    return UInt(0) < query.valid_.Get();
}

/**
 * @brief Snapshot one of two spatial cursors at the current lane position.
 * @param condition Boolean node evaluated before either cursor advances again.
 * @param yes Query used on true lanes.
 * @param no Alternate query in the same family, either both BVH or both mesh.
 * @return Independent traversal starting at the selected cursor's next node.
 * @throws std::logic_error For mixed families, invalid scopes or non-boolean conditions.
 */
BvhQuery Select(Value condition, const BvhQuery& yes, const BvhQuery& no) {
    /*
     * Snapshot the next index even for a partially consumed cursor. The new
     * local is also the lifetime anchor for named calls and nested choices.
     */
    if (IsMeshQuery(yes.kind_) != IsMeshQuery(no.kind_)) {
        throw std::logic_error("Cannot select between BVH and mesh queries");
    }
    auto result     = yes;
    result.cursor_  = Local(Select(condition, yes.cursor_.Get(), no.cursor_.Get()));
    result.limit_   = Select(condition, yes.limit_, no.limit_);
    auto& recording = Detail::Recording::Current();
    if (yes.choice_ || no.choice_ || yes.kind_ != no.kind_ ||
        yes.table_.index_ != no.table_.index_ || yes.table_.recording_ != no.table_.recording_) {
        result.choice_ = recording.Keep(Detail::QueryChoice{condition, yes, no}, result.cursor_);
        return result;
    }

    /*
     * For a common predicate and binding, merge only the query arguments.
     * Bounds tests and the tree walk stay specialized and are emitted once.
     */
    const auto merge = [&](const Vector3& a, const Vector3& b) {
        return Vector3{
            Select(condition, a.x_, b.x_),
            Select(condition, a.y_, b.y_),
            Select(condition, a.z_, b.z_)};
    };
    result.origin_    = merge(yes.origin_, no.origin_);
    result.direction_ = merge(yes.direction_, no.direction_);
    result.extent_    = Select(condition, yes.extent_, no.extent_);
    return result;
}

/**
 * @brief Locate a validated coordinate block after the hierarchy and group directory.
 * @param table Packed mesh binding.
 * @return First word of the face block, or the storage size on truncation.
 * @throws std::logic_error For invalid scope or operand types.
 */
Value Detail::MeshPayload(Value table) {
    return Payload(table);
}

/**
 * @brief Find a subtree root by sparse unsigned group bits.
 * @param table Packed hierarchy.
 * @param group Group ID expressed as a u32 word.
 * @return Unsigned root or UINT32_MAX for an absent group.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
Value BvhGetGroupRoot(Value table, Value group) {
    const auto header = ReadWord(table, UInt(0));
    const auto count  = NodeCount(table);
    const auto base   = UInt(kHeaderWords) + count * UInt(kNodeWords);
    const auto length = GroupCount(table, header, base);
    const auto first  = Local(UInt(0));
    const auto end    = Local(length);
    While(
        [&] { return first.Get() < end.Get(); },
        [&] {
            const auto lo      = first.Get();
            const auto mid     = lo + (end.Get() - lo) / UInt(2);
            const auto id      = ReadWord(table, base + UInt(1) + UInt(2) * mid);
            const auto advance = id < group;
            first.Set(Select(advance, mid + UInt(1), lo));
            end.Set(Select(advance, end.Get(), mid));
        });
    /*
     * An ungrouped nonempty hierarchy has one implicit group numbered zero.
     * Preserve the missing-group sentinel for empty trees.
     */
    const auto single   = Select(group < UInt(1), UInt(0), UInt(UINT32_MAX));
    const auto fallback = Select(UInt(0) < count, single, UInt(UINT32_MAX));
    const auto result   = Local(Select(header < UInt(kGroupedBvh), fallback, UInt(UINT32_MAX)));
    If(first.Get() < length, [&] {
        const auto address = base + UInt(1) + UInt(2) * first.Get();
        const auto key     = ReadWord(table, address);
        const auto root    = ReadWord(table, address + UInt(1));
        If((key ^ group) <= UInt(0),
           [&] { result.Set(Select(root < count, root, UInt(UINT32_MAX))); });
    });
    return result.Get();
}

/**
 * @brief Find a face group in a packed mesh.
 * @param table Packed hierarchy.
 * @param group Group ID expressed as a u32 word.
 * @return Unsigned root or UINT32_MAX for an absent group.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
Value MeshGetGroupRoot(Value table, Value group) {
    return BvhGetGroupRoot(table, group);
}

/**
 * @brief Start a resumable query for closed box overlap.
 * @param table Packed hierarchy or device tree binding.
 * @param lower Lower query corner.
 * @param upper Upper query corner.
 * @param root Optional subtree root, UINT32_MAX selects the global root.
 * @return A cursor advanced by BvhQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
BvhQuery
BvhQueryAabb(Value table, const Vector3& lower, const Vector3& upper, std::optional<Value> root) {
    return BeginQuery(BvhQuery::Kind::AABB, table, lower, upper, Constant(0), root);
}

/**
 * @brief Start a resumable query for ray and box intersection.
 * @param table Packed hierarchy or device tree binding.
 * @param start Ray or segment origin.
 * @param direction Ray displacement, not necessarily normalized.
 * @param root Optional subtree root, UINT32_MAX selects the global root.
 * @return A cursor advanced by BvhQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
BvhQuery BvhQueryRay(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    std::optional<Value> root) {
    return BeginQuery(BvhQuery::Kind::RAY, table, start, direction, Constant(0), root);
}

/**
 * @brief Start a resumable query for sphere and box contact.
 * @param table Packed hierarchy or device tree binding.
 * @param center Sphere center.
 * @param radius Sphere radius, clamped to zero when negative.
 * @param root Optional subtree root, UINT32_MAX selects the global root.
 * @return A cursor advanced by BvhQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
BvhQuery
BvhQuerySphere(Value table, const Vector3& center, Value radius, std::optional<Value> root) {
    return BeginQuery(
        BvhQuery::Kind::SPHERE, table, center, center, Max(radius, Constant(0)), root);
}

/**
 * @brief Start a resumable query for a conservative swept sphere test against inflated boxes.
 * @param table Packed hierarchy or device tree binding.
 * @param start Ray or segment origin.
 * @param direction Ray displacement, not necessarily normalized.
 * @param radius Sphere radius, clamped to zero when negative.
 * @param root Optional subtree root, UINT32_MAX selects the global root.
 * @return A cursor advanced by BvhQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
BvhQuery BvhQueryCapsule(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    Value                radius,
    std::optional<Value> root) {
    return BeginQuery(
        BvhQuery::Kind::CAPSULE, table, start, direction, Max(radius, Constant(0)), root);
}

/**
 * @brief Start a resumable query for face bounding box overlap.
 * @param table Packed hierarchy or device tree binding.
 * @param lower Lower query corner.
 * @param upper Upper query corner.
 * @return A cursor advanced by MeshQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
BvhQuery MeshQueryAabb(Value table, const Vector3& lower, const Vector3& upper) {
    return BeginQuery(BvhQuery::Kind::MESH_AABB, table, lower, upper, Constant(0), std::nullopt);
}

/**
 * @brief Start a resumable query for sphere and triangle contact.
 * @param table Packed hierarchy or device tree binding.
 * @param center Sphere center.
 * @param radius Sphere radius, clamped to zero when negative.
 * @return A cursor advanced by MeshQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
BvhQuery MeshQuerySphere(Value table, const Vector3& center, Value radius) {
    return BeginQuery(
        BvhQuery::Kind::MESH_SPHERE, table, center, center, Max(radius, Constant(0)), std::nullopt);
}

/**
 * @brief Resume traversal until the next match or exhaustion.
 * @param query Cursor captured before the loop.
 * @param id Unsigned local receiving a primitive or face ID only on a hit.
 * @param maxDistance Exclusive ray cutoff or inclusive capsule cutoff. Only decrease it during
 * traversal.
 * @return True for a match. Repeated calls after exhaustion remain false.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
Value BvhQueryNext(const BvhQuery& query, Value id, std::optional<Value> maxDistance) {
    return AdvanceQuery(query, id, maxDistance, false);
}

/**
 * @brief Resume traversal until the next match or exhaustion.
 * @param query Cursor captured before the loop.
 * @param id Unsigned local receiving a primitive or face ID only on a hit.
 * @return True for a match. Repeated calls after exhaustion remain false.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
Value MeshQueryNext(const BvhQuery& query, Value id) {
    return AdvanceQuery(query, id, std::nullopt, true);
}

/**
 * @brief Resume traversal until the next match or exhaustion.
 * @param query Cursor captured before the loop.
 * @param id Unsigned local receiving a primitive or face ID only on a hit.
 * @return True for a match. Repeated calls after exhaustion remain false.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
Value MeshQueryAabbNext(const BvhQuery& query, Value id) {
    return AdvanceQuery(query, id, std::nullopt, true);
}

/**
 * @brief Visit all primitive boxes intersecting the ray interval [0, bound).
 * @param table Word table bound to Bvh::Words().
 * @param start Origin in mesh space.
 * @param direction Ray direction.
 * @param bound Nonnegative maximum ray parameter.
 * @param visit Builder receiving the original unsigned primitive ID inside the hit region.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void BvhQueryRay(
    Value                             table,
    const Vector3&                    start,
    const Vector3&                    direction,
    Value                             bound,
    const std::function<void(Value)>& visit) {
    const auto inverse = InverseDirection(direction);
    Traverse(
        table,
        [&](const Vector3& low, const Vector3& high) {
            return Slabs(low, high, start, inverse, bound, false);
        },
        visit);
}

/**
 * @brief Visit all boxes that overlap a closed query box.
 * @param table Word table bound to Bvh::Words().
 * @param lower Minimum corner.
 * @param upper Maximum corner.
 * @param visit Builder receiving the original unsigned primitive ID inside the hit region.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void BvhQueryAabb(
    Value                             table,
    const Vector3&                    lower,
    const Vector3&                    upper,
    const std::function<void(Value)>& visit) {
    Traverse(
        table,
        [&](const Vector3& low, const Vector3& high) {
            return BoxesTouch(lower, upper, low, high);
        },
        visit);
}

/**
 * @brief Visit all boxes touching or overlapping a sphere.
 * @param table Word table bound to Bvh::Words().
 * @param center Sphere center.
 * @param radius Nonnegative radius.
 * @param visit Builder receiving the original unsigned primitive ID inside the hit region.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void BvhQuerySphere(
    Value                             table,
    const Vector3&                    center,
    Value                             radius,
    const std::function<void(Value)>& visit) {
    const auto r       = Max(radius, Constant(0));
    const auto squared = r * r;
    Traverse(
        table,
        [&](const Vector3& low, const Vector3& high) {
            return SphereTouches(center, squared, low, high);
        },
        visit);
}

/**
 * @brief Find the closest triangle along a ray using the embedded mesh hierarchy.
 * @param table Word table bound to Bvh::Words().
 * @param start Origin in mesh space.
 * @param direction Ray direction.
 * @param bound Nonnegative maximum ray parameter.
 * @param root Optional subtree node. UINT32_MAX selects the whole tree.
 * @return Hit expressions valid in the current scope.
 * @throws std::logic_error For invalid operands or recording scope.
 */
RayHit MeshQueryRay(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    Value                bound,
    std::optional<Value> root) {
    /*
     * Save winning barycentrics and face independently of the traversal scope.
     * The closest parameter shortens subsequent slab tests.
     */
    const auto faces = ReadWord(table, UInt(1));
    const auto face  = Local(UInt(0xffffffffu));
    const auto best  = Local(bound);
    const auto u     = Local(Constant(0));
    const auto v     = Local(Constant(0));
    const auto nx    = Local(Constant(0));
    const auto ny    = Local(Constant(0));
    const auto nz    = Local(Constant(0));
    const auto sign  = Local(Constant(0));
    Intersections(
        table,
        start,
        direction,
        root,
        [&] { return best.Get(); },
        std::nullopt,
        [&](Value          id,
            Value          distance,
            Value          first,
            Value          second,
            Value          determinant,
            const Vector3& e1,
            const Vector3& e2) {
            If(distance < best.Get(), [&] {
                const auto area   = Cross(e1, e2);
                const auto normal = Normalize(area);
                sign.Set(determinant);
                best.Set(distance);
                face.Set(id);
                u.Set(first);
                v.Set(second);
                nx.Set(normal.x_);
                ny.Set(normal.y_);
                nz.Set(normal.z_);
            });
        });
    /*
     * Snapshot all outputs together. The custom rule avoids replaying
     * mutable traversal state and fetches geometry only when differentiated.
     * Face selection, orientation and normals carry no ray derivatives.
     */
    const auto selected = face.Get();
    const auto hit      = selected < faces;
    const auto outputs =
        Vec({best.Get(), u.Get(), v.Get(), sign.Get(), nx.Get(), ny.Get(), nz.Get()});
    const std::array inputs{
        Vec({start.x_, start.y_, start.z_}), Vec({direction.x_, direction.y_, direction.z_})};
    const auto result =
        Detail::Recording::Current().WithPullbacks(inputs, outputs, [=](Value seed) {
            return Detail::RayDerivatives(
                start, direction, [=] { return TriangleAt(table, selected); }, hit, seed);
        });
    return {
        hit,
        selected,
        result[0],
        result[1],
        result[2],
        {result[4], result[5], result[6]},
        result[3]
    };
}

/**
 * @brief Update caller-supplied ray outputs on a hit, retaining all initial values on a miss.
 * @param table Mesh table or device BVH binding.
 * @param start Ray origin in mesh space.
 * @param direction Non-normalized ray direction.
 * @param bound Exclusive upper ray parameter.
 * @param t Initialized f32 hit parameter.
 * @param u Initialized f32 first vertex weight.
 * @param v Initialized f32 second vertex weight.
 * @param sign Initialized f32 signed determinant.
 * @param normal Initialized geometric normal.
 * @param face Initialized unsigned face index.
 * @param root Optional subtree node. UINT32_MAX selects the whole tree.
 * @return Boolean expression indicating a successful intersection.
 * @throws std::logic_error For incompatible operands or an invalid recording scope.
 */
Value MeshQueryRay(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    Value                bound,
    Value&               t,
    Value&               u,
    Value&               v,
    Value&               sign,
    Vector3&             normal,
    Value&               face,
    std::optional<Value> root) {
    /*
     * Construct the entire replacement before publishing any output.
     * The selections also propagate derivatives of the old values on misses.
     */
    const auto ray   = MeshQueryRay(table, start, direction, bound, root);
    const auto merge = [&](Value next, Value previous) { return Select(ray.hit_, next, previous); };
    const auto distance = merge(ray.t_, t), first = merge(ray.u_, u), second = merge(ray.v_, v);
    const auto orientation = merge(ray.sign_, sign), id = merge(ray.face_, face);
    const Vector3 n{
        merge(ray.normal_.x_, normal.x_),
        merge(ray.normal_.y_, normal.y_),
        merge(ray.normal_.z_, normal.z_)};
    t      = distance;
    u      = first;
    v      = second;
    sign   = orientation;
    normal = n;
    face   = id;
    return ray.hit_;
}

/**
 * @brief Stop traversal on the first triangle with a ray parameter in [0, bound).
 * @param table Word table bound to a triangle hierarchy.
 * @param start Ray origin in mesh space.
 * @param direction Ray direction in mesh space.
 * @param bound Exclusive upper ray parameter.
 * @param root Optional subtree node. UINT32_MAX selects the whole tree.
 * @return A boolean occlusion result.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Value MeshQueryRayAnyHit(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    Value                bound,
    std::optional<Value> root) {
    /*
     * Shadow rays need neither the closest distance nor shading attributes.
     */
    const auto found = Local(UInt(0));
    Intersections(
        table,
        start,
        direction,
        root,
        [&] { return bound; },
        found,
        [&](Value, Value distance, Value, Value, Value, const Vector3&, const Vector3&) {
            If(distance < bound, [&] { found.Set(UInt(1)); });
        });
    return UInt(0) < found.Get();
}

/**
 * @brief Count forward triangle intersections including hits at the origin.
 * @param table Word table bound to a triangle hierarchy.
 * @param start Ray origin in mesh space.
 * @param direction Ray direction in mesh space.
 * @param root Optional subtree node. UINT32_MAX selects the whole tree.
 * @return Unsigned number of triangle hits, counting coincident faces separately.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Value MeshQueryRayCountIntersections(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    std::optional<Value> root) {
    /*
     * Keep the slab bound fixed while walking the full hierarchy.
     */
    const auto count = Local(UInt(0));
    const auto far   = Constant(std::numeric_limits<float>::max());
    Intersections(
        table,
        start,
        direction,
        root,
        [&] { return far; },
        std::nullopt,
        [&](Value, Value, Value, Value, Value, const Vector3&, const Vector3&) {
            count.Set(count.Get() + UInt(1));
        });
    return count.Get();
}

/**
 * @brief Find the closest point and classify an outward-oriented closed mesh by axis votes.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative exclusive upper distance.
 * @return Closest sample with sign zero on a miss.
 * @throws std::logic_error For invalid operands or recording scope.
 */
MeshPoint MeshQueryPoint(Value table, const Vector3& point, Value bound) {
    auto       result = Search(table, point, bound, false);
    const auto sign   = Local(Constant(0));
    If(result.hit_, [&] {
        const auto votes = Local(UInt(0));
        ForRange(UInt(3), [&](Value axis) {
            const auto basis = [&](std::uint32_t j) {
                return Select((axis ^ UInt(j)) < UInt(1), Constant(1), Constant(0));
            };
            const Vector3 direction{basis(0), basis(1), basis(2)};
            const auto    hit =
                MeshQueryRay(table, point, direction, Constant(std::numeric_limits<float>::max()));
            /*
             * An exiting ray sees the back of the closest face. A miss has zero determinant.
             */
            votes.Set(votes.Get() + Select(hit.sign_ < 0.0f, UInt(1), UInt(0)));
        });
        sign.Set(Select(UInt(1) < votes.Get(), Constant(-1), Constant(1)));
    });
    result.sign_ = Classification(point, sign);
    return result;
}

namespace {
/**
 * @brief Sum oriented triangle solid angles in original face order.
 * @param table Packed mesh.
 * @param position Query location.
 * @param count Number of triangles.
 * @param payload First face vertex address.
 * @return Winding number without a far-field approximation.
 * @throws std::logic_error For invalid graph operands.
 */
Value Winding(Value table, const Vector3& position, Value count, Value payload) {
    const auto angle = Local(Constant(0));
    ForRange(count, [&](Value id) {
        const auto [a, b, c]   = Face(table, payload, id);
        const auto x           = Normalize(a - position);
        const auto y           = Normalize(b - position);
        const auto z           = Normalize(c - position);
        const auto determinant = Dot(x, Cross(y - x, z - x));
        If(0.0f < Abs(determinant), [&] {
            const auto denominator = 1.0f + Dot(x, y) + Dot(x, z) + Dot(y, z);
            angle.Set(angle.Get() + Atan2(determinant, denominator));
        });
    });
    return angle.Get() * (0.5f / std::numbers::pi_v<float>);
}

/**
 * @brief Weight a face by the angle subtended at its closest feature.
 * @param a First vertex.
 * @param b Second vertex.
 * @param c Third vertex.
 * @param closest Closest point on this face.
 * @param tolerance Squared feature distance threshold.
 * @return Corner angle, pi for an edge or two pi for the interior.
 * @throws std::logic_error For invalid graph operands.
 */
Value FeatureAngle(
    const Vector3& a,
    const Vector3& b,
    const Vector3& c,
    const Vector3& closest,
    Value          tolerance) {
    constexpr auto kPi = std::numbers::pi_v<float>;
    const auto     ab = b - a, ac = c - a, bc = c - b;
    const auto     da = closest - a, db = closest - b, dc = closest - c;
    const auto     weight = Local(Constant(2 * kPi));
    const auto     edge   = [&](const Vector3& e, const Vector3& d) {
        const auto length     = Dot(e, e);
        const auto projection = Dot(e, d);
        If(length * Dot(d, d) - projection * projection < tolerance * length,
           [&] { weight.Set(Constant(kPi)); });
    };
    edge(ab, da);
    edge(bc, db);
    edge(ac, da);

    /*
     * At a vertex the adjacent edge directions determine the angle. Choose
     * one cosine before expanding the portable inverse cosine polynomial.
     */
    const auto first  = Dot(da, da);
    const auto second = Dot(db, db);
    const auto third  = Dot(dc, dc);
    If(Min(first, Min(second, third)) < tolerance, [&] {
        const auto u = Normalize(ab), v = Normalize(ac), w = Normalize(bc);
        const auto cosine = Select(
            first < tolerance,
            Dot(u, v),
            Select(second < tolerance, Detail::NativeNegate(Dot(u, w)), Dot(v, w)));
        weight.Set(Acos(Max(Constant(-1), Min(Constant(1), cosine))));
    });
    return weight.Get();
}

/**
 * @brief Accumulate the unit normals of faces sharing a closest feature.
 * @param table Packed mesh.
 * @param position Query position.
 * @param nearest Closest point and unsigned distance.
 * @param epsilon Relative matching tolerance.
 * @param meanEdge Optional precomputed mean edge length for repeated queries.
 * @return Warp sign convention for one successful query.
 * @throws std::logic_error For invalid graph operands.
 */
Value PseudoNormalSign(
    Value                table,
    const Vector3&       position,
    const MeshPoint&     nearest,
    Value                epsilon,
    std::optional<Value> meanEdge) {
    const auto payload = Payload(table);
    const auto count   = FaceCount(table, payload);
    const auto mean    = [&] {
        if (meanEdge) {
            return *meanEdge;
        }
        const auto total = Local(Constant(0));
        ForRange(count, [&](Value id) {
            const auto [a, b, c] = Face(table, payload, id);
            total.Set(total.Get() + (Length(b - a) + Length(c - a) + Length(c - b)));
        });
        return total.Get() / (3.0f * Float(count));
    }();
    const auto delta   = mean * Max(epsilon, Constant(0));
    const auto cutoff  = nearest.distance_ + delta;
    const auto maximum = cutoff * cutoff;
    const auto x = Local(Constant(0)), y = Local(Constant(0)), z = Local(Constant(0));
    Traverse(
        table,
        [&](const Vector3& low, const Vector3& high) {
            return SphereTouches(position, maximum, low, high);
        },
        [&](Value id) {
            If(id < count, [&] {
                const auto [a, b, c] = Face(table, payload, id);
                const auto ab = b - a, ac = c - a, bc = c - b;
                const auto normal  = Cross(ab, ac);
                const auto scale   = Dot(ab, ab) + Dot(ac, ac) + Dot(bc, bc);
                const auto quality = Length(normal) / Select(0.0f < scale, scale, Constant(1));
                If(1.0e-6f <= quality, [&] {
                    const auto hit         = Closest(position, a, b, c);
                    const auto winningFace = (id ^ nearest.face_) < UInt(1);
                    If(UInt(0) < Select(
                                     winningFace,
                                     UInt(1),
                                     Select(hit.squared_ < maximum, UInt(1), UInt(0))),
                       [&] {
                           const auto point =
                               a * hit.u_ + b * hit.v_ + c * (1.0f - hit.u_ - hit.v_);
                           const auto weighted =
                               Normalize(normal) * FeatureAngle(a, b, c, point, delta * delta);
                           x.Set(x.Get() + weighted.x_);
                           y.Set(y.Get() + weighted.y_);
                           z.Set(z.Get() + weighted.z_);
                       });
                });
            });
        });
    const auto    closest = MeshEvalPosition(table, nearest.face_, nearest.u_, nearest.v_);
    const Vector3 normal{x.Get(), y.Get(), z.Get()};
    return Select(0.0f < Dot(normal, position - closest), Constant(1), Constant(-1));
}
}

/**
 * @brief Classify the closest surface with angle-weighted incident normals.
 * @param table Packed mesh binding.
 * @param point Query position.
 * @param bound Exclusive distance limit.
 * @param epsilon Relative distance tolerance, defaulting to 0.001.
 * @param meanEdge Optional mean over all three edges of every triangle.
 * @return Closest point with sign zero on a miss.
 * @throws std::logic_error For invalid graph expressions.
 */
MeshPoint MeshQueryPointSignNormal(
    Value                table,
    const Vector3&       point,
    Value                bound,
    std::optional<Value> epsilon,
    std::optional<Value> meanEdge) {
    auto       result = Search(table, point, bound, false, true);
    const auto sign   = Local(Constant(0));
    If(result.hit_, [&] {
        sign.Set(PseudoNormalSign(
            table, point, result, epsilon ? *epsilon : Constant(0.001f), meanEdge));
    });
    result.sign_ = Classification(point, sign);
    return result;
}

/**
 * @brief Classify a mesh using its signed, directly summed solid angles.
 * @param table Packed mesh binding.
 * @param point Query position.
 * @param bound Exclusive distance limit.
 * @param threshold Winding number above which the point is inside, defaulting to 0.5.
 * @return Closest point with sign zero on a miss.
 * @throws std::logic_error For invalid graph expressions.
 */
MeshPoint MeshQueryPointSignWindingNumber(
    Value                table,
    const Vector3&       point,
    Value                bound,
    std::optional<Value> threshold) {
    auto       result = Search(table, point, bound, false);
    const auto sign   = Local(Constant(0));
    If(result.hit_, [&] {
        const auto payload = Payload(table);
        const auto number  = Winding(table, point, FaceCount(table, payload), payload);
        sign.Set(
            Select((threshold ? *threshold : Constant(0.5f)) < number, Constant(-1), Constant(1)));
    });
    result.sign_ = Classification(point, sign);
    return result;
}

/**
 * @brief Classify a closed mesh with reproducible odd-intersection votes.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative exclusive upper distance.
 * @param samples Positive number of rays. Ties count as inside.
 * @param perturbation Nonnegative half-width of the random offset on each axis.
 * @return Closest sample with sign zero on a miss.
 * @throws std::logic_error For invalid operands or recording scope.
 * @throws std::invalid_argument For invalid ray sampling parameters.
 */
MeshPoint MeshQueryPointSignParity(
    Value          table,
    const Vector3& point,
    Value          bound,
    std::uint32_t  samples,
    float          perturbation) {
    if (!samples || !(perturbation >= 0 && perturbation <= std::numeric_limits<float>::max() / 2)) {
        throw std::invalid_argument(
            "Expected positive ray count and a finite perturbation interval");
    }
    auto       result = Search(table, point, bound, false);
    const auto sign   = Local(Constant(0));
    If(result.hit_, [&] {
        const auto votes = Local(UInt(0));
        const auto state = RandInit(UInt(42));
        const auto low = Constant(-perturbation), high = Constant(perturbation);
        ForRange(UInt(samples), [&](Value) {
            const auto sample = [&] { return Constant(1) + RandF(state, low, high); };
            Vector3    direction{sample(), sample(), sample()};
            /*
             * Small perturbations cannot generate a near-zero ray. For larger
             * intervals resample all three coordinates together as in Warp.
             */
            if (perturbation >= 0.9999f) {
                const auto x = Local(direction.x_), y = Local(direction.y_),
                           z = Local(direction.z_);
                While(
                    [&] {
                        const Vector3 ray{x.Get(), y.Get(), z.Get()};
                        return Dot(ray, ray) < Constant(1e-8f);
                    },
                    [&] {
                        x.Set(sample());
                        y.Set(sample());
                        z.Set(sample());
                    });
                direction = {x.Get(), y.Get(), z.Get()};
            }
            const auto count = MeshQueryRayCountIntersections(table, point, direction);
            votes.Set(votes.Get() + (count & UInt(1)));
        });
        sign.Set(Select(UInt((samples - 1) / 2) < votes.Get(), Constant(-1), Constant(1)));
    });
    result.sign_ = Classification(point, sign);
    return result;
}

/**
 * @brief Find the nearest point strictly inside the distance bound.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative maximum distance.
 * @return Unsigned point query result.
 * @throws std::logic_error For invalid operands or recording scope.
 */
MeshPoint MeshQueryPointNoSign(Value table, const Vector3& point, Value bound) {
    return Search(table, point, bound, false);
}

/**
 * @brief Find the furthest point strictly outside the distance bound.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative minimum distance.
 * @return Unsigned point query result.
 * @throws std::logic_error For invalid operands or recording scope.
 */
MeshPoint MeshQueryFurthestPointNoSign(Value table, const Vector3& point, Value bound) {
    return Search(table, point, bound, true);
}

/**
 * @brief Interpolate an embedded triangle using Warp vertex weights.
 * @param table Word table bound to a triangle hierarchy.
 * @param face Original triangle index.
 * @param u First vertex weight.
 * @param v Second vertex weight.
 * @return Interpolated position or zero for an invalid face.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Vector3 MeshEvalPosition(Value table, Value face, Value u, Value v) {
    const auto [a, b, c] = TriangleAt(table, face);
    return InterpolateFace(a, b, c, u, v);
}

/**
 * @brief Evaluate a winding-oriented unit normal.
 * @param table Word table bound to a triangle hierarchy.
 * @param face Original triangle index.
 * @return Unit normal or zero for an invalid or degenerate face.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Vector3 MeshEvalFaceNormal(Value table, Value face) {
    const auto [a, b, c] = TriangleAt(table, face);
    return Normalize(Cross(b - a, c - a));
}

/**
 * @brief Visit triangles touching or intersecting a closed sphere.
 * @param table Word table bound to a triangle hierarchy.
 * @param center Sphere center.
 * @param radius Search radius clamped to zero.
 * @param visit Builder receiving each intersected face ID.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void MeshQuerySphere(
    Value                             table,
    const Vector3&                    center,
    Value                             radius,
    const std::function<void(Value)>& visit) {
    /*
     * Follow the sphere-box broad phase with a closest point test. Retain
     * degenerate faces and tangencies, including point contacts at radius zero.
     */
    const auto r       = Max(radius, Constant(0));
    const auto squared = r * r;
    const auto payload = Payload(table);
    const auto count   = FaceCount(table, payload);
    BvhQuerySphere(table, center, r, [&](Value id) {
        If(id < count, [&] {
            const auto [a, b, c] = Face(table, payload, id);
            If(TriangleDistanceSquared(center, a, b, c) <= squared, [&] { visit(id); });
        });
    });
}

/**
 * @brief Recover the source vertex index for a triangle corner.
 * @param table Hierarchy bound to a packed table or DeviceBvh.
 * @param corner Flat face corner, equal to three times face ID plus local vertex.
 * @return Original vertex ID, implicit corner ID for triangle soup or UINT32_MAX for an invalid
 * corner.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value MeshGetIndex(Value table, Value corner) {
    const auto payload = Payload(table);
    const auto faces   = FaceCount(table, payload);
    const auto indexed = FaceCount(table, payload, Detail::kIndexedFaceWords);
    const auto indices = payload + faces * UInt(Detail::kFaceWords);
    const auto id      = Select(UInt(0) < indexed, ReadWord(table, indices + corner), corner);
    return Select(corner < faces * UInt(3), id, UInt(UINT32_MAX));
}

/**
 * @brief Read the position associated with a face corner.
 * @param table Hierarchy bound to a packed table or DeviceBvh.
 * @param corner Flat face corner, equal to three times face ID plus local vertex.
 * @return Position or zero for an invalid corner.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 MeshGetPoint(Value table, Value corner) {
    const auto payload = Payload(table);
    const auto count   = FaceCount(table, payload);
    return Point(
        table, Select(corner < count * UInt(3), payload + corner * UInt(3), WordCount(table)));
}

/**
 * @brief Read the velocity associated with a face corner.
 * @param table Hierarchy bound to a packed table or DeviceBvh.
 * @param corner Flat face corner, equal to three times face ID plus local vertex.
 * @return Velocity or zero for missing attributes or an invalid corner.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 MeshGetVelocity(Value table, Value corner) {
    const auto mesh = MeshGet(table);
    return mesh.Velocity(mesh.Index(corner));
}

/**
 * @brief Interpolate the three corner velocities in Warp barycentric order.
 * @param table Hierarchy bound to a packed table or DeviceBvh.
 * @param face Original triangle ID.
 * @param u First corner weight.
 * @param v Second corner weight.
 * @return Velocity or zero for missing attributes or an invalid face.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 MeshEvalVelocity(Value table, Value face, Value u, Value v) {
    /*
     * Resolve all three vertex IDs using the same checked attribute block.
     * Guard the full velocity range before forming a per-vertex address.
     */
    const auto mesh       = MeshGet(table);
    const auto size       = WordCount(table);
    const auto corners    = Payload(table) + mesh.face_count_ * UInt(Detail::kFaceWords);
    const auto points     = corners + mesh.face_count_ * UInt(3) + UInt(1);
    const auto words      = Select(points < size, size - points, UInt(0));
    const auto velocities = points + mesh.point_count_ * UInt(3);
    const auto stored = Select(mesh.point_count_ <= words / UInt(6), mesh.point_count_, UInt(0));
    const auto valid  = face < mesh.face_count_;
    const auto count  = Select(valid, stored, UInt(0));
    const auto vertex = [&](std::uint32_t offset) {
        const auto id =
            ReadWord(table, Select(valid, corners + face * UInt(3) + UInt(offset), size));
        return Point(table, Select(id < count, velocities + id * UInt(3), size));
    };
    return InterpolateFace(vertex(0), vertex(1), vertex(2), u, v);
}

/**
 * @brief Borrow the embedded hierarchy without copying mesh storage.
 * @param mesh Packed mesh table or scene built on the device.
 * @return The same binding, usable by stackless BVH queries.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value MeshGetBvh(Value mesh) {
    const auto kind = Detail::Recording::Current().Resolve(mesh).op_;
    if (kind != Op::TABLE && kind != Op::ATOMIC_BUFFER) {
        throw std::logic_error("Expected mesh word storage");
    }
    return mesh;
}

namespace {

using Vertices = std::array<Vector3, 3>;
using Triple   = std::array<Value, 3>;

/**
 * @brief Measure each vertex against an unnormalized plane with Warp's near-zero cutoff.
 * @param vertices Triangle to classify.
 * @param normal Opposite plane normal.
 * @param origin Point on that plane.
 * @return Signed plane coordinates.
 * @throws std::logic_error For invalid graph expressions.
 */
Triple PlaneDistances(const Vertices& vertices, const Vector3& normal, const Vector3& origin) {
    /*
     * Warp compares against the double literal 1e-6 even for float planes.
     * The nearest binary32 value is slightly smaller and must be included.
     */
    const bool wide   = Detail::IsFloat64(normal.x_);
    const auto zero   = wide ? Float64(0) : Constant(0);
    const auto offset = Dot(normal, origin);
    Triple     distances{};
    for (unsigned i = 0; i < 3; ++i) {
        const auto distance = Dot(normal, vertices[i]) - offset;
        const auto close    = wide ? Abs(distance) < 1.e-6 : Abs(distance) <= 1.e-6f;
        distances[i]        = Select(close, zero, distance);
    }
    return distances;
}

/**
 * @brief Test projected edge crossings and strict containment on a common plane.
 * @param left First triangle.
 * @param right Second triangle.
 * @param normal First triangle normal used to choose the omitted axis.
 * @return Unsigned contact bit.
 * @throws std::logic_error For invalid graph expressions.
 */
Value ProjectedContact(const Vertices& left, const Vertices& right, const Vector3& normal) {
    const auto x = Abs(normal.x_), y = Abs(normal.y_), z = Abs(normal.z_);
    const auto dropX   = Max(y, z) < x;
    const auto dropY   = Select(x <= y, y, Detail::IsFloat64(x) ? Float64(-1) : Constant(-1));
    const auto project = [&](const Vertices& vertices) {
        std::array<std::array<Value, 2>, 3> points{};
        for (unsigned i = 0; i < 3; ++i) {
            const auto& v = vertices[i];
            points[i]     = {
                Select(dropX, v.y_, v.x_), Select(dropX, v.z_, Select(z <= dropY, v.z_, v.y_))};
        }
        return points;
    };
    const auto a = project(left), b = project(right);
    /*
     * Keep the projected line equation in the same order as Warp. Moving
     * the origin into the products changes strict containment near a vertex.
     */
    const auto inside = [](const auto& edges, const auto& vertex) {
        Triple sides{};
        for (unsigned i = 0; i < 3; ++i) {
            const auto& p  = edges[i];
            const auto& q  = edges[(i + 1) % 3];
            const auto  nx = q[1] - p[1], ny = p[0] - q[0];
            const auto  offset = (0.0 - nx) * p[0] - ny * p[1];
            sides[i]           = nx * vertex[0] + ny * vertex[1] + offset;
        }
        return Select(0.0 < Min(sides[0] * sides[1], sides[0] * sides[2]), UInt(1), UInt(0));
    };
    auto hit = inside(a, b[0]) | inside(b, a[0]);
    /*
     * Compare the two unscaled intersection parameters to the same signed
     * determinant. Parallel edges have no crossing, including when collinear.
     */
    for (unsigned i = 0; i < 3; ++i) {
        const auto dx = a[(i + 1) % 3][0] - a[i][0], dy = a[(i + 1) % 3][1] - a[i][1];
        for (unsigned j = 0; j < 3; ++j) {
            const auto bx = b[j][0] - b[(j + 1) % 3][0], by = b[j][1] - b[(j + 1) % 3][1];
            const auto cx = a[i][0] - b[j][0], cy = a[i][1] - b[j][1];
            const auto det = dy * bx - dx * by;
            const auto u = by * cx - bx * cy, v = dx * cy - dy * cx;
            const auto lower = Min(u, v), upper = Max(u, v);
            const auto positive =
                Select(0.0 <= lower, Select(upper <= det, UInt(1), UInt(0)), UInt(0));
            const auto negative =
                Select(upper <= 0.0, Select(det <= lower, UInt(1), UInt(0)), UInt(0));
            hit = hit | Select(0.0 < det, positive, Select(det < 0.0, negative, UInt(0)));
        }
    }
    return hit;
}

/**
 * @brief Clip the two crossing edges and retain a common denominator.
 * @param d Signed vertex distances to the cutting plane.
 * @param v Vertex projections along the line of intersection.
 * @return Base coordinate, two numerators and two denominators.
 * @throws std::logic_error For invalid graph expressions.
 */
std::array<Value, 5> CutEdges(const Triple& d, const Triple& v) {
    /*
     * Select the vertex opposite the two endpoints of equal sign.
     * With an on-plane endpoint, use a nonzero distance as the base.
     */
    const auto lone = Select(
        0.0f < d[0] * d[1],
        UInt(2),
        Select(
            0.0f < d[0] * d[2],
            UInt(1),
            Select(
                0.0f < Max(d[1] * d[2], Abs(d[0])),
                UInt(0),
                Select(0.0f < Abs(d[1]), UInt(1), UInt(2)))));
    const auto order = [&](const Triple& values) {
        return Triple{
            Select(lone < UInt(1), values[0], Select(lone < UInt(2), values[1], values[2])),
            Select(lone < UInt(1), values[1], values[0]),
            Select(lone < UInt(2), values[2], values[1])};
    };
    const auto h = order(d), p = order(v);
    return {p[0], (p[1] - p[0]) * h[0], (p[2] - p[0]) * h[0], h[0] - h[1], h[0] - h[2]};
}

}  // namespace

/**
 * @brief Test two FP32 or two FP64 triangles for overlap, including coplanar contact.
 * @param a First vertex of the first triangle.
 * @param b Second vertex of the first triangle.
 * @param c Third vertex of the first triangle.
 * @param p First vertex of the second triangle.
 * @param q Second vertex of the second triangle.
 * @param r Third vertex of the second triangle.
 * @return Unsigned one on intersection and zero on separation.
 * @throws std::logic_error For invalid graph operations.
 */
Value IntersectTriTri(
    const Vector3& a,
    const Vector3& b,
    const Vector3& c,
    const Vector3& p,
    const Vector3& q,
    const Vector3& r) {
    const Vertices left{a, b, c}, right{p, q, r};
    const auto     n = Cross(b - a, c - a), m = Cross(q - p, r - p);
    const auto     l = PlaneDistances(left, m, p), h = PlaneDistances(right, n, a);
    const auto     separation = [](const Triple& d) { return Min(d[0] * d[1], d[0] * d[2]); };
    const auto     result     = Local(UInt(0));
    If(Max(separation(l), separation(h)) <= 0.0f, [&] {
        const auto magnitude = [](const Triple& d) {
            return Max(Abs(d[0]), Max(Abs(d[1]), Abs(d[2])));
        };
        const auto extent = Min(magnitude(l), magnitude(h));
        If(extent <= 0.0f, [&] { result.Set(ProjectedContact(left, right, n)); });
        If(0.0f < extent, [&] {
            /*
             * Both intervals lie on the intersection of the supporting planes.
             * Scale by their common denominator to avoid divisions at contact.
             */
            const auto axis = Cross(n, m);
            const auto x = Abs(axis.x_), y = Abs(axis.y_), z = Abs(axis.z_);
            const auto component = [&](const Vector3& v) {
                return Select(Max(x, y) < z, v.z_, Select(x < y, v.y_, v.x_));
            };
            const auto u  = CutEdges(l, {component(a), component(b), component(c)});
            const auto v  = CutEdges(h, {component(p), component(q), component(r)});
            const auto du = u[3] * u[4], dv = v[3] * v[4], scale = du * dv;
            const auto u0    = u[0] * scale + u[1] * u[4] * dv;
            const auto u1    = u[0] * scale + u[2] * u[3] * dv;
            const auto v0    = v[0] * scale + v[1] * du * v[4];
            const auto v1    = v[0] * scale + v[2] * du * v[3];
            const auto begin = Max(Min(u0, u1), Min(v0, v1));
            const auto end   = Min(Max(u0, u1), Max(v0, v1));
            result.Set(Select(begin <= end, UInt(1), UInt(0)));
        });
    });
    return result.Get();
}

}  // namespace XOS::Parallix
