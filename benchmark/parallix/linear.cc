/**
 * @file linear.cc
 * @brief Compare shaped f32 nodes and seeded gradients with Warp 1.20.1 CPU fixtures.
 */

#include "linear.h"
#include "particle.h"
#include "combo.h"
#include "rigid.h"
#include "atomic.h"
#include "integer.h"
#include "float16.h"
#include "comparison.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/warp-arguments.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {
/**
 * @brief Number of independent examples for each shape in linear-reference.py.
 */
constexpr unsigned kLanes = 9;

/**
 * @brief Describe a static test shape and its row layout in the reference file.
 */
struct Probe {
    /**
     * @brief Stable trace label shared with the registration audit.
     */
    std::string_view label_;

    /**
     * @brief Vector length or matrix row count.
     */
    unsigned rows_;

    /**
     * @brief Matrix column count or zero for a vector.
     */
    unsigned columns_;

    /**
     * @brief Total row width including inputs, forward components and gradients.
     */
    unsigned width_;
};

/**
 * @brief Use concrete widths as well as generic vectors and rectangular matrices.
 */
constexpr Probe kProbes[] = {
    { "linear.vec2", 2, 0,  45},
    { "linear.vec3", 3, 0,  83},
    { "linear.vec4", 4, 0,  77},
    { "linear.vec5", 5, 0,  93},
    { "linear.vec6", 6, 0, 109},
    {"linear.mat13", 1, 3,  20},
    {"linear.mat23", 2, 3,  36},
    {"linear.mat32", 3, 2,  41},
    {"linear.mat22", 2, 2,  47},
    {"linear.mat33", 3, 3,  95},
    {"linear.mat44", 4, 4, 161}
};

/**
 * @brief Call a named overload with a short, non-owning argument list.
 * @param name Warp function.
 * @param args Operands in declaration order.
 * @return Recorded scalar or aggregate.
 * @throws std::logic_error For a rejected overload.
 */
Value Call(std::string_view name, std::initializer_list<Value> args) {
    return Exercised::Apply(name, args);
}

/**
 * @brief Append a shaped result in row-major order.
 * @param out Destination result list.
 * @param value Borrowed aggregate.
 * @throws std::logic_error For an invalid result handle.
 */
void Append(std::vector<Value>& out, Value value) {
    const auto elements = Components(value);
    out.insert(out.end(), elements.begin(), elements.end());
}

/**
 * @brief Form a weighted loss and an independent seeded normalization VJP.
 * @param values Adjacent vectors of equal width, first a then b.
 * @param width Positive length of each vector.
 * @return Forward values, normalization VJP and both gradients of the weighted loss.
 * @throws std::logic_error For a shape or derivative error.
 */
std::vector<Value> VectorResults(std::span<const Value> values, unsigned width) {
    /*
     * Build one vector through the named adapter and the other directly
     * from a span. The loss shares both handles with the forward probes.
     */
    const auto         a   = Exercised::Apply("vector", values.first(width));
    const auto         b   = Vec(values.last(width));
    const auto         dot = Call("dot", {a, b});
    const auto         low = Call("min", {a}), high = Call("max", {a});
    std::vector<Value> out{
        dot,
        Call("length_sq", {a}),
        Call("length", {a}),
        low,
        high,
        Float(Call("argmin", {a})),
        Float(Call("argmax", {a})),
        Call("norm_l1", {a}),
        Call("norm_l2", {a}),
        Call("norm_huber", {a}),
        Call("norm_pseudo_huber", {a, Constant(2)}),
        Float(Call("len", {a})),
        a[Tid() % UInt(width)]};

    /*
     * Binary extrema use right ties while unary extrema use first ties.
     * Verify both with independent gradients for a and b.
     */
    const auto unit     = Call("normalize", {a});
    const auto absolute = Call("abs", {a});
    const auto lower = Call("min", {a, b}), upper = Call("max", {a, b});
    for (auto result :
         {unit,
          Call("smooth_normalize", {a, Constant(2)}),
          absolute,
          lower,
          upper,
          Call("cw_mul", {a, b}),
          Call("cw_div", {a, b}),
          Call("lerp", {a, b, Constant(0.25f)}),
          Call("sign", {a}),
          a + b,
          a - b}) {
        Append(out, result);
    }
    std::vector<Value> whereSlopes;
    if (width == 3) {
        /*
         * Warp where uses true first. Distinguish zero, one and larger
         * unsigned conditions, and seed the two calls with different signs.
         */
        const auto chosen  = Call("where", {Tid() % UInt(2) < UInt(1), a, b});
        const auto scalar  = Call("where", {Tid(), a[0], b[0]});
        const auto weights = Vec({Constant(1), Constant(-2), Constant(3)});
        whereSlopes        = Gradients(Dot(chosen, weights) - scalar, std::array{a, b});
        Append(out, Call("cross", {a, b}));
        Append(out, Call("skew", {a}));
        Append(out, chosen);
        out.push_back(scalar);
    }
    Append(out, Grad(unit, a, b));
    const auto loss =
        dot + 2.0f * low - high + Dot(absolute + lower - 2.0f * upper, Vec(width, Constant(1)));
    const auto slopes = Gradients(loss, std::array{a, b});
    Append(out, slopes[0]);
    Append(out, slopes[1]);
    for (auto slope : whereSlopes) {
        Append(out, slope);
    }
    return out;
}

