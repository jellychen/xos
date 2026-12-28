/**
 * @file shaped.cc
 * @brief Compare matrix, vector and spatial operations and their seeded derivatives to Warp CPU.
 */

#include "shaped.h"

#include "comparison.h"
#include "float16.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/vector.h>
#include <parallix/core/nodes/warp-arguments.h>

#include <array>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace XOS::Parallix {
namespace {

/**
 * @brief Fixed rows per typed program.
 */
constexpr unsigned kLanes = 37;

/**
 * @brief Describe each operand and result by its rank, using p for a predicate.
 */
struct Operation {
    /**
     * @brief Warp name and rank sequence for overload selection.
     */
    std::string_view name_, inputs_;

    /**
     * @brief Result rank determining the number of cotangent components.
     */
    char result_;
};

/**
 * @brief Operations in reference file order, with only the last two restricted to small orders.
 */
constexpr Operation kMatrices[]{
    {        "add",  "mm", 'm'},
    {        "sub",  "mm", 'm'},
    {        "neg",   "m", 'm'},
    {        "pos",   "m", 'm'},
    {     "cw_mul",  "mm", 'm'},
    {     "cw_div",  "mm", 'm'},
    {       "ddot",  "mm", 's'},
    {      "trace",   "m", 's'},
    {  "transpose",   "m", 'm'},
    {   "get_diag",   "m", 'v'},
    {        "mul",  "sm", 'm'},
    {        "mul",  "ms", 'm'},
    {        "div",  "ms", 'm'},
    {        "div",  "sm", 'm'},
    {        "mul",  "mv", 'v'},
    {        "mul",  "vm", 'v'},
    {        "mul",  "mm", 'm'},
    {       "lerp", "mms", 'm'},
    {   "isfinite",   "m", 'p'},
    {      "isinf",   "m", 'p'},
    {      "isnan",   "m", 'p'},
    {"determinant",   "m", 's'},
    {    "inverse",   "m", 'm'}
};

/**
 * @brief Typed vector programs including two three-dimensional operations.
 */
constexpr Operation kVectors[]{
    {      "abs",   "v", 'v'},
    {      "add",  "vv", 'v'},
    {   "cw_div",  "vv", 'v'},
    {   "cw_mul",  "vv", 'v'},
    {     "diag",   "v", 'm'},
    {      "div",  "sv", 'v'},
    {      "div",  "vs", 'v'},
    {      "dot",  "vv", 's'},
    {   "length",   "v", 's'},
    {"length_sq",   "v", 's'},
    {     "lerp", "vvs", 'v'},
    {      "max",   "v", 's'},
    {      "max",  "vv", 'v'},
    {      "min",   "v", 's'},
    {      "min",  "vv", 'v'},
    {      "mul",  "sv", 'v'},
    {      "mul",  "vs", 'v'},
    {      "neg",   "v", 'v'},
    {"normalize",   "v", 'v'},
    {    "outer",  "vv", 'm'},
    {      "pos",   "v", 'v'},
    {      "sub",  "vv", 'v'},
    {    "cross",  "vv", 'v'},
    {     "skew",   "v", 'm'}
};

/**
 * @brief Twist, wrench and frame operations in angular-first order.
 */
constexpr Operation kSpatial[]{
    {    "spatial_vector",     "vv", 'x'},
    {    "spatial_vector", "ssssss", 'x'},
    {       "spatial_top",      "x", 'v'},
    {    "spatial_bottom",      "x", 'v'},
    {       "spatial_dot",     "xx", 's'},
    {     "spatial_cross",     "xx", 'x'},
    {"spatial_cross_dual",     "xx", 'x'},
    {   "spatial_adjoint",     "mm", 'h'},
    { "velocity_at_point",     "xv", 'v'},
    {   "transform_twist",     "tx", 'x'},
    {  "transform_wrench",     "tx", 'x'}
};

/**
 * @brief Additional forward-only cases for binary64 with predicate, index and vector outputs.
 */
constexpr Operation kDoubleExtra[]{
    {"isfinite",  "v", 'p'},
    {   "isinf",  "v", 'p'},
    {   "isnan",  "v", 'p'},
    {  "argmin",  "v", 'p'},
    {  "argmax",  "v", 'p'},
    {     "mod", "vv", 'v'},
    {    "sign",  "v", 'v'}
};

/**
 * @brief Identify operations with no input adjoints in the Warp fixture.
 * @param op Typed operation descriptor.
 * @return True for classification, index, sign and vector remainder.
 */
bool ForwardOnly(const Operation& op) {
    return op.result_ == 'p' || op.name_ == "mod" || op.name_ == "sign";
}

/**
 * @brief Count the components in one operand or result.
 * @param rank Scalar, predicate, vector or matrix.
 * @param size Number of rows of the square matrix.
 * @return Number of words needed to store one lane.
 */
unsigned Count(char rank, unsigned size) {
    /*
     * Generic shapes also exercise 5-vectors, non-square matrices and
     * 5x5 diagonals outside the common concrete registrations.
     */
    switch (rank) {
    case 'f': return 5;
    case 'u': return 2;
    case 'r':
    case 'c': return 6;
    case 'd': return 4;
    case 'g': return 25;
    default:  break;
    }
    if (rank == 'q' || rank == 'a') {
        return rank == 'q' ? 4 : 16;
    }
    if (rank == 'x' || rank == 'h' || rank == 't') {
        return rank == 'x' ? 6 : rank == 'h' ? 36 : 7;
    }
    return rank == 'm' ? size * size : rank == 'v' ? size : 1;
}

/**
 * @brief Record the forward and reverse expressions for a single overload.
 * @param op Operation in the fixed test table.
 * @param size Matrix order or vector width.
 * @param bits Element precision in bits, including raw binary64 pairs.
 * @param lanes Number of independent inputs to dispatch.
 * @param inputs Total input words per lane, including the seed.
 * @param columns Total output words per lane.
 * @return Kernel producing every component of the result and input adjoints.
 * @throws std::logic_error For a shape mismatch or an invalid derivative.
 */
Kernel Program(
    const Operation& op,
    unsigned         size,
    unsigned         bits,
    unsigned         lanes,
    unsigned         inputs,
    unsigned         columns) {
    return Kernel([&] {
        const bool half = bits == 16, wide = bits == 64;
        /*
         * Preserve raw signed zeros and subnormals throughout loading.
         */
        const auto table  = inputs ? Table("inputs") : Value{};
        const auto output = AtomicBuffer("result", lanes * columns);
        const auto base = Tid() * UInt(inputs), out = Tid() * UInt(columns);
        unsigned   position = 0, column = 0;
        const auto load = [&](char rank) {
            std::vector<Value> values;
            for (unsigned i = 0; i < Count(rank, size); ++i) {
                const auto word = ReadWord(table, base + UInt(position++));
                if (wide) {
                    const auto high = ReadWord(table, base + UInt(position++));
                    values.push_back(AsFloat64(word, high));
                } else {
                    values.push_back(half ? AsFloat16(word) : AsFloat(word));
                }
            }
            /*
             * Keep rectangular matrix layout distinct from a spatial
             * vector, despite their identical scalar component counts.
             */
            switch (rank) {
            case 'u':
            case 'f': return Vec(values);
            case 'r': return Mat(2, 3, values);
            case 'c': return Mat(3, 2, values);
            case 'd': return Mat(2, 2, values);
            case 'g': return Mat(5, 5, values);
            default:  break;
            }
            if (rank == 'q') {
                return Quat(values[0], values[1], values[2], values[3]);
            }
            if (rank == 'a') {
                return Mat(4, 4, values);
            }
            if (rank == 't') {
                return Pose(
                    Vec(std::span(values).first(3)),
                    Quat(values[3], values[4], values[5], values[6]));
            }
            if (rank == 'h') {
                return Mat(6, 6, values);
            }
            return rank == 'm'                  ? Mat(size, size, values)
                   : rank == 'v' || rank == 'x' ? Vec(values)
                                                : values.front();
        };
        const auto emit = [&](char rank, Value value) {
            const auto values =
                rank == 's' || rank == 'p' ? std::vector<Value>{value} : Components(value);
            if (values.size() != Count(rank, size)) {
                throw std::logic_error("Incorrect shaped component count");
            }
            for (auto x : values) {
                if (wide) {
                    for (auto word : Bits64(x)) {
                        (void)AtomicExchange(output, out + UInt(column++), word);
                    }
                } else {
                    (void)AtomicExchange(
                        output, out + UInt(column++), half ? Bits16(x) : AsUInt(x));
                }
            }
        };

        /*
         * Each registered call gets distinct operands and a nonuniform
         * upstream derivative. Classification only has a forward result.
         */
        std::vector<Value> args;
        for (auto rank : op.inputs_) {
            args.push_back(load(rank));
        }
        /*
         * Shape arguments are compile-time data, never differentiation
         * targets. Preserve every scalar as a separate input to the VJP.
         */
        const auto result = [&] {
            /*
             * The three-component norm cases exercise the direct Vector3
             * entry points alongside the named five-component calls.
             */
            if (op.inputs_ == "vs" &&
                (op.name_ == "norm_huber" || op.name_ == "norm_pseudo_huber" ||
                 op.name_ == "smooth_normalize")) {
                const Vector3 v{args[0][0], args[0][1], args[0][2]};
                if (op.name_ == "norm_huber") {
                    return NormHuber(v, args[1]);
                }
                if (op.name_ == "norm_pseudo_huber") {
                    return NormPseudoHuber(v, args[1]);
                }
                const auto normalized = SmoothNormalize(v, args[1]);
                return Vec({normalized.x_, normalized.y_, normalized.z_});
            }
            if (op.name_ == "identity") {
                return Exercised::Apply(op.name_, std::array{UInt(5)});
            }
            if (op.name_ == "matrix" && op.result_ == 'r') {
                auto shaped = args;
                shaped.insert(shaped.begin(), Warp::Dimensions({2, 3}));
                return Exercised::Apply(op.name_, shaped);
            }
            return Exercised::Apply(op.name_, args);
        }();
        if (op.inputs_ == "q" && op.result_ == 'p') {
            (void)AtomicExchange(output, out + UInt(column++), Select(result, UInt(1), UInt(0)));
        } else if (wide && op.result_ == 'p') {
            const bool index = op.name_ == "argmin" || op.name_ == "argmax";
            emit('p', index ? Float64(result) : Select(result, Float64(1), Float64(0)));
        } else if (op.result_ == 'p') {
            emit(
                'p',
                half ? Select(result, Float16(1), Float16(0))
                     : Select(result, Constant(1), Constant(0)));
        } else if (!inputs || ForwardOnly(op)) {
            emit(op.result_, result);
        } else {
            const auto seed   = load(op.result_);
            const auto slopes = args.empty() ? std::vector<Value>{} : Gradients(result, args, seed);
            emit(op.result_, result);
            for (std::size_t i = 0; i < slopes.size(); ++i) {
                emit(op.inputs_[i], slopes[i]);
            }
        }
        if (position != inputs || column != columns) {
            throw std::logic_error("Incorrect shaped fixture width");
        }
    });
}

}  // namespace