/**
 * @brief Build a non-symmetric cotangent to expose accidental transposes.
 * @param order Number of rows and columns.
 * @return Row-major weights shared with the Warp Tape fixture.
 * @throws std::logic_error For an invalid shape.
 */
Value Weights(unsigned order) {
    std::vector<Value> values;
    for (unsigned i = 0; i < order * order; ++i) {
        values.push_back(Constant(float(i % 5) - 2.0f));
    }
    return Mat(order, order, values);
}

/**
 * @brief Record contractions and factor derivatives for a single static shape.
 * @param values Row-major f32 matrix.
 * @param rows Positive matrix height.
 * @param columns Positive matrix width.
 * @return Forward components and VJPs in reference order.
 * @throws std::logic_error For a shape or derivative error.
 */
std::vector<Value> MatrixResults(std::span<const Value> values, unsigned rows, unsigned columns) {
    /*
     * Construct an explicitly shaped matrix and address both axes with
     * lane-dependent coordinates. Test both matrix-vector orientations.
     */
    std::vector<Value> args{Warp::Dimensions({int(rows), int(columns)})};
    args.insert(args.end(), values.begin(), values.end());
    const auto         m    = Exercised::Apply("matrix", args);
    const auto         mt   = Call("transpose", {m});
    const auto         gram = Call("mul", {m, mt});
    std::vector<Value> out{
        Call("ddot", {m, m}),
        Float(Call("len", {m})),
        At(m, {Tid() % UInt(rows), (Tid() + UInt(1)) % UInt(columns)})};
    for (auto result : {mt, Call("outer", {mt[0], m[0]}), gram, m * m[0], mt[0] * m}) {
        Append(out, result);
    }

    /*
     * Row and column dimensions may differ. Only square probes exercise
     * determinant and inverse, with a separate seed for each contraction.
     */
    const auto weights = Weights(rows);
    const auto slope   = Grad(gram, m, weights);
    if (rows == columns) {
        const auto det      = Call("determinant", {m});
        const auto diagonal = Call("get_diag", {m});
        const auto inv      = Call("inverse", {m});
        out.push_back(Call("trace", {m}));
        out.push_back(det);
        Append(out, diagonal);
        Append(out, Call("diag", {diagonal}));
        Append(out, inv);
        Append(out, slope);
        Append(out, Grad(det, m));
        Append(out, Grad(inv, m, weights));
    } else {
        Append(out, slope);
    }
    return out;
}

/**
 * @brief Verify aliases, scope isolation, checked indexing and conflicting ranks.
 * @throws std::runtime_error If an invalid graph is accepted.
 */
void CheckInvalid() {
    /*
     * A legal store keeps each graph independently valid even if an
     * invalid operation accidentally stops raising a recording error.
     */
    const auto reject = [](const auto& test) {
        try {
            (void)Kernel([&] {
                const auto x = Constant(1);
                Buffer("out").Store(Tid(), x);
                test(x);
            });
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Invalid linear operation accepted");
    };
    reject([](Value) { (void)Vec({}); });
    reject([](Value x) { (void)Vec({UInt(1), x}); });
    reject([](Value) { (void)Vec({UInt(1), Integer(IntegerType::I32, 1)}); });
    reject([](Value) { (void)Vec({Integer(IntegerType::I8, 1), Integer(IntegerType::I16, 1)}); });

    /*
     * A homogeneous 1x1 integer matrix retains its column after bitwise negation.
     * Mixed integer types and integer/float rows must still be rejected.
     */
    (void)Kernel([] {
        const auto unit = Mat({{UInt(1)}});
        Buffer("out").Store(Tid(), Float(Extent(~unit, 1)));
    });
    reject([](Value x) {
        (void)Mat({
            {UInt(1), x}
        });
    });
    reject([](Value) {
        (void)Mat({
            {UInt(1), Integer(IntegerType::I32, 1)}
        });
    });
    reject([](Value) {
        (void)Mat({
            {Integer(IntegerType::U8, 1), UInt(2)}
        });
    });
    reject([](Value) { (void)(Vec(2, UInt(1)) * Integer(IntegerType::I32, 1)); });
    reject([](Value) { (void)(Vec(2, UInt(1)) << UInt(1)); });
    reject([](Value x) { (void)(~Vec(3, x)); });
    reject([](Value x) { (void)(Vec(3, x) & Vec(3, x)); });
    reject([](Value x) { (void)Dot(Vec(3, x), Vec(3, UInt(1))); });
    /*
     * Integer targets accept snapshots but still require the exact output
     * sign, width and rank on every seed, even when the derivative is zero.
     */
    reject([](Value x) { (void)Grad(x, Vec(3, UInt(1)), UInt(2)); });
    reject([](Value x) { (void)Grad(UInt(1), x, x); });
    reject([](Value x) { (void)Grad(UInt(1), x, Integer(IntegerType::I32, 1)); });
    reject(
        [](Value x) { (void)Grad(Integer(IntegerType::I8, 1), x, Integer(IntegerType::I16, 2)); });
    reject([](Value x) { (void)Grad(Vec(3, UInt(1)), x, Vec(2, UInt(1))); });
    reject([](Value x) { (void)Grad(Vec(3, UInt(1)), x, Vec(3, Integer(IntegerType::U64, 2))); });
    reject([](Value x) { (void)Grad(Vec(3, UInt(1)), x); });
    reject([](Value x) { (void)Grad(x, Local(UInt(1))); });
    reject([](Value x) { (void)Grad(x, Local(Integer(IntegerType::I64, 1))); });
    reject([](Value x) { (void)Grad(Local(Integer(IntegerType::I64, 1)), x); });
    reject([](Value x) { (void)Grad(x, UInt(1) < UInt(2)); });
    reject([](Value) { (void)Gradients(UInt(1), std::span<const Value>{}, UInt(1)); });
    reject([](Value x) {
        (void)Mat({
            {x, x},
            {x}
        });
    });
    reject([](Value x) { (void)Vec(65537, x); });
    /*
     * Flat storage alone must never confer quaternion or pose semantics.
     * This also guards gradient seeds and componentwise selection.
     */
    reject([](Value x) { (void)Quat(Vec(4, x), x); });
    reject([](Value x) { (void)Pose(Vec(3, x), Vec(4, x)); });
    reject([](Value x) { (void)Rotate(Vec(4, x), Vec(3, x)); });
    reject([](Value x) { (void)(Quat(x, x, x, x) + Vec(4, x)); });
    reject([](Value x) { (void)(Quat(x, x, x, x) * Vec(4, x)); });
    reject([](Value x) { (void)Select(x < 0.0f, Quat(x, x, x, x), Vec(4, x)); });
    reject([](Value x) { (void)Grad(Quat(x, x, x, x), x, Vec(4, x)); });
    reject([](Value x) { (void)Call("transform_inverse", {Vec(7, x)}); });
    reject([](Value x) { (void)(Call("transform_identity", {}) / x); });
    reject([](Value) { (void)Identity(SIZE_MAX); });
    reject([](Value) { (void)Call("identity", {Tid()}); });
    reject([](Value x) { (void)Call("matrix", {Warp::Dimensions({2, 3}), x, x}); });
    reject([](Value x) { (void)Call("matrix_from_cols", {Vec(2, x), Vec(3, x)}); });
    reject([](Value x) { (void)Vec(2, x)[2]; });
    reject([](Value x) { (void)Vec(2, x)[x]; });
    reject([](Value x) { (void)At(Vec(2, x), {UInt(0), UInt(1)}); });
    reject([](Value x) { (void)Dot(Vec(2, x), Vec(3, x)); });
    reject([](Value x) { (void)(Vec(2, x) * Vec(2, x)); });
    reject([](Value x) { (void)(Identity(3) * Vec(2, x)); });
    reject([](Value x) { (void)CwMul(Vec(2, x), Mat({{x}, {x}})); });
    reject([](Value x) { (void)Cross(Vec(2, x), Vec(2, x)); });
    reject([](Value x) {
        (void)Inverse(Mat({
            {x, x}
        }));
    });
    reject([](Value) { (void)Determinant(Identity(5)); });
    reject([](Value x) { (void)Grad(Vec(1, x), x); });
    reject([](Value x) { (void)Grad(x, x, Vec(1, x)); });
    reject([](Value x) {
        (void)Grad(
            Mat({
                {x, x}
        }),
            x,
            Mat({{x}, {x}}));
    });
    reject([](Value x) { (void)Gradients(x, {}); });
    reject([](Value x) {
        Value escaped{};
        If(Tid() < UInt(1), [&] { escaped = Vec({x, x}); });
        (void)Components(escaped);
    });
    Value stale{};
    (void)Kernel([&] {
        stale = Identity(2);
        Buffer("out").Store(Tid(), stale[0][0]);
    });
    reject([&](Value) { (void)Transpose(stale); });
}

/**
 * @brief Exercise shape metadata, aliasing and checked indexing outside Warp fixtures.
 * @return A kernel with one independent scalar result per test lane.
 * @throws std::logic_error For a rejected expression or incorrect flattened result shape.
 */
Kernel Composition() {
    return Kernel([] {
        /*
         * A repeated output must accumulate both seeds. A repeated input
         * must return that accumulated derivative in both requested slots.
         */
        const auto x      = Input("x")[Tid()];
        const auto y      = x * x;
        const auto pair   = Vec({y, y});
        const auto seed   = Vec({Constant(2), Constant(3)});
        const auto slopes = Gradients(pair, std::array{x, x, Constant(7)}, seed);
        const auto a      = Vec({x, Constant(2)});
        const auto b      = Vec({-x, Constant(4)});
        const auto m      = Call("matrix_from_rows", {a, b});
        const auto mt     = Call("matrix_from_cols", {a, b});
        const auto id     = Call("identity", {UInt(5)});
        const auto copy   = Call("where", {UInt(1), m, mt});
        const auto flat   = Exercised::ApplyComponents("transpose", std::array{copy});
        if (flat.size() != 4) {
            throw std::logic_error("Invalid component count");
        }
        const auto shape = Float(Rank(a) + Rank(m) + Size(m) + Extent(mt, 1));
        const auto fill  = Call("vector", {Warp::Dimensions({2}), Constant(3)});
        const auto total = slopes[0] + slopes[1] + slopes[2] + shape + id[4][4] + flat[1] +
                           mt[0][1] + At(m, {Tid() + UInt(2), UInt(0)}) + a[UInt(2)] + fill[1];

        /*
         * Seed only one component from each joint reverse rule. The first
         * result of normalize leaves a later sibling outside the active
         * prefix. The inverse entry is exactly -x for this matrix.
         */
        const auto zero = Constant(0), one = Constant(1);
        const auto unit       = Normalize(Vec({zero, x}));
        const auto inv        = Inverse(Mat({
            {  x,  one},
            {one, zero}
        }));
        const auto projection = Grad(unit[0], zero) * Abs(x);
        const auto derivative = Grad(inv[1][1], x);
        Buffer("out").Store(Tid(), total + derivative + projection);
    });
}

/**
 * @brief Check all ordered pairs of twelve raw float encodings against Warp and its Tape.
 * @param computer General executor under test.
 * @throws std::runtime_error For malformed references or unexpected forward or gradient bits.
 */
void TestExtrema(const Computer& computer) {
    /*
     * Read integer words directly to preserve quiet NaN payloads and signed zeros.
     * Each row contains two operands and six outputs.
     */
    std::ifstream                                 input("benchmark/parallix/extrema-reference.txt");
    std::array<std::array<std::uint32_t, 8>, 144> rows{};
    std::array<float, 144>                        a{}, b{};
    for (std::size_t i = 0; i < rows.size(); ++i) {
        for (auto& word : rows[i]) {
            if (!(input >> word)) {
                throw std::runtime_error("Missing Warp extrema sample");
            }
        }
        a[i] = std::bit_cast<float>(rows[i][0]);
        b[i] = std::bit_cast<float>(rows[i][1]);
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected extra Warp extrema data");
    }

    /*
     * Preserve both inputs until the whole callback has run. The forward
     * and two reverse sweeps share one launch and independent seeds.
     */
    const auto results = computer.MapHost(a, b, [](Value left, Value right) {
        const auto       low = Call("min", {left, right}), high = Call("max", {left, right});
        const std::array targets{left, right};
        const auto       first = Gradients(low, targets), second = Gradients(high, targets);
        return std::array{low, high, first[0], first[1], second[0], second[1]};
    });
    for (std::size_t column = 0; column < results.size(); ++column) {
        for (std::size_t lane = 0; lane < rows.size(); ++lane) {
            const auto bits = std::bit_cast<std::uint32_t>(results[column].at(lane));
            ObserveWord("scalar.extrema", bits);
            if (bits != rows[lane][column + 2]) {
                throw std::runtime_error(
                    "Warp extrema mismatch at lane " + std::to_string(lane) + " column " +
                    std::to_string(column));
            }
        }
    }
}
}