/**
 * @brief Build one generic FP32 program including all weighted input gradients.
 * @param name Unqualified Warp operation name.
 * @param args Ordered operand kinds from the typed fixture.
 * @param result Declared result kind.
 * @param lanes Row count in the verified input range.
 * @param inputs Receives the total input width, including the cotangent.
 * @param forward Receives the number of primal output words.
 * @param outputs Receives the total output width, including all gradients.
 * @return Recorded program suitable for any general device.
 * @throws std::logic_error For an invalid type, arity, count or operation.
 */
Kernel AggregateProgram(
    std::string_view name,
    std::string_view args,
    char             result,
    unsigned         lanes,
    unsigned&        inputs,
    unsigned&        forward,
    unsigned&        outputs) {
    if (lanes < 20 || lanes > 65536 || args.size() > 7) {
        throw std::invalid_argument("Invalid aggregate dimensions");
    }

    /*
     * Constructor constants have no data operands. Other programs
     * receive a seed matching the shape and precision of their output.
     */
    const Operation operation{name, args, result};
    forward = Count(result, 3);
    inputs  = args.empty() || ForwardOnly(operation) ? 0 : forward;
    outputs = forward;
    for (const auto kind : args) {
        inputs += Count(kind, 3);
        if (!ForwardOnly(operation)) {
            outputs += Count(kind, 3);
        }
    }
    return Program(operation, 3, 32, lanes, inputs, outputs);
}