/**
 * @brief Record the vector, matrix and composition probes for device code validation.
 * @param lanes Number of lanes per shape, at most 65536.
 * @return The same kernels dispatched by the numerical tests, in reference order.
 * @throws std::logic_error For a rejected graph.
 */
std::vector<Kernel> LinearProbes(unsigned lanes) {
    if (!lanes || lanes > 65536) {
        throw std::invalid_argument("Linear sample count outside recording limits");
    }
    std::vector<Kernel> graphs;
    for (const auto& probe : kProbes) {
        graphs.push_back(Kernel([&] {
            /*
             * One input view and one packed result buffer keep the binding
             * count independent of vector width and number of outputs.
             */
            const auto         rows = probe.rows_, columns = probe.columns_;
            const auto         stride = columns ? rows * columns : 2 * rows;
            const auto         count  = probe.width_ - stride;
            const auto         input  = Input("input");
            const auto         words  = AtomicBuffer("out", lanes * count);
            std::vector<Value> values;
            for (unsigned i = 0; i < stride; ++i) {
                values.push_back(input[Tid() * UInt(stride) + UInt(i)]);
            }
            const auto results =
                columns ? MatrixResults(values, rows, columns) : VectorResults(values, rows);
            if (results.size() != count) {
                throw std::logic_error("Incorrect linear result count");
            }
            for (unsigned i = 0; i < count; ++i) {
                (void)AtomicExchange(words, Tid() * UInt(count) + UInt(i), AsUInt(results[i]));
            }
        }));
    }
    graphs.push_back(Composition());
    return graphs;
}

/**
 * @brief Compare each forward or gradient column with Warp and emit every raw word.
 * @param computer Device on which to run all probes.
 * @throws std::runtime_error For invalid references, mismatches or accepted invalid inputs.
 */
void TestLinear(const Computer& computer) {
    TestExtrema(computer);
    CheckInvalid();
    const auto    graphs = LinearProbes();
    std::ifstream input("benchmark/parallix/linear-reference.txt");
    unsigned      graph = 0;
    for (const auto& probe : kProbes) {
        /*
         * Each row starts with scalar input values, then forward results,
         * then one or more independently seeded Tape products.
         */
        const auto         stride = probe.rows_ * (probe.columns_ ? probe.columns_ : 2);
        const auto         count  = probe.width_ - stride;
        std::vector<float> data, expected;
        for (unsigned lane = 0; lane < kLanes; ++lane) {
            for (unsigned j = 0; j < probe.width_; ++j) {
                float value;
                if (!(input >> value) || !std::isfinite(value)) {
                    throw std::runtime_error("Invalid linear reference row");
                }
                (j < stride ? data : expected).push_back(value);
            }
        }
        std::vector<std::uint32_t> words(expected.size(), UINT32_MAX);
        const std::array           outputs{std::span<std::uint32_t>(words)};
        const std::array           views{View(data)};
        computer.Run(graphs.at(graph++), Dispatch{kLanes, {}, {}, {}, {}, outputs, views});

        /*
         * Record column-first for signature-level auditing. Compare against
         * Warp CPU by raw word, including signs of zero and all gradient bits.
         */
        for (unsigned col = 0; col < count; ++col) {
            for (unsigned lane = 0; lane < kLanes; ++lane) {
                const auto i     = lane * count + col;
                const auto value = std::bit_cast<float>(words[i]);
                Observe(probe.label_, value);
                if (words[i] != std::bit_cast<std::uint32_t>(expected[i])) {
                    throw std::runtime_error(
                        std::string(probe.label_) + " column " + std::to_string(col) + " lane " +
                        std::to_string(lane) + " got " + std::to_string(value) + " expected " +
                        std::to_string(expected[i]));
                }
            }
        }
    }
    std::string extra;
    if (input >> extra) {
        throw std::runtime_error("Unexpected extra linear reference data");
    }

    /*
     * Two shared input slopes each contribute 10*x. The two projections
     * subtract 2*x, metadata and broadcast terms add 13. The inverse
     * contributes -1 and the normalized projection adds 1 away from zero.
     */
    std::array<float, kLanes> data{}, out{};
    for (unsigned i = 0; i < kLanes; ++i) {
        data[i] = float(i) - 4.0f;
    }
    computer.Run(graphs.back(), {View(data), View(out)});
    for (unsigned i = 0; i < kLanes; ++i) {
        Observe("linear.composition", out[i]);
        if (out[i] != 18.0f * data[i] + (data[i] == 0 ? 12.0f : 13.0f)) {
            throw std::runtime_error("Incorrect composed linear result");
        }
    }
}