/**
 * @brief Build fixed and random probes from the same typed operations.
 * @param lanes Independent rows of input for each kernel.
 * @param visit Consumer of the graph, label, input width, forward width and total output width.
 * @throws std::logic_error For an invalid graph or operation.
 */
void VisitShaped(
    unsigned                                                                           lanes,
    const std::function<void(Kernel, std::string_view, unsigned, unsigned, unsigned)>& visit) {
    if (lanes == 0 || lanes > 16384) {
        throw std::invalid_argument("Invalid number of shaped test cases");
    }
    const auto record =
        [&](const Operation& op, unsigned size, unsigned bits, const std::string& prefix) {
            unsigned count = 0;
            for (auto rank : op.inputs_) {
                count += Count(rank, size);
            }
            const auto words = bits == 64 ? 2u : 1u;
            count *= words;
            const auto width   = words * Count(op.result_, size);
            const auto inputs  = ForwardOnly(op) ? count : count + width;
            const auto columns = ForwardOnly(op) ? width : width + count;
            const auto label   = prefix + "." + std::string(op.name_) + "." +
                                 (op.inputs_.empty() ? "zero" : std::string(op.inputs_));
            visit(Program(op, size, bits, lanes, inputs, columns), label, inputs, width, columns);
        };

    for (bool half : {true, false}) {
        for (auto size : {2u, 3u, 4u, 6u}) {
            for (const auto& op : kMatrices) {
                if (size == 6 && (op.name_ == "inverse" || op.name_ == "determinant")) {
                    continue;
                }
                record(
                    op,
                    size,
                    half ? 16 : 32,
                    (half ? "halfmat." : "floatmat.") + std::to_string(size));
            }
        }
    }
    for (bool half : {true, false}) {
        const std::string precision = half ? "float16" : "float32";
        for (auto size : {2u, 3u, 4u, 6u}) {
            for (const auto& op : kVectors) {
                if (size != 3 && (op.name_ == "cross" || op.name_ == "skew")) {
                    continue;
                }
                record(
                    op,
                    size,
                    half ? 16 : 32,
                    "vectorgrad." + precision + "." + std::to_string(size));
            }
        }
        for (const auto& op : kSpatial) {
            if (!half || op.name_.starts_with("spatial_")) {
                record(op, 3, half ? 16 : 32, "spatial." + precision);
            }
        }
    }
    record({"spatial_vector", "", 'x'}, 3, 32, "spatial.float32");
    for (auto size : {2u, 3u, 4u, 6u}) {
        for (const auto& op : kMatrices) {
            if (size != 6 || (op.name_ != "inverse" && op.name_ != "determinant")) {
                record(op, size, 64, "doublemat." + std::to_string(size));
            }
        }
    }
    for (auto size : {2u, 3u, 4u, 6u}) {
        const auto prefix = "vectorgrad.float64." + std::to_string(size);
        for (const auto& op : kVectors) {
            if (size == 3 || (op.name_ != "cross" && op.name_ != "skew")) {
                record(op, size, 64, prefix);
            }
        }
        for (const auto& op : kDoubleExtra) {
            record(op, size, 64, prefix);
        }
    }
    for (const auto& op : kSpatial) {
        if (op.name_.starts_with("spatial_")) {
            record(op, 3, 64, "spatial.float64");
        }
    }
}