/**
 * @brief Compare every stress lane against Warp CPU without a numerical tolerance.
 * @param computer Selected general-purpose device.
 * @param input Little-endian fixture rewound for this adapter.
 * @param reference Verified CPU trace for random program replay.
 * @return Number of differing raw result words, including signed zeros.
 * @throws std::runtime_error For missing, malformed or truncated input.
 */
std::size_t TestWarpStress(
    const Computer&             computer,
    std::istream&               input,
    std::vector<std::uint32_t>& reference) {
    /*
     * Validate the envelope and every block size before allocating or
     * dispatching. Never credit a file with missing or excess results.
     */
    const auto read = [&](void* target, std::size_t bytes) {
        if (!input.read(static_cast<char*>(target), static_cast<std::streamsize>(bytes))) {
            throw std::runtime_error("Missing or truncated Warp stress data");
        }
    };
    const auto word = [&] {
        std::uint32_t result{};
        read(&result, sizeof(result));
        return result;
    };
    std::array<char, 8> magic{};
    read(magic.data(), magic.size());
    const auto             seed = word(), lanes = word(), blocks = word();
    const std::string_view format(magic.data(), magic.size());
    if (std::endian::native == std::endian::little && format == "WP1201P1") {
        return TestParticleStress(computer, input, seed, lanes, blocks);
    }
    if (std::endian::native == std::endian::little &&
        (format == "WP1201C1" || format == "WP1201D1")) {
        if (blocks != (format == "WP1201D1" ? 64u : 16u)) {
            throw std::runtime_error("Invalid program header");
        }
        return TestComboStress(computer, input, seed, lanes, blocks, reference);
    }
    if (std::endian::native == std::endian::little && format == "WP1201H1") {
        return TestFloat16Stress(computer, input, seed, lanes, blocks, reference);
    }
    if (std::endian::native == std::endian::little && format == "WP1201T1") {
        return TestAtomicStress(computer, input, seed, lanes, blocks, reference);
    }
    if (std::endian::native == std::endian::little && format == "WP1201I1") {
        return TestIntegerStress(computer, input, seed, lanes, blocks, reference);
    }
    if (std::endian::native == std::endian::little && format == "WP1201R1") {
        return TestRigidStress(computer, input, seed, lanes, blocks);
    }
    const auto distribution = format == "WP1201F1"   ? "uniform"
                              : format == "WP1201A1" ? "adversarial"
                                                     : "grid";
    if (std::endian::native != std::endian::little ||
        (format != "WP1201L1" && format != "WP1201F1" && format != "WP1201A1") || lanes <= kLanes ||
        lanes > 65536 || blocks != std::size(kProbes)) {
        throw std::runtime_error("Unexpected Warp stress header or lane count");
    }

    /*
     * Each shape uses a single dispatch and readback even for large
     * batches. Compare host bit patterns directly, including -0 and NaNs.
     */
    const auto  graphs  = LinearProbes(lanes);
    std::size_t samples = 0, differences = 0;
    for (unsigned group = 0; group < blocks; ++group) {
        const auto& probe = kProbes[group];
        if (word() != probe.width_) {
            throw std::runtime_error("Warp stress shape mismatch");
        }
        const auto                 stride = probe.rows_ * (probe.columns_ ? probe.columns_ : 2);
        const auto                 count  = probe.width_ - stride;
        std::vector<std::uint32_t> rows(lanes * probe.width_);
        read(rows.data(), rows.size() * sizeof(std::uint32_t));
        std::vector<float> data(lanes * stride);
        for (unsigned i = 0; i < lanes; ++i) {
            for (unsigned j = 0; j < stride; ++j) {
                data[i * stride + j] = std::bit_cast<float>(rows[i * probe.width_ + j]);
            }
        }
        std::vector<std::uint32_t> words(lanes * count, UINT32_MAX);
        const std::array           outputs{std::span<std::uint32_t>(words)};
        const std::array           views{View(data)};
        computer.Run(graphs.at(group), Dispatch{lanes, {}, {}, {}, {}, outputs, views});

        /*
         * Report a bounded number of examples, but count every mismatch.
         * The seed, shape, lane and column locate a reproducible Warp call.
         */
        std::size_t failed = 0;
        for (unsigned i = 0; i < lanes; ++i) {
            for (unsigned j = 0; j < count; ++j) {
                const auto actual   = words[i * count + j];
                const auto expected = rows[i * probe.width_ + stride + j];
                if (actual != expected && ++failed <= 4) {
                    std::cerr << probe.label_ << " seed " << seed << " lane " << i << " column "
                              << j << " Warp 0x" << std::hex << expected << " device 0x" << actual
                              << std::dec << '\n';
                }
            }
        }
        if (failed) {
            std::cerr << probe.label_ << " mismatched words " << failed << '\n';
        }
        samples += words.size();
        differences += failed;
    }
    if (input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected extra Warp stress data");
    }
    const auto& device = computer.Target();
    std::cout << "PARALLIX_WARP_STRESS," << Name(device.backend_) << ',' << device.index_ << ','
              << seed << ',' << lanes << ',' << samples << ',' << differences << ',' << distribution
              << '\n';
    return differences;
}

}  // namespace XOS::Parallix