/**
 * @brief Exercise the same quaternion and pose expressions at all three precisions.
 * @param lanes Independent threads per expression, from 20 to 65536.
 * @param visit Consumer of graph, precision, operation, input kinds, output kind and word counts.
 * @throws std::logic_error For an invalid lane count, shape or operation.
 */
void VisitRigidPrecision(
    unsigned        lanes,
    const std::function<void(
        Kernel,
        unsigned,
        std::string_view,
        std::string_view,
        char,
        unsigned,
        unsigned,
        unsigned)>& visit) {
    if (lanes < 20 || lanes > 65536) {
        throw std::invalid_argument("Invalid rigid precision sample count");
    }

    /*
     * q and t retain rigid semantics. a denotes a homogeneous 4x4 matrix,
     * m is a 3x3 basis, and predicates have one unsigned output word.
     */
    constexpr Operation kRigid[]{
        {                      "add",  "qq", 'q'},
        {                      "sub",  "qq", 'q'},
        {                      "neg",   "q", 'q'},
        {                      "pos",   "q", 'q'},
        {                      "mul",  "qq", 'q'},
        {                      "mul",  "qs", 'q'},
        {                      "mul",  "sq", 'q'},
        {                      "div",  "qs", 'q'},
        {                      "div",  "sq", 'q'},
        {                     "lerp", "qqs", 'q'},
        {                      "dot",  "qq", 's'},
        {                "length_sq",   "q", 's'},
        {                   "length",   "q", 's'},
        {                "normalize",   "q", 'q'},
        {             "quat_inverse",   "q", 'q'},
        {              "quat_rotate",  "qv", 'v'},
        {          "quat_rotate_inv",  "qv", 'v'},
        {           "quat_to_matrix",   "q", 'm'},
        {                 "isfinite",   "q", 'p'},
        {                    "isinf",   "q", 'p'},
        {                    "isnan",   "q", 'p'},
        {                      "add",  "tt", 't'},
        {                      "sub",  "tt", 't'},
        {                      "mul",  "tt", 't'},
        {                      "mul",  "ts", 't'},
        {                      "mul",  "st", 't'},
        {                     "lerp", "tts", 't'},
        {       "transform_multiply",  "tt", 't'},
        {        "transform_inverse",   "t", 't'},
        {          "transform_point",  "tv", 'v'},
        {         "transform_vector",  "tv", 'v'},
        {"transform_get_translation",   "t", 'v'},
        {   "transform_get_rotation",   "t", 'q'},
        {"transform_set_translation",  "tv", 't'},
        {   "transform_set_rotation",  "tq", 't'},
        {          "transform_point",  "av", 'v'},
        {         "transform_vector",  "av", 'v'},
        {               "div_approx",  "ss", 's'},
        {               "div_approx",  "vs", 'v'},
        {               "div_approx",  "sv", 'v'},
        {               "div_approx",  "ms", 'm'},
        {               "div_approx",  "sm", 'm'},
        {               "div_approx",  "qs", 'q'},
        {               "div_approx",  "sq", 'q'},
        {         "quat_from_matrix",   "m", 'q'},
        {         "quat_from_matrix",   "a", 'q'},
        {    "transform_from_matrix",   "a", 't'},
        {      "transform_to_matrix",   "t", 'a'},
        {        "transform_compose", "vqv", 'a'},
    };
    for (auto bits : {16u, 32u, 64u}) {
        const auto size = bits == 64 ? 2u : 1u;
        for (const auto& op : kRigid) {
            /*
             * The Warp registry exposes the three Python transform helpers
             * at f32. Native matrix conversion has all three precisions.
             */
            if (bits != 32 &&
                (op.name_ == "transform_from_matrix" || op.name_ == "transform_to_matrix" ||
                 op.name_ == "transform_compose")) {
                continue;
            }
            unsigned inputs = 0;
            for (const auto kind : op.inputs_) {
                inputs += Count(kind, 3) * size;
            }
            const auto values  = ForwardOnly(op) ? 1u : Count(op.result_, 3) * size;
            const auto columns = ForwardOnly(op) ? values : values + inputs;
            if (!ForwardOnly(op)) {
                inputs += values;
            }
            visit(
                Program(op, 3, bits, lanes, inputs, columns),
                bits,
                op.name_,
                op.inputs_,
                op.result_,
                inputs,
                values,
                columns);
        }
    }
}

/**
 * @brief Build shaped overloads for source and binary verification.
 * @return Kernels in the exact order of the Warp reference file.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> ShapedProbes() {
    std::vector<Kernel> graphs;
    VisitShaped(kLanes, [&](Kernel graph, std::string_view, unsigned, unsigned, unsigned) {
        graphs.push_back(std::move(graph));
    });
    return graphs;
}

/**
 * @brief Verify shaped outputs and all input adjoints on the selected adapter.
 * @param computer Selected device.
 * @throws std::runtime_error For a malformed fixture or differing result.
 */
void TestShaped(const Computer& computer) {
    std::ifstream matrices("benchmark/parallix/matrix-half-reference.txt");
    std::ifstream shaped("benchmark/parallix/shaped-reference.txt");
    VisitShaped(
        kLanes,
        [&](const Kernel&    graph,
            std::string_view label,
            unsigned         inputs,
            unsigned,
            unsigned columns) {
            auto& input = label.starts_with("halfmat.") ? matrices : shaped;
            ComparePacked(computer, input, graph, label, inputs, columns);
        });
    for (auto* stream : {&matrices, &shaped}) {
        if ((*stream >> std::ws).peek() != std::char_traits<char>::eof()) {
            throw std::runtime_error("Unexpected data after shaped samples");
        }
    }
}

}  // namespace XOS::Parallix
