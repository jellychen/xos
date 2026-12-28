/**
 * @file main.cc
 * @brief Verify graph ownership, scalar execution, ordered writes and device code generation.
 */

#include "algebra.h"
#include "comparison.h"
#include "geometry.h"
#include "grid.h"
#include "device-bvh.h"
#include "tiled-queries.h"
#include "volume.h"
#include "arrays.h"
#include "textures.h"
#include "diagnostics.h"
#include "decompose.h"
#include "linear.h"
#include "combo.h"
#include "rigid.h"
#include "atomic.h"
#include "fabric.h"
#include "integer.h"
#include "vector-integer.h"
#include "integer-adjoint.h"
#include "float16.h"
#include "float64.h"
#include "shaped.h"
#include "tile-view.h"
#include "tile-write.h"
#include "tile-stack.h"
#include "tile-factor.h"
#include "tile-fft.h"
#include "random-extra.h"
#include "tiles.h"
#include "views.h"

#include <parallix/parallix.h>
#include <parallix/core/hash-grid.h>
#include <parallix/core/launch.h>
#include <parallix/core/program-cache.h>
#include <parallix/core/tape.h>
#include <parallix/core/task-graph.h>
#include <parallix/core/transfer-plan.h>
#include <parallix/core/nodes/dense.h>
#if defined(PARALLIX_HAS_CORE_ML)
#include <parallix/backend/core-ml/plan.h>
#endif
#include <parallix/core/nodes/scalar.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/bvh.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/fabric.h>
#include <parallix/core/nodes/query.h>
#include <parallix/core/nodes/spatial.h>
#include <parallix/core/nodes/tile-stack.h>
#include <parallix/core/nodes/tile-write.h>
#include <parallix/core/nodes/random.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/vector.h>
#include <parallix/core/nodes/tile.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/backend/cpu/execute.h>
#if defined(PARALLIX_HAS_CPP_JIT_LLVM)
#include <parallix/backend/cpu-jit-llvm/source.h>
#endif
#include <parallix/backend/opencl/source.h>
#include <parallix/backend/level-zero/source.h>
#if defined(PARALLIX_HAS_LEVEL_ZERO)
#include <parallix/backend/level-zero/compile.h>
#endif
#include <parallix/backend/hip/source.h>
#include <parallix/backend/cuda/source.h>
#include <parallix/backend/directx-12/hlsl.h>
#include <parallix/backend/metal/msl.h>
#include <parallix/backend/vulkan/spirv.h>
#include <parallix/backend/webgpu/wgsl.h>

#if defined(PARALLIX_HAS_HIP)
#include <parallix/backend/hip/compile.h>
#endif
#if defined(PARALLIX_HAS_DIRECTX_12)
#include <parallix/backend/directx-12/execute.h>
#endif
#if defined(PARALLIX_HAS_CUDA)
#include <parallix/backend/cuda/nvrtc.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <stdexcept>

namespace {

using namespace XOS::Parallix;

/**
 * @brief Keep invariant checks active in release builds.
 * @param condition Required property.
 * @param message Failure context.
 * @throws std::runtime_error On an unexpected result.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Check an intentionally malformed builder or binding.
 * @param action Synchronous operation expected to fail.
 * @throws std::runtime_error When the action is accepted.
 */
void Reject(const std::function<void()>& action) {
    try {
        action();
    } catch (const std::logic_error&) {
        return;
    }
    throw std::runtime_error("Missing validation");
}

/**
 * @brief Compare dense predictions against an independent integer reference.
 * @param computer Explicit general or tensor executor.
 * @param specialized Use a large model for placement tests and a separate result stream.
 * @throws std::runtime_error If output, parameter changes or rejection semantics disagree.
 */
void TestDense(const Computer& computer, bool specialized) {
    const unsigned     inputs  = specialized ? 256 : 5;
    const unsigned     outputs = specialized ? 256 : 3;
    const unsigned     rows    = specialized ? 32 : 17;
    std::vector<float> x(rows * inputs), weights(outputs * inputs), bias(outputs),
        y(rows * outputs, -99);
    for (unsigned i = 0; i < x.size(); ++i) {
        x[i] = static_cast<int>((i + i / inputs) % 7) - 3;
    }
    for (unsigned i = 0; i < weights.size(); ++i) {
        weights[i] = static_cast<int>((i + i / inputs) % 5) - 2;
    }
    for (unsigned i = 0; i < outputs; ++i) {
        bias[i] = static_cast<int>(i % 3) - 1;
    }
    const std::array views{View(x), View(weights), View(bias), View(y)};
    const Dispatch   args{rows * outputs, {}, {}, {}, {}, {}, views};
    const auto       graph = Dense(inputs, outputs, true);
    Reject([&] { (void)Dense(0, 2); });
    Reject([&] { (void)Dense(UINT32_MAX, 2); });
    Reject([&] { computer.Run(graph, {View(x), View(weights), View(y), View(bias)}); });
    Require(std::ranges::all_of(y, [](float v) { return v == -99; }), "Invalid dense write");

    /*
     * A tiny layer often prefers CPU. Inspect the actual plan instead
     * of assuming a fixed threshold on another OS or accelerator.
     */
#if defined(PARALLIX_HAS_CORE_ML)
    if (computer.Target().backend_ == Backend::CORE_ML) {
        std::vector<float> a(128, 1), w(128 * 128, 1), b(128, -2), result(128, -99);
        const std::array   smallViews{View(a), View(w), View(b), View(result)};
        const Dispatch     small{128, {}, {}, {}, {}, {}, smallViews};
        const auto         tiny      = Dense(128, 128, true);
        const auto         placement = CoreMl::Inspect(tiny, small);
        if (placement.PrefersNeuralEngine()) {
            computer.Run(tiny, small);
            Require(
                std::ranges::all_of(result, [](float v) { return v == 126; }),
                "Small Core ML prediction");
        } else {
            Reject([&] { computer.Run(tiny, small); });
            Require(
                std::ranges::all_of(result, [](float v) { return v == -99; }),
                "CPU-preferred plan wrote output");
        }
        Require(
            !CoreMl::Plan{2, 2, 1}.PrefersNeuralEngine() &&
                !CoreMl::Plan{2, 1, 2}.PrefersNeuralEngine() &&
                !CoreMl::Plan{}.PrefersNeuralEngine(),
            "Incomplete Core ML plan accepted");
        const auto plan = CoreMl::Inspect(graph, args);
        std::cout << "Core ML preferred layers tiny=" << placement.preferred_ << '/'
                  << placement.layers_ << " dense=" << plan.preferred_ << '/' << plan.layers_
                  << '\n';
        Require(plan.PrefersNeuralEngine(), "No Neural Engine preference for dense case");
    }
#endif

    /*
     * Reuse the same addresses after changing both inputs and embedded
     * parameters. Integers keep every intermediate exactly representable.
     */
    const bool logTensor = specialized && std::getenv("PARALLIX_BITS");
    for (unsigned pass = 0; pass < 3; ++pass) {
        if (pass == 1) {
            x[0] += 1;
        } else if (pass == 2) {
            weights[0] += 3;
            bias[0] = 18;
        }
        const auto program = !specialized && pass == 2 ? Dense(inputs, outputs) : graph;
        computer.Run(program, args);
        for (unsigned i = 0; i < y.size(); ++i) {
            const auto neuron = i % outputs;
            int        value  = static_cast<int>(bias[neuron]);
            for (unsigned j = 0; j < inputs; ++j) {
                value += static_cast<int>(x[(i / outputs) * inputs + j]) *
                         static_cast<int>(weights[neuron * inputs + j]);
            }
            const auto expected =
                static_cast<float>(program.DenseShape()->relu_ ? std::max(value, 0) : value);
            if (!specialized) {
                Observe("dense", y[i]);
            } else if (logTensor) {
                std::cout << "PARALLIX_TENSOR_WORD," << std::bit_cast<std::uint32_t>(y[i]) << '\n';
            }
            Require(
                std::bit_cast<unsigned>(y[i]) == std::bit_cast<unsigned>(expected),
                "Dense prediction differs from exact reference");
        }
    }
    if (specialized) {
        Reject([&] { (void)computer.MapHost(x, [](auto v) { return v + 1.0f; }); });
        Reject([&] { computer.Run(graph, {View(x).Flip(0), View(weights), View(bias), View(y)}); });
        std::cout << "PARALLIX_TENSOR," << Name(computer.Target().backend_) << ','
                  << computer.Target().index_ << ',' << y.size() * 3 << '\n';
    }
}

/**
 * @brief Exercise every available tensor adapter without crediting a full kernel trace.
 * @param backend Requested tensor-only API.
 * @throws std::runtime_error For missing devices or inconsistent results.
 */
void TestTensorDevices(Backend backend) {
    const auto devices = Devices(backend);
    Require(IsTensorBackend(backend), "Unclassified tensor runtime");
    Require(!devices.empty(), "Requested tensor backend has no devices");
    Reject([&] { (void)Computer(backend, 999999u); });

    /*
     * Requiring an NPU must fail on CPU-only OpenVINO installations.
     * Preserve the plugin ID in the trace, including the physical ordinal.
     */
    const auto*            requested = std::getenv("PARALLIX_TEST_OPENVINO");
    const std::string_view filter    = backend == Backend::OPENVINO && requested ? requested : "1";
    bool                   selected  = false;
    for (const auto& device : devices) {
        const auto plugin = backend == Backend::OPENVINO
                                ? device.name_.substr(0, device.name_.find(' '))
                                : std::string(Name(backend));
        if (filter != "1" && plugin != filter && !plugin.starts_with(std::string(filter) + ".")) {
            continue;
        }
        selected = true;
        std::cout << Name(backend) << " [" << device.index_ << "] " << device.name_ << '\n';
        if (std::getenv("PARALLIX_BITS")) {
            std::cout << "PARALLIX_TENSOR_DEVICE," << Name(backend) << ',' << device.index_ << ','
                      << plugin << '\n';
        }
        TestDense(Computer(device), true);
    }
    Require(selected, "Requested tensor device is unavailable");
}

/**
 * @brief Define one finite input and expected f32 value for a named scalar expansion.
 */
struct Sample {
    /**
     * @brief Warp name without the module prefix.
     */
    std::string_view name_;

    /**
     * @brief First argument supplied from memory.
     */
    float input_;

    /**
     * @brief Independent host result for this argument.
     */
    float expected_;
};

/**
 * @brief Use two as the second argument, a quarter as the interpolation weight and
 * minus two as the lower clamp bound. Cover both rounding rules and signed fractions.
 */
const Sample kSamples[] = {
    {"tid", 0, 0},
    {"block_dim", 0, static_cast<float>(kGroupSize)},
    {"pos", -3.75f, -3.75f},
    {"value", -1.25f, -1.25f},
    {"div_approx", 3, 1.5f},
    {"floordiv", -3, -2},
    {"floordiv", 3, 1},
    {"unot", -1, 0},
    {"unot", 2, 1},
    {"cbrt", -27, -3},
    {"cbrt", 0, 0},
    {"copysign", -3.25f, 3.25f},
    {"isinf", std::numeric_limits<float>::infinity(), 1},
    {"isinf", std::numeric_limits<float>::quiet_NaN(), 0},
    {"isfinite", -std::numeric_limits<float>::infinity(), 0},
    {"isfinite", 5, 1},
    {"isnan", std::numeric_limits<float>::quiet_NaN(), 1},
    {"isnan", -1, 0},
    {"abs", -0.5f, 0.5f},
    {"add", 1, 3},
    {"sub", 1, -1},
    {"mul", 3, 6},
    {"div", 3, 1.5f},
    {"neg", 3, -3},
    {"sin", 0.5f, std::sin(0.5f)},
    {"cos", 0.5f, std::cos(0.5f)},
    {"sqrt", 4, 2},
    {"min", 3, 2},
    {"max", 1, 2},
    {"clamp", -3, -2},
    {"clamp", 3, 2},
    {"lerp", 6, 5},
    {"where", -1, 2},
    {"where", 1, 1},
    {"trunc", -1.25f, -1},
    {"floor", -1.25f, -2},
    {"ceil", -1.25f, -1},
    {"tan", 0.5f, std::tan(0.5f)},
    {"asin", 0.5f, std::asin(0.5f)},
    {"acos", 0.5f, std::acos(0.5f)},
    {"atan", 0.5f, std::atan(0.5f)},
    {"atan2", -1, std::atan2(-1.0f, 2.0f)},
    {"sinh", 0.5f, std::sinh(0.5f)},
    {"cosh", 0.5f, std::cosh(0.5f)},
    {"tanh", 0.5f, std::tanh(0.5f)},
    {"pow", 3, 9},
    {"exp", 0.5f, std::exp(0.5f)},
    {"log", 2, std::log(2.0f)},
    {"log2", 8, 3},
    {"log10", 100, 2},
    {"degrees", std::numbers::pi_v<float>, 180},
    {"radians", 180, std::numbers::pi_v<float>},
    {"frac", -1.25f, -0.25f},
    {"sign", 0, 1},
    {"sign", -2, -1},
    {"step", 0, 0},
    {"step", -1, 1},
    {"nonzero", 0, 0},
    {"nonzero", -1, 1},
    {"round", 0.49999997f, 0},
    {"round", 2.5f, 3},
    {"round", -2.5f, -3},
    {"rint", 2.5f, 2},
    {"rint", -3.5f, -4},
};

/**
 * @brief Bind the extra operands for one sample without depending on a specific backend.
 * @param name Unqualified operation selected by the test.
 * @param x Runtime input belonging to the current lane.
 * @return A scalar result or floating conversion of the logical index.
 * @throws std::logic_error For a missing expansion or unexpected signature.
 */
Value EvaluateSample(std::string_view name, Value x) {
    /*
     * Handle the index and the three distinct ternary signatures separately.
     */
    const auto* item = Warp::Find(name);
    if (!item || !item->expand_) {
        throw std::logic_error("Missing test operation " + std::string(name));
    }
    if (name == "unot") {
        return Select(Exercised::Apply(name, std::array{x < 0.0f}), Constant(1), Constant(0));
    }
    if (name == "tid" || name == "block_dim") {
        return Float(Exercised::Apply(name, {}));
    }
    if (name == "isfinite" || name == "isinf" || name == "isnan") {
        return Select(Exercised::Apply(name, std::array{x}), Constant(1), Constant(0));
    }
    if (item->arity_ == 1) {
        return Exercised::Apply(name, std::array{x});
    }
    const auto two = Constant(2);
    if (item->arity_ == 2) {
        return Exercised::Apply(name, std::array{x, two});
    }
    if (name == "clamp") {
        return Exercised::Apply(name, std::array{x, -two, two});
    }
    if (name == "lerp") {
        return Exercised::Apply(name, std::array{x, two, Constant(0.25f)});
    }
    return Exercised::Apply(name, std::array{x < 0.0f, two, x});
}

/**
 * @brief Retain the original explicit 64-lane scalar fixture alongside default launch tests.
 * @return A single-array graph that evaluates only the active lane's expression.
 */
Kernel ScalarCases() {
    return Kernel([] {
        /*
         * Lanes use runtime inputs to exercise real device math even when constants fold.
         */
        const auto data  = Buffer("samples");
        const auto i     = Tid();
        const auto index = Float(i);
        for (std::size_t j = 0; j < std::size(kSamples); ++j) {
            If(Abs(index - static_cast<float>(j)) < 0.5f,
               [&] { data.Store(i, EvaluateSample(kSamples[j].name_, data[i])); });
        }
    }, kGroupSize);
}

/**
 * @brief Compare every language reference entry to its declared expansion policy.
 * @throws std::runtime_error For missing, duplicate or misclassified names.
 */
void TestWarp() {
    /*
     * The first three columns in this snapshot contain unquoted identifiers.
     * Ignore the separate host API index, which can share the same names.
     */
    std::ifstream         index("components/parallix/warp-api.csv");
    std::string           line;
    std::set<std::string> names;
    while (std::getline(index, line)) {
        if (!line.starts_with("kernel,")) {
            continue;
        }
        const auto  split = line.find(',', 7);
        const auto  group = line.substr(7, split - 7);
        const auto  start = split + 6;
        const auto  name  = line.substr(start, line.find(',', start) - start);
        const auto* item  = Warp::Find(name);
        Require(item && item->group_ == group && names.insert(name).second, "Warp inventory");
    }
    Require(names.size() == 304 && names.size() == Warp::Builtins().size(), "Warp coverage count");

    /*
     * Require an executed numerical sample or an observed side effect for each entry.
     */
    std::set<std::string_view> tested{
        "len",         "smoothstep", "sample_cdf", "lower_bound", "hash_grid_point_id",
        "bit_and",     "bit_or",     "bit_xor",    "invert",      "lshift",
        "rshift",      "mod",        "bit_count",  "atomic_add",  "atomic_sub",
        "atomic_min",  "atomic_max", "atomic_and", "atomic_or",   "atomic_xor",
        "atomic_exch", "atomic_cas", "rand_init",  "randu",       "randf",
        "randn"};
    for (const auto& item : kSamples) {
        tested.insert(item.name_);
    }
    tested.insert(kSamplers.begin(), kSamplers.end());
    tested.insert(
        {"mesh_query_point",
         "mesh_query_point_no_sign",
         "mesh_query_furthest_point_no_sign",
         "mesh_query_point_sign_parity",
         "mesh_query_ray"});
    tested.insert(
        {"mesh_eval_face_normal",
         "mesh_eval_position",
         "mesh_query_ray_count_intersections",
         "mesh_query_ray_anyhit"});
    tested.insert(
        {"mesh_get_bvh",
         "mesh_get_index",
         "mesh_get_point",
         "mesh_get_velocity",
         "mesh_eval_velocity"});
    for (const auto& sample : AlgebraCases()) {
        tested.insert(sample.name_);
    }
    tested.insert({"hash_grid_query", "hash_grid_query_next"});
    (void)TiledQueryProbes(&tested);
    (void)VolumeProbes(&tested);
    (void)GeometryProbes(&tested);
    (void)ArrayProbes(&tested);
    (void)TextureProbes(&tested);
    (void)DiagnosticProbes(&tested);
    const auto breakpoint = BreakpointProbe(&tested);
    Require(
        Cuda::Generate(breakpoint).find("__brkpt();") != std::string::npos,
        "CUDA breakpoint omitted");
    Reject([&] { (void)Vulkan::Generate(breakpoint); });
    Reject([&] { (void)WebGpu::Generate(breakpoint); });
    Reject([&] { (void)Metal::Generate(breakpoint); });
    Reject([&] { (void)DirectX12::Generate(breakpoint); });
    (void)DecompositionProbes(&tested);
    (void)TileViewProbes(&tested);
    (void)TileWriteProbes(&tested);
    (void)TileStackProbes(&tested);
    (void)TileFactorProbes(&tested);
    (void)TileFftProbes(&tested);
    (void)RandomExtraProbes(&tested);
    (void)TileProbes(&tested);
    for (const auto& entry : Warp::Builtins()) {
        Require(
            tested.contains(entry.name_) == (entry.expand_ || entry.components_),
            "Missing numerical or observable effect case");
    }
    /*
     * Removed entries remain visible in the versioned index. Exercise
     * both public paths and keep this result separate from numerical cases.
     */
    constexpr std::string_view kRemoved =
        "wp.select() has been removed. Use wp.where(cond, value_if_true, value_if_false) instead.";
    std::size_t diagnostics = 0;
    for (const auto& entry : Warp::Builtins()) {
        if (entry.removed_.empty()) {
            continue;
        }
        Require(
            entry.name_ == "select" && entry.removed_ == kRemoved && !entry.expand_ &&
                !entry.components_,
            "Unexpected removed Warp operation");
        for (bool aggregate : {false, true}) {
            bool rejected = false;
            try {
                (void)Kernel([&] {
                    const std::array args{UInt(1), Constant(2), Constant(3)};
                    if (aggregate) {
                        (void)Exercised::ApplyComponents(entry.name_, args);
                    } else {
                        (void)Exercised::Apply(entry.name_, args);
                    }
                    Buffer("result").Store(Tid(), Constant(1));
                });
            } catch (const std::invalid_argument& error) {
                rejected = error.what() == kRemoved;
            }
            Require(rejected, "Wrong removed select diagnostic");
        }
        ++diagnostics;
    }
    Require(diagnostics == 1, "Missing removed operation check");
    std::cout << "Warp names with sampled overloads: " << tested.size() << "/" << names.size()
              << " (removed: " << diagnostics
              << ", remaining names: " << names.size() - tested.size() - diagnostics << ")\n";
    if (std::getenv("PARALLIX_COVERAGE")) {
        std::map<std::string_view, std::array<std::size_t, 4>> totals;
        for (const auto& item : Warp::Builtins()) {
            auto& counts = totals[item.group_];
            ++counts[item.expand_ ? 0 : item.components_ ? 1 : !item.removed_.empty() ? 2 : 3];
            if (!item.removed_.empty()) {
                std::cout << "Removed " << item.name_ << '\n';
            } else if (!item.expand_ && !item.components_) {
                std::cout << "Missing " << item.name_ << '\n';
            }
        }
        for (const auto& [group, counts] : totals) {
            std::cout << "Coverage " << group << " | " << counts[0] << " | " << counts[1] << " | "
                      << counts[2] << " | " << counts[3] << '\n';
        }
    }
    Reject([] { (void)Exercised::ApplyComponents("cross", {}); });
    Reject([] {
        (void)Kernel([] {
            (void)Exercised::ApplyComponents(
                "normalize", std::array{UInt(0), Constant(0), Constant(0)});
        });
    });
    Reject([] { (void)Exercised::Apply("bvh_query_next", {}); });
    Reject([] { (void)Exercised::Apply("mul", {}); });

    /*
     * Use a live recording with a visible store so unrelated validation
     * of an empty graph cannot hide a missing integer type or scope check.
     */
    (void)Kernel([] {
        const auto a = Integer(IntegerType::I16, 1), b = Integer(IntegerType::U16, 1);
        const auto large = Integer(IntegerType::I64, 1);
        const auto local = Local(large);
        Buffer("output").Store(Tid(), Float(a));
        Reject([&] { (void)(a + b); });
        Reject([&] { (void)(a + large); });
        Reject([&] { (void)(a + UInt(1)); });
        Reject([&] { (void)(a * Constant(1)); });
        Reject([&] { (void)HighWord(a); });
        Reject([&] { (void)LowWord(local); });
        Reject([&] { (void)Select(a < a, a, b); });
        Reject([&] { (void)Select(a, large, large); });
        Reject([&] { (void)Select(a, UInt(0), UInt(1)); });
        Reject([&] { (void)Integer(IntegerType::I32, UInt(1), UInt(0)); });
        Reject([&] { (void)Integer(IntegerType::U64, UInt(0), Constant(0)); });
        Reject([&] { (void)Integer(static_cast<IntegerType>(99), 1); });
        Reject([&] { local.Set(a); });
        Reject([&] { (void)large.Get(); });
        Reject([&] { (void)Sqrt(large); });
        Value escaped{};
        If(a < a, [&] { escaped = Integer(IntegerType::I64, UInt(1), UInt(2)); });
        Reject([&] { (void)LowWord(escaped); });

        /*
         * Validate type, scope, rank and access mode before an invalid
         * update can enter the shared native-word lowering.
         */
        const auto real       = AtomicBuffer("real", 4, ScalarType::F32);
        const auto pairs      = AtomicBuffer("pairs", {2, 2}, ScalarType::I32);
        const auto index      = Table("index");
        const auto view       = IndexedAtomic(real, index);
        const auto readOnly   = Array(index, {4}, ScalarType::U32);
        const auto signedWord = Integer(IntegerType::I32, 0);
        const auto flat       = FabricArray(index, index);
        const auto rows       = FabricRows(index, index);
        const auto mapped     = IndexedFabricArray(rows, index);
        Reject([&] { (void)FabricArray(UInt(1), index); });
        Reject([&] { (void)FabricArray(index, real); });
        Reject([&] { (void)FabricArray(index, index, static_cast<ScalarType>(99)); });
        Reject([&] { (void)IndexedFabricArray(mapped, index); });
        Reject([&] { (void)IndexedFabricArray(rows[a], index); });
        Reject([&] { (void)AtomicAdd(flat, a, UInt(1)); });
        Reject([&] { (void)AtomicLoad(flat, {a, a}); });
        Reject([&] { (void)AtomicLoad(rows, a); });
        Reject([&] { (void)AtomicLoad(rows, {a, b}); });
        Reject([&] { (void)Extent(rows, 1); });
        Reject([&] { flat.Store(a, UInt(2)); });
        Reject([&] { (void)rows[Constant(0)]; });
        Reject([&] {
            (void)PackFabric(
                std::array{
                    FabricBucket{4, 2}
            },
                5);
        });
        Reject([&] {
            (void)PackFabric(
                std::array{
                    FabricBucket{0, UINT32_MAX},
                    FabricBucket{0,          1}
            },
                UINT32_MAX);
        });
        If(a < a, [&] { escaped = rows[a]; });
        Reject([&] { (void)Size(escaped); });
        Reject([&] { (void)AtomicAdd(real, a, UInt(1)); });
        Reject([&] { (void)AtomicOr(real, b, Constant(0)); });
        Reject([&] { (void)AtomicCas(real, a, UInt(0), Constant(0)); });
        Reject([&] { (void)AtomicAdd(pairs, a, signedWord); });
        Reject([&] { (void)AtomicAdd(pairs, {a, b}, signedWord); });
        Reject([&] { (void)AtomicAdd(pairs, {a, a}, UInt(0)); });
        Reject([&] { (void)AtomicAdd(readOnly, a, UInt(1)); });
        Reject([&] { (void)AtomicLoad(view, Constant(0)); });
        Reject([&] { (void)AtomicLoad(view, escaped); });
        Reject([&] { (void)IndexedAtomic(view, index); });
        Reject([&] { (void)IndexedAtomic(real, index, 1); });
        Reject([&] { (void)IndexedAtomic(Zeros({4}), index); });
        Reject([&] { (void)AtomicUpdate(AtomicOp::CAS, real, std::array{a}, Constant(1)); });
        Reject([&] {
            (void)AtomicUpdate(AtomicOp::ADD, real, std::array{a}, Constant(1), Constant(1));
        });
        Reject([&] { (void)AtomicBuffer("bad", {1, 2, 0}); });
        Reject([&] { (void)AtomicBuffer("overflow", {65536, 65536}); });
        Reject([&] { (void)Cast(a, ScalarType::I32); });
    });

    /*
     * Keep a visible write in every graph so a missing rejection cannot be
     * hidden by the separate check for kernels without observable effects.
     */
    const auto recordQuery = [](const auto& body) {
        (void)Kernel([&] {
            const auto table = Table("tree");
            const auto zero  = Constant(0);
            const auto query = [&](std::string_view name) {
                return Exercised::Apply(name, std::array{table, zero, zero, zero, Constant(1)});
            };
            Buffer("output").Store(Tid(), zero);
            body(query, Local(UInt(0)));
        });
    };

    /*
     * Reuse the same object slot in two recordings. The first handle must
     * remain invalid even though the new object has the same query kind.
     */
    Value stale{};
    recordQuery([&](const auto& query, Value) { stale = query("bvh_query_sphere"); });
    Reject([&] {
        recordQuery([&](const auto& query, Value id) {
            (void)query("bvh_query_sphere");
            (void)Exercised::Apply("bvh_query_next", std::array{stale, id});
        });
    });
    Reject([&] {
        recordQuery([](const auto& query, Value id) {
            Value escaped{};
            If(Tid() < UInt(1), [&] { escaped = query("mesh_query_sphere"); });
            (void)Exercised::Apply("mesh_query_next", std::array{escaped, id});
        });
    });

    /*
     * Each cursor belongs to a single family. BVH and mesh cursors share a
     * concrete representation but still require distinct advance operations.
     */
    Reject([&] {
        recordQuery([](const auto& query, Value id) {
            (void)Exercised::Apply(
                "bvh_query_next", std::array{query("bvh_query_sphere"), id, UInt(3)});
        });
    });
    constexpr std::string_view kQueries[] = {
        "bvh_query_sphere", "mesh_query_sphere", "hash_grid_query"};
    constexpr std::string_view kAdvances[] = {
        "bvh_query_next", "mesh_query_next", "hash_grid_query_next"};
    for (std::size_t i = 0; i < std::size(kQueries); ++i) {
        for (std::size_t j = 0; j < std::size(kAdvances); ++j) {
            if (i != j) {
                Reject([&] {
                    recordQuery([&](const auto& query, Value id) {
                        (void)Exercised::Apply(kAdvances[j], std::array{query(kQueries[i]), id});
                    });
                });
            }
        }

        /*
         * Ordinary values cannot impersonate handles. The caller must also
         * supply a writable unsigned local for the next primitive ID.
         */
        Reject([&] {
            recordQuery([&](const auto&, Value id) {
                (void)Exercised::Apply(kAdvances[i], std::array{UInt(0), id});
            });
        });
        for (bool immutable : {true, false}) {
            Reject([&] {
                recordQuery([&](const auto& query, Value) {
                    const auto invalid = immutable ? UInt(0) : Local(Constant(0));
                    (void)Exercised::Apply(kAdvances[i], std::array{query(kQueries[i]), invalid});
                });
            });
        }
    }

    /*
     * Reject dynamic stack allocation, divergent operations, and accesses
     * through handles of unrelated types before lowering workgroup storage.
     */
    for (auto capacity : {0u, 3969u, UINT32_MAX}) {
        Reject([&] {
            (void)Kernel([&] {
                Buffer("out").Store(Tid(), Constant(0));
                (void)TileStack(capacity);
            });
        });
    }
    for (auto capacity : {1985u, UINT32_MAX / 2 + 2}) {
        Reject([&] {
            (void)Kernel([&] {
                Buffer("out").Store(Tid(), Constant(0));
                (void)TileStack(capacity, ScalarType::F64);
            });
        });
    }
    Reject([] {
        (void)Kernel([] {
            Buffer("out").Store(Tid(), Constant(0));
            (void)TileStackPush(TileStack(64, ScalarType::I32), UInt(1), Tid() < Count());
        });
    });
    Reject([] {
        (void)Kernel([] {
            Buffer("out").Store(Tid(), Constant(0));
            (void)Exercised::Apply("tile_stack", std::array{Tid()});
        });
    });
    Reject([] {
        (void)Kernel([] {
            Buffer("out").Store(Tid(), Constant(0));
            const auto stack = TileStack(64);
            If(Tid() < UInt(1), [&] { TileStackClear(stack); });
        });
    });
    Reject([] {
        (void)Kernel([] {
            Buffer("out").Store(Tid(), Constant(0));
            (void)TileStackPop(UInt(0));
        });
    });
    Reject([] {
        (void)Kernel([] {
            const auto y = Buffer("out");
            y.Store(Tid(), Constant(0));
            TileStoreIndexed(y, Tid(), Constant(1));
        });
    });
    /*
     * Tiled and single-thread iterators have different continuation state.
     * A traversal must start where all lanes can reach it, including in a tail group.
     */
    for (std::string_view next : {"bvh_query_next", "tile_mesh_query_aabb_next"}) {
        Reject([&] {
            (void)Kernel([&] {
                const auto table = Table("scene");
                const auto zero  = Constant(0);
                Buffer("out").Store(Tid(), zero);
                const auto tiled = Exercised::Apply(
                    "tile_bvh_query_aabb", std::array{table, zero, zero, zero, zero, zero, zero});
                if (next == "bvh_query_next") {
                    (void)Exercised::Apply(next, std::array{tiled, Local(UInt(0))});
                } else {
                    (void)Exercised::Apply(next, std::array{tiled});
                }
            });
        });
    }
    Reject([&] {
        recordQuery([](const auto& query, Value) {
            (void)Exercised::Apply("tile_query_valid", std::array{query("bvh_query_sphere")});
        });
    });
    Reject([] {
        (void)Kernel([] {
            const auto table = Table("tree");
            const auto z     = Constant(0);
            Buffer("out").Store(Tid(), z);
            If(Tid() < UInt(1), [&] { (void)TileBvhQueryAabb(table, {z, z, z}, {z, z, z}); });
        });
    });

    /*
     * Group IDs correspond to primitives, including faces of indexed meshes.
     * Exercise both undersized and oversized nonempty group arrays.
     */
    Reject([] { (void)Bvh(std::array<Bounds, 2>{}, std::array{7}); });
    Reject([] { (void)Bvh(std::array<Triangle, 1>{}, std::array{7, 8}); });
    Reject([] {
        (void)Bvh(std::array<Point3, 3>{}, std::array{0u, 1u, 2u}, {}, std::array{7, 8, 9});
    });

    /*
     * The same graph can mix native C++ operators and Warp name lookups.
     */
    const auto                      kernel = Kernel([] {
        const auto out = Buffer("out");
        const auto i   = Exercised::Apply("tid", {});
        const auto t   = Constant(0.25f);
        out.Store(i, Exercised::Apply("lerp", std::array{Constant(2), Constant(10), t}));
    });
    std::array                      dst{0.0f};
    std::array<std::span<float>, 1> buffers{dst};
    Cpu::Run(kernel, {1, buffers});
    Require(dst.front() == 4, "Warp scalar expansion");

    /*
     * Warp 1.20.1 CPU kernels round the two weighted endpoints before addition.
     * The difference form overflows for the first pair.
     */
    const auto                      blend = Kernel([] {
        const auto max = Constant(std::numeric_limits<float>::max());
        const auto t   = Tid() < UInt(1);
        const auto a   = Select(t, max, Constant(123456.75f));
        const auto b   = Select(t, -max, Constant(-123456.125f));
        const auto f   = Select(t, Constant(0.5f), Constant(0.33333334f));
        Buffer("blend").Store(Tid(), Exercised::Apply("lerp", std::array{a, b, f}));
    });
    std::array<float, 2>            values{};
    std::array<std::span<float>, 1> bound{values};
    Cpu::Run(blend, {2, bound});
    Require(
        std::bit_cast<std::uint32_t>(values[0]) == 0 &&
            std::bit_cast<std::uint32_t>(values[1]) == 0x4720c073u,
        "Warp scalar lerp rounding");
}

/**
 * @brief Compare a native expression and equivalent Warp built-in calls before code generation.
 * @return A reusable scaling kernel with one mutable array and one scalar argument.
 * @throws std::runtime_error For mismatched typed instructions or bindings.
 */
Kernel Scale() {
    /*
     * Give both paths the same binding order. An eventual Python frontend
     * can reuse the second path without teaching any backend Python syntax.
     */
    const auto native = Kernel([] {
        const auto x     = Buffer("x");
        const auto scale = Param("scale");
        const auto i     = Tid();
        x.Store(i, x[i] * scale);
    });
    const auto named  = Kernel([] {
        const auto x     = Buffer("x");
        const auto scale = Param("scale");
        const auto i     = Exercised::Apply("tid", {});
        x.Store(i, Exercised::Apply("mul", std::array{x[i], scale}));
    });

    /*
     * Compare types, operand order, binding slots and control flow, not just output samples.
     */
    const auto same = [](const Node& a, const Node& b) {
        return a.op_ == b.op_ && a.type_ == b.type_ && a.inputs_ == b.inputs_ &&
               a.data_ == b.data_ && a.block_ == b.block_;
    };
    Require(
        std::ranges::equal(native.Buffers(), named.Buffers()) &&
            std::ranges::equal(native.Parameters(), named.Parameters()) &&
            std::ranges::equal(native.Nodes(), named.Nodes(), same),
        "Warp and C++ scale graphs");
    return native;
}

/**
 * @brief Require redundant formulas to compile like manually shared values.
 * @throws std::runtime_error For changed shader output or lost mutable observations.
 */
void TestExpressions() {
    /*
     * Both variants have the same mathematical order. One also contains
     * dead arithmetic and 32 independently built products.
     */
    const auto make = [](bool share) {
        return Kernel([&] {
            const auto x      = Input("x")[Tid()];
            const auto square = x * x;
            auto       sum    = square;
            for (unsigned i = 0; i < 32; ++i) {
                sum = sum + (share ? square : x * x);
            }
            if (!share) {
                (void)(x * 19.f + 7.f);
            }
            Buffer("y").Store(Tid(), sum);
        });
    };
    const auto automatic = make(false);
    const auto manual    = make(true);
    if (!std::ranges::equal(automatic.Nodes(), manual.Nodes()) ||
        std::ranges::count(automatic.Nodes(), Op::MUL, &Node::op_) != 1 ||
        Cuda::Generate(automatic) != Cuda::Generate(manual) ||
        Hip::Generate(automatic) != Hip::Generate(manual) ||
        OpenCl::Generate(automatic) != OpenCl::Generate(manual) ||
        LevelZero::Generate(automatic) != LevelZero::Generate(manual) ||
        Metal::Generate(automatic) != Metal::Generate(manual) ||
        Vulkan::Generate(automatic) != Vulkan::Generate(manual) ||
        WebGpu::Generate(automatic) != WebGpu::Generate(manual) ||
        DirectX12::Generate(automatic) != DirectX12::Generate(manual)) {
        throw std::runtime_error("Repeated expressions reached backend code, node counts " +
                                 std::to_string(automatic.Nodes().size()) + " and " +
                                 std::to_string(manual.Nodes().size()));
    }

    /*
     * Identical syntax must not combine observations of different writes.
     * Both branches of the loop execute with fresh local values.
     */
    const auto           ordered = Kernel([] {
        const auto data  = Buffer("data");
        const auto first = data[Tid()];
        data.Store(Tid(), first + 1.f);
        const auto sum = Local(data[Tid()]);
        ForRange(UInt(3), [&](Value i) {
            If(i < UInt(2), [&] { sum.Set(sum.Get() + 2.f); });
            sum.Set(sum.Get() + 1.f);
        });
        data.Store(Tid(), sum.Get() - first);
    });
    std::array<float, 3> values{1.f, -2.f, 3.f};
    Computer(Backend::CPU).Run(ordered, {values});
    if (values != std::array{8.f, 8.f, 8.f}) {
        throw std::runtime_error("Mutable reads changed during expression sharing");
    }
}

/**
 * @brief Keep a stateful spatial query and cooperative operations explicit in the IR.
 * @throws std::runtime_error For lost effects or unguarded backend execution.
 */
void TestContracts() {
    /*
     * Bind a BVH and ray expressions without a device representation.
     * The query advances in the loop condition and exposes two results.
     */
    const auto graph = Kernel([] {
        const auto     result    = Buffer("hits");
        const auto     bounds    = Resource("scene", "bvh");
        const auto     origin    = Resource("origin", "vec3f");
        const auto     direction = Resource("direction", "vec3f");
        const Operator begin{
            .name_    = "warp.bvh_query_ray",
            .inputs_  = {"bvh", "vec3f", "vec3f"},
            .outputs_ = {"query"},
            .effect_  = Effect::READ
        };
        const Operator next{
            .name_    = "warp.bvh_query_next",
            .inputs_  = {"query"},
            .outputs_ = {"bool", "i32"},
            .effect_  = Effect::WRITE
        };
        const auto query = Call(begin, std::array{bounds, origin, direction});
        const auto total = Local(Constant(0));
        While([&] { return Call(next, query).front(); }, [&] { total.Set(total.Get() + 1.0f); });
        result.Store(Tid(), total.Get());
    });
    Require(
        graph.Resources().size() == 3 && graph.Extensions().size() == 2 &&
            graph.Extensions().back().outputs_.size() == 2,
        "query projection");
    Reject([&] { (void)Metal::Generate(graph); });
    Reject([] {
        (void)Kernel(
            [] { (void)Call({"bad", {"u32"}, {}, Effect::WRITE}, std::array{Constant(1.0f)}); });
    });
    Reject([] {
        (void)Kernel([] {
            If(Float(Tid()) < 2.0f,
               [] { (void)Call({"barrier", {}, {}, Effect::BARRIER, Scope::BLOCK}, {}); });
        });
    });
}

/**
 * @brief Record a shared intermediate and two in-place updates.
 * @return Kernel independent of all builder temporaries.
 */
Kernel Integrate() {
    return Kernel([] {
        /*
         * The second store consumes both the new velocity and the old position.
         */
        const auto p    = Buffer("position");
        const auto v    = Buffer("velocity");
        const auto h    = Param("step");
        const auto i    = Tid();
        const auto next = v[i] + h * 4.0f;
        v.Store(i, next);
        p.Store(i, p[i] + next * h);
    });
}

/**
 * @brief Exercise bounded gathers, mutable locals, conditional writes and loop nesting.
 * @return A program with a reduction and an exact old-value dependency.
 */
Kernel Reduce() {
    return Kernel([] {
        /*
         * Positive inputs contribute to a per-thread sum.
         */
        const auto src = Input("source");
        const auto out = Buffer("result");
        const auto i   = Tid();
        const auto sum = Local(Constant(0.0f));
        ForEach([&](Value j) {
            const auto x = src[j];
            If(0.0f < x, [&] { sum.Set(sum.Get() + x); });
        });
        const auto old = out[i];
        out.Store(i, old + sum.Get());
        const auto delta = out[i] - old;

        /*
         * Check zero and multiple iterations on different lanes.
         */
        const auto remaining = Local(Float(i));
        While(
            [&] { return 0.0f < remaining.Get(); }, [&] { remaining.Set(remaining.Get() - 1.0f); });
        const auto angle = Float(i) * 0.0f;
        const auto scale = Min(Cos(angle), Max(Sin(angle), Constant(1.0f)));
        out.Store(
            i,
            Select(Float(i) <= 0.0f, Sqrt(Abs(-delta * delta)), delta / scale) + Float(Count()) +
                remaining.Get());
    });
}

/**
 * @brief Exercise reusable vector expressions over planar input arrays.
 * @return A kernel measuring unit normals and handling degenerate inputs.
 */
Kernel Geometry() {
    return Kernel([] {
        /*
         * Cross a vector in the XY plane with the Z axis. Zero input has
         * no direction, so normalization must leave its length at zero.
         */
        const auto x    = Input("x");
        const auto y    = Input("y");
        const auto z    = Buffer("normal_length");
        const auto i    = Tid();
        const auto zero = Constant(0);
        const auto v    = MakeVector(x[i], y[i], zero);
        const auto axis = MakeVector(zero, zero, Constant(1));
        const auto n    = Normalize(Cross(v, axis));
        z.Store(i, Length(n) + n.x_ - n.y_);
    });
}

/**
 * @brief Check optional offline validation and target-specific entry-point spelling.
 * @param kernel Program to lower.
 * @param name File stem in the disposable test directory.
 * @throws std::runtime_error For malformed artifacts.
 */
void VerifyCode(const Kernel& kernel, const std::string& name) {
    /*
     * Keep binary output for the validator only during the isolated build.
     */
    const auto binary = Vulkan::Generate(kernel);
    Require(
        binary.size() > 5 && binary[0] == 0x07230203 && binary == Vulkan::Generate(kernel),
        "SPIR-V header or reproducibility");
    for (std::size_t i = 5; i < binary.size();) {
        const auto length = binary[i] >> 16;
        Require(length > 0 && length <= binary.size() - i, "SPIR-V instruction length");
        i += length;
    }

    /*
     * Native compiler checks can run without allocating an adapter.
     */
#if defined(PARALLIX_HAS_DIRECTX_12)
    const auto bytecode = DirectX12::CompileDxbc(kernel);
    Require(
        bytecode.size() > 4 &&
            std::string_view(reinterpret_cast<const char*>(bytecode.data()), 4) == "DXBC",
        "DXBC header");
#endif
    if (const auto* target = std::getenv("PARALLIX_TEST_PTX")) {
#if defined(PARALLIX_HAS_CUDA)
        const auto ptx = Cuda::CompilePtx(kernel, std::stoi(target));
        Require(ptx.find(".entry compute_main") != std::string::npos, "NVRTC compute entry");
#else
        throw std::runtime_error(std::string("PTX test requires CUDA for compute_") + target);
#endif
    }
    if (const auto* architecture = std::getenv("PARALLIX_TEST_HIPRTC")) {
#if defined(PARALLIX_HAS_HIP)
        const auto object = Hip::Compile(kernel, architecture);
        Require(
            object.size() > 4 && std::string_view(object.data(), 4) ==
                                     "\x7f"
                                     "ELF",
            "HIPRTC code object");
#else
        throw std::runtime_error(std::string("HIPRTC test requires ROCm for ") + architecture);
#endif
    }
    const auto hlsl  = DirectX12::Generate(kernel);
    const auto cuda  = Cuda::Generate(kernel);
    const auto intel = LevelZero::Generate(kernel);
    Require(intel.find("__kernel void compute_main") != std::string::npos, "Level Zero entry");
    if (const auto* target = std::getenv("PARALLIX_TEST_OCLOC")) {
#if defined(PARALLIX_HAS_LEVEL_ZERO)
        const auto module = LevelZero::Compile(kernel, target);
        Require(module.size() > 5 && module[0] == 0x07230203, "Level Zero SPIR-V");
#else
        throw std::runtime_error(std::string("Level Zero SDK required for ") + target);
#endif
    }
    const auto cl  = OpenCl::Generate(kernel);
    const auto hip = Hip::Generate(kernel);
    Require(cl.find("__kernel void compute_main") != std::string::npos, "OpenCL entry");
    Require(hip.find("__global__ void compute_main") != std::string::npos, "HIP entry");
    /*
     * In-memory sweeps still generate every source. Only the separate
     * offline shader validator needs a copy of each file on disk.
     */
#if defined(PARALLIX_HAS_CPP_JIT_LLVM)
    const auto native = CppJitLlvm::Generate(kernel);
    Require(!native.empty(), "LLVM source");
#endif
    if (const auto* root = std::getenv("NXR_TEST_RUN_DIR");
        root && !std::getenv("PARALLIX_STRESS_MEMORY")) {
#if defined(PARALLIX_HAS_CPP_JIT_LLVM)
        std::ofstream cpu(std::string(root) + "/" + name + ".cc");
        Require(static_cast<bool>(cpu << native), "LLVM source write");
#endif
        std::ofstream shader(std::string(root) + "/" + name + ".hlsl");
        std::ofstream zero(std::string(root) + "/" + name + ".zecl");
        Require(static_cast<bool>(zero << intel), "Level Zero write");
        std::ofstream openCl(std::string(root) + "/" + name + ".cl");
        std::ofstream hipSource(std::string(root) + "/" + name + ".hip");
        Require(static_cast<bool>(openCl << cl), "OpenCL write");
        Require(static_cast<bool>(hipSource << hip), "HIP write");
        std::ofstream source(std::string(root) + "/" + name + ".cu");
        Require(static_cast<bool>(shader << hlsl), "HLSL write");
        Require(static_cast<bool>(source << cuda), "CUDA write");
        std::ofstream file(std::string(root) + "/" + name + ".spv", std::ios::binary);
        file.write(
            reinterpret_cast<const char*>(binary.data()), binary.size() * sizeof(std::uint32_t));
        Require(file.good(), "SPIR-V write");
    }
    Require(cuda.find("__global__") != std::string::npos, "CUDA entry");
    Require(
        Metal::Generate(kernel).find("thread_position_in_grid") != std::string::npos,
        "Metal entry");
    Require(hlsl.find("SV_DispatchThreadID") != std::string::npos, "HLSL entry");
    Require(
        WebGpu::Generate(kernel).find("@workgroup_size(64)") != std::string::npos, "WGSL entry");
}

/**
 * @brief Combine exact addressing, multidimensional coordinates and guarded table access.
 * @return A kernel storing a flattened decimal representation of four coordinates.
 */
Kernel Domain() {
    return Kernel([] {
        /*
         * Tables contain fewer elements than the launch domain. Test indexing past
         * the end, unsigned wraparound and mutable integer state in one kernel.
         */
        const auto table = Table("coefficients");
        const auto dst   = Buffer("output");
        const auto i     = Tid();
        const auto bits  = Local(UInt(0xffffffffu));
        bits.Set(bits.Get() + UInt(1));
        const auto offset = Select(i < WordCount(table), i, UInt(0xffffffffu));
        const auto scale  = AsFloat(ReadWord(table, offset));
        const auto packed = Tid(0) * UInt(1000) + Tid(1) * UInt(100) + Tid(2) * UInt(10) + Tid(3);
        dst.Store(i, Float(packed + bits.Get()) + scale);
    });
}

/**
 * @brief Record the same ordered samples as the official CPU fixture.
 * @return Seven planar sample arrays per logical lane.
 */
Kernel RandomSamples() {
    return Kernel([] {
        /*
         * Preserve state transitions as explicit statements before writing results.
         */
        const auto i     = Tid();
        const auto state = Exercised::Apply("rand_init", std::array{UInt(12345), i});
        Buffer("first").Store(i, Exercised::Apply("randf", std::array{state}));
        Buffer("second").Store(i, Exercised::Apply("randf", std::array{state}));
        Buffer("normal").Store(i, Exercised::Apply("randn", std::array{state}));
        Buffer("bits").Store(i, Float(Exercised::Apply("randu", std::array{state}) % UInt(65536)));
        const auto point = SampleUnitSphereSurface(state);
        Buffer("x").Store(i, point.x_);
        Buffer("y").Store(i, point.y_);
        Buffer("z").Store(i, point.z_);
    });
}

/**
 * @brief Query an indexed hierarchy, including rays parallel to two slab planes.
 * @return A kernel for distance, face ID and the first two barycentric weights.
 */
Kernel Trace() {
    return Kernel([] {
        /*
         * The first and last rays miss. The second has overlapping candidates.
         */
        const auto mesh      = Table("scene");
        const auto i         = Tid();
        const auto zero      = Constant(0);
        const auto start     = MakeVector(Float(i) - 1.0f, zero, zero);
        const auto direction = MakeVector(zero, zero, Constant(1));
        const auto hit       = MeshQueryRay(mesh, start, direction, Constant(10));
        Buffer("distance").Store(i, Select(hit.hit_, hit.t_, Constant(-1)));
        Buffer("face").Store(i, Select(hit.hit_, Float(hit.face_), Constant(-1)));
        Buffer("u").Store(i, hit.u_);
        Buffer("v").Store(i, hit.v_);
    });
}

/**
 * @brief Count hits of three distinct query shapes on a shared tree.
 * @return Per-lane packed counts of box, sphere and ray candidates.
 */
Kernel Overlaps() {
    return Kernel([] {
        /*
         * Count primitive intersections independently to distinguish the predicates.
         */
        const auto tree   = Table("bounds");
        const auto hits   = Local(UInt(0));
        const auto zero   = Constant(0);
        const auto center = MakeVector(zero, zero, zero);
        const auto one    = Constant(1);
        const auto edge   = MakeVector(one, one, one);
        BvhQueryAabb(tree, center, edge, [&](Value) { hits.Set(hits.Get() + UInt(100)); });
        BvhQuerySphere(tree, center, one, [&](Value) { hits.Set(hits.Get() + UInt(10)); });
        BvhQueryRay(tree, center, {one, zero, zero}, Constant(10), [&](Value) {
            hits.Set(hits.Get() + UInt(1));
        });
        Buffer("hits").Store(Tid(), Float(hits.Get()));
    });
}

/**
 * @brief Match the reference pose, twist, wrench and point velocity.
 * @return A seven-output rigid-body kernel.
 */
Kernel Rigid() {
    return Kernel([] {
        /*
         * Vary both roll and pitch so a wrong rotation order is observable.
         */
        const auto      i        = Tid();
        const auto      angle    = Float(i) * 0.125f;
        const auto      rotation = QuatRpy(angle, -angle * 0.25f, Constant(0.25f));
        const Transform pose{
            {Constant(2), Constant(-1), Constant(0.5f)},
            rotation
        };
        const auto a      = MakeVector(Constant(1), Constant(0.5f), Constant(-0.25f));
        const auto b      = MakeVector(Constant(-0.5f), Constant(1), Constant(0));
        const auto point  = TransformPoint(pose, a);
        const auto twist  = TransformTwist(pose, {a, b});
        const auto wrench = TransformWrench(pose, {b, a});
        Buffer("x").Store(i, point.x_);
        Buffer("y").Store(i, point.y_);
        Buffer("z").Store(i, point.z_);
        Buffer("linear").Store(i, twist.bottom_.y_);
        Buffer("torque").Store(i, wrench.top_.x_);
        Buffer("power").Store(i, SpatialDot(twist, wrench));
        Buffer("speed").Store(i, VelocityAtPoint(twist, b).z_);
    });
}

/**
 * @brief Check the inverse and skew identities with a nonsymmetric matrix.
 * @return A scalar error for each lane.
 */
Kernel MatrixError() {
    return Kernel([] {
        /*
         * The skew part makes a transposition error visible in the product.
         */
        const auto      i = Tid();
        const auto      a = MakeVector(Constant(1), Constant(2), Constant(3));
        const auto      b = MakeVector(Constant(-1), Float(i) + 1.0f, Constant(0.5f));
        const Matrix3   matrix{a, b, Cross(a, b)};
        const auto      unit  = matrix * Inverse(matrix);
        const auto      error = Length(unit * b - b) + Length(Skew(a) * b - Cross(a, b));
        const auto      q     = QuatFromAxisAngle(Identity3().z_, Constant(0.25f));
        const Transform pose{a, q};
        const auto      recovered = TransformPoint(TransformInverse(pose), TransformPoint(pose, b));
        const auto      rotated   = QuatToMatrix(q) * b;
        Buffer("error").Store(
            i, error + Length(recovered - b) + Length(rotated - QuatRotate(q, b)));
    });
}

/**
 * @brief Replay particle updates and compare both stages with consecutive Warp launches.
 * @param computer Device for every task.
 * @param reference Stream positioned at the particle integration rows.
 * @throws std::runtime_error On an unexpected result or stale binding.
 */
void TestTasks(const Computer& computer, std::ifstream& reference) {
    /*
     * The second task declares velocity in another slot and only reads it.
     * Both tasks increment a shared counter to expose accidental resets.
     */
    const auto      accelerate = Kernel([] {
        const auto speed   = Buffer("velocity");
        const auto force   = Table("acceleration");
        const auto dt      = Param("dt");
        const auto counter = AtomicBuffer("counter", 1);
        const auto i       = Tid();
        speed.Store(i, speed[i] + AsFloat(ReadWord(force, i)) * dt);
        (void)AtomicAdd(counter, UInt(0), UInt(1));
    });
    const auto      advance    = Kernel([] {
        const auto position = Buffer("position");
        const auto speed    = Input("velocity");
        const auto dt       = Param("dt");
        const auto counter  = AtomicBuffer("counter", 1);
        const auto i        = Tid();
        position.Store(i, position[i] + speed[i] * dt);
        (void)AtomicAdd(counter, UInt(0), UInt(1));
    });
    const TaskGraph step{accelerate, advance};
    Require(
        step.Buffers().size() == 2 && step.Buffers()[1] == "position" &&
            step.Parameters().size() == 1 && step.Tables().size() == 1 &&
            step.Atomics().size() == 1,
        "Task graph slot mapping");
    std::array<float, 4>         velocity{0, 1, -2, 3}, position{1, 2, 3, 4};
    std::array<std::uint32_t, 1> counter{};
    const auto                   replay = [&](float dt, std::array<float, 4> force) {
        const auto table = std::bit_cast<std::array<std::uint32_t, 4>>(force);
        computer.Run(step, {velocity, position}, {dt}, {table}, {counter});
        for (const auto& values : {velocity, position}) {
            for (auto value : values) {
                float expected = 0;
                Require(
                    bool(reference >> expected) && value == expected, "Warp task replay mismatch");
            }
        }
        std::uint32_t expected = 0;
        Require(bool(reference >> expected) && counter[0] == expected, "Task atomic state");
    };
    replay(0.5f, {2, 4, -1, 0});
    replay(0.25f, {0, -2, 3, 1});

    /*
     * A later rank error must be detected before the first write. A valid
     * two-dimensional replay then exercises the explicit dispatch overload.
     */
    const auto      columns = Kernel([] { Buffer("columns").Store(Tid(), Float(Tid(1))); });
    const TaskGraph ranked{Scale(), columns};
    const auto      original = velocity;
    Reject([&] { computer.Run(ranked, {velocity, position}, {2}); });
    Reject([&] { computer.Run(ranked, {velocity, velocity}, {2}); });
    Require(velocity == original, "Invalid replay wrote a partial result");
    const std::array<std::span<float>, 2> buffers{velocity, position};
    const std::array                      shape{2u, 2u};
    const std::array                      factor{2.0f};
    computer.Run(ranked, Dispatch{4, buffers, factor, shape});
    Require(
        position == std::array{0.0f, 1.0f, 0.0f, 1.0f} && velocity[0] == original[0] * 2,
        "Task shape");
    Reject([&] {
        (void)TaskGraph{accelerate, Kernel([] {
                            const auto other = AtomicBuffer("counter", 2);
                            (void)AtomicAdd(other, UInt(0), UInt(1));
                        })};
    });
    Reject(
        [&] { (void)TaskGraph{advance, Kernel([] { Buffer("dt").Store(Tid(), Constant(0)); })}; });
    Reject([] { (void)TaskGraph{}; });
}

/**
 * @brief Exercise rounding, subnormals, signed zeros and quadrant boundaries.
 * @param computer Device under test.
 * @throws std::runtime_error On a numerical discrepancy.
 */
void TestPrecision(const Computer& computer) {
    const std::array<std::uint32_t, 12> edges{
        0,
        1,
        2,
        0x007fffff,
        0x00800000,
        0x3f7fffff,
        0x3f800000,
        0x3f800001,
        0x41000000,
        0x7f7fffff,
        0x7f800000,
        0x7fc12345};
    std::vector<float> input;
    for (auto bits : edges) {
        input.push_back(std::bit_cast<float>(bits));
        input.push_back(std::bit_cast<float>(bits | 0x80000000u));
    }
    /*
     * Sweep all finite exponents with reproducible significands, without
     * relying on a platform-specific random distribution.
     */
    for (std::uint32_t e = 0; e < 255; ++e) {
        const auto m = (e * 0x9e3779b9u + 0x436fu) & 0x7fffffu;
        input.push_back(std::bit_cast<float>((e << 23) | m));
    }
    const auto roots = computer.MapHost(input, [](Value x) { return Cbrt(x); });
    for (std::size_t i = 0; i < input.size(); ++i) {
        Observe("cbrt.sweep", roots[i]);
        const auto expected = static_cast<float>(std::cbrt(static_cast<double>(input[i])));
        Require(
            std::isnan(expected)
                ? std::isnan(roots[i])
                : std::bit_cast<std::uint32_t>(roots[i]) == std::bit_cast<std::uint32_t>(expected),
            "Cube root rounding");
    }
    for (auto& x : input) {
        if (x < 0) {
            x = -x;
        }
    }
    const auto square = computer.MapHost(input, [](Value x) { return Sqrt(x); });
    for (std::size_t i = 0; i < input.size(); ++i) {
        Observe("sqrt.sweep", square[i]);
        const auto expected = std::sqrt(input[i]);
        Require(
            std::isnan(expected)
                ? std::isnan(square[i])
                : (std::isfinite(expected) && std::abs(square[i] - expected) <= 2e-7f * expected) ||
                      square[i] == expected,
            "Square root accuracy");
    }
    /*
     * Include both endpoints, out-of-domain values and a NaN payload.
     * The complementary inverse has a shifted interval and reversed signs.
     */
    const std::array boundary{-2.0f, -1.0f, 1.0f, 2.0f, std::bit_cast<float>(0x7fc12345u)};
    const auto       inverse = computer.MapHost(boundary, [](Value x) { return ErfInv(x); });
    const auto complement = computer.MapHost(boundary, [](Value x) { return ErfcInv(x + 1.0f); });
    for (std::size_t j = 0; j < boundary.size(); ++j) {
        Observe("erfinv.boundary", inverse[j]);
        Observe("erfcinv.boundary", complement[j]);
        if (j == 1 || j == 2) {
            Require(
                std::isinf(inverse[j]) && std::signbit(inverse[j]) == (j == 1) &&
                    inverse[j] == -complement[j],
                "Inverse endpoints");
        } else {
            Require(std::isnan(inverse[j]) && std::isnan(complement[j]), "Inverse domain");
        }
    }
    /*
     * Exercise both operand positions, chaining and two competing payloads.
     * The first NaN wins, independently of native instruction selection.
     */
    const auto       xNan = std::bit_cast<float>(0xffc13579u);
    const auto       yNan = std::bit_cast<float>(0x7fc24680u);
    const std::array left{xNan, 1.0f, xNan}, right{2.0f, yNan, yNan};
    const auto       payload =
        computer.MapHost(left, right, [](Value x, Value y) { return ((x + y) - y) * x / y; });
    for (std::size_t j = 0; j < left.size(); ++j) {
        Observe("nan.arithmetic", payload[j]);
        Require(
            std::bit_cast<std::uint32_t>(payload[j]) == (j == 1 ? 0x7fc24680u : 0xffc13579u),
            "Arithmetic NaN payload");
    }
    const std::array points{-27.0f, -8.0f, 1.0f, 8.0f};
    const auto       slopes = computer.MapHost(points, [](Value x) { return Grad(Cbrt(x), x); });
    for (std::size_t i = 0; i < points.size(); ++i) {
        Observe("cbrt.grad", slopes[i]);
        const auto y = std::cbrt(points[i]);
        Require(std::abs(slopes[i] - 1.0f / (3.0f * y * y)) < 1e-7f, "Cube root gradient");
    }
    std::vector<float> angles{-0.0f, 0.0f, -8192.0f, 8192.0f};
    for (int i = -32; i <= 32; ++i) {
        const auto x = std::numbers::pi_v<float> * 0.25f * i;
        angles.insert(angles.end(), {std::nextafter(x, -1e4f), x, std::nextafter(x, 1e4f)});
    }
    const auto sine   = computer.MapHost(angles, [](Value x) { return Sin(x); });
    const auto cosine = computer.MapHost(angles, [](Value x) { return Grad(Sin(x), x); });
    for (std::size_t i = 0; i < angles.size(); ++i) {
        Observe("sin.sweep", sine[i]);
        Observe("sin.grad", cosine[i]);
        Require(
            std::abs(sine[i] - std::sin(angles[i])) < 2e-7f &&
                std::abs(cosine[i] - std::cos(angles[i])) < 2e-7f,
            "Quadrant reduction");
    }
    /*
     * Exercise every pair of signed axes, ordinary quadrants and infinities.
     * atan2 must distinguish the two sides of the negative real axis.
     */
    constexpr auto     kInfinity = std::numeric_limits<float>::infinity();
    const std::array   axes{-kInfinity, -2.0f, -1.0f, -0.0f, 0.0f, 1.0f, 2.0f, kInfinity};
    std::vector<float> xs, ys;
    for (auto x : axes) {
        for (auto y : axes) {
            xs.push_back(x);
            ys.push_back(y);
        }
    }
    const auto polar = computer.MapHost(ys, xs, [](Value y, Value x) { return Atan2(y, x); });
    for (std::size_t i = 0; i < polar.size(); ++i) {
        Observe("atan2.axes", polar[i]);
        const auto expected = std::atan2(ys[i], xs[i]);
        Require(
            std::signbit(polar[i]) == std::signbit(expected) &&
                std::abs(polar[i] - expected) < 4e-7f,
            "Polar angle");
    }
    /*
     * Include exact endpoints and the change of range in the tanh approximation.
     */
    std::vector<float> unit;
    for (int i = -32; i <= 32; ++i) {
        unit.push_back(i / 32.0f);
    }
    const auto asin = computer.MapHost(unit, [](Value x) { return Asin(x); });
    const auto acos = computer.MapHost(unit, [](Value x) { return Acos(x); });
    const auto tanh = computer.MapHost(unit, [](Value x) { return Tanh(x * 10.0f); });
    for (std::size_t i = 0; i < unit.size(); ++i) {
        Observe("asin.sweep", asin[i]);
        Observe("acos.sweep", acos[i]);
        Observe("tanh.sweep", tanh[i]);
        Require(
            std::abs(asin[i] - std::asin(unit[i])) < 3e-7f &&
                std::abs(acos[i] - std::acos(unit[i])) < 4e-7f &&
                std::abs(tanh[i] - std::tanh(unit[i] * 10.0f)) < 3e-7f,
            "Inverse and hyperbolic functions");
    }
    /*
     * Products round to one before subtraction. Fusing with the subtraction
     * would retain the small residual instead.
     */
    const std::array factors{1.0f + 0x1p-13f, 1.0f - 0x1p-13f, 1.0f + 0x1p-14f, 1.0f - 0x1p-14f};
    const auto residual = computer.MapHost(factors, [](Value x) { return x * (2.0f - x) - 1.0f; });
    for (auto value : residual) {
        Observe("round.product", value);
        Require(value == 0.0f, "Unexpected fused multiply-add");
    }
}

/**
 * @brief Compare random sequences, geometry and autodiff to Warp 1.20.1.
 * @param computer Backend used for repeated tape launches.
 * @param run Bound backend callback for synchronous graph execution.
 * @throws std::runtime_error For a missing reference, wrong result or invalid refit.
 */
void TestSpatial(const Computer& computer) {
    /*
     * Interleaved fixture rows are checked against planar output arrays.
     */
    std::ifstream reference("benchmark/parallix/reference.txt");
    const auto    compare = [&](const auto& columns, std::size_t count) {
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t j = 0; j < columns.size(); ++j) {
                float expected = 0;
                Require(static_cast<bool>(reference >> expected), "Warp fixture read");
                const auto actual = columns[j][i];
                Observe("spatial", actual);
                if (!(std::abs(actual - expected) < 0.0005f)) {
                    throw std::runtime_error(
                        "Warp difference at lane " + std::to_string(i) + ", column " +
                        std::to_string(j) + ": " + std::to_string(actual) + " vs " +
                        std::to_string(expected));
                }
            }
        }
    };
    std::array<std::array<float, 16>, 7> draws{};
    std::array<std::span<float>, 7>      samples;
    for (std::size_t j = 0; j < samples.size(); ++j) {
        samples[j] = draws[j];
    }
    computer.Run(RandomSamples(), {16, samples});
    compare(samples, 16);

    /*
     * Refit the nearer face behind the farther one and move another face
     * outside the original root box. Both changes must reach the root.
     */
    std::array<Triangle, 3> triangles{
        {{{{-0.8f, -1, 3}, {0.8f, -1, 3}, {0, 1, 3}}},
         {{{-0.8f, -1, 2}, {0.8f, -1, 2}, {0, 1, 2}}},
         {{{0.2f, -1, 5}, {1.8f, -1, 5}, {1, 1, 5}}}}
    };
    Bvh                                   mesh(triangles);
    const auto                            trace = Trace();
    std::array<float, 4>                  distance{}, face{}, u{}, v{};
    const std::array<std::span<float>, 4> outputs{distance, face, u, v};
    const auto execute = [&] { computer.Run(trace, {distance, face, u, v}, {}, {mesh.Words()}); };
    execute();
    compare(outputs, 4);

    /*
     * The first four lanes reuse the earlier planar storage.
     */
    computer.Run(Rigid(), {4, samples});
    compare(samples, 4);
    std::array<float, 4> matrixError{};
    computer.Run(MatrixError(), {matrixError});
    for (float error : matrixError) {
        Require(error < 0.001f, "Rigid and matrix identities");
    }

    /*
     * Match two independent Warp launches and a unit output seed.
     * Replaying a nonuniform seed must leave the stored gradients intact.
     */
    const std::array input{-1.5f, -0.25f, 0.0f, 0.5f, 1.25f};
    Tape             tape(computer, input);
    tape.Map([](auto x) { return x * x + Sin(x); }).Map([](auto y) { return y * y + 0.5f * y; });
    const auto       gradient = tape.Backward();
    const std::array seed{0.0f, 1.0f, 2.0f, 3.0f, -1.0f};
    const auto       seeded = tape.Backward(seed);

    /*
     * Measure transcendental rounding independently on the same device.
     * Propagate the measured sine and cosine differences through the
     * polynomial, while retaining tight checks on the actual chain rule.
     */
    const auto           sine   = computer.MapHost(input, [](auto x) { return Sin(x); });
    const auto           cosine = computer.MapHost(input, [](auto x) { return Cos(x); });
    std::array<float, 5> primal{}, adjoint{};
    for (auto* row : {&primal, &adjoint}) {
        for (auto& value : *row) {
            Require(bool(reference >> value), "Missing Warp tape sample");
        }
    }
    TestTasks(computer, reference);
    for (std::size_t i = 0; i < input.size(); ++i) {
        const auto x = input[i];
        Observe("tape.forward", tape.Values()[i]);
        Observe("tape.backward", gradient[i]);
        Observe("tape.seed", seeded[i]);
        const auto y             = x * x + sine[i];
        const auto slope         = 2 * x + cosine[i];
        const auto analytical    = (2 * y + 0.5f) * slope;
        const auto ds            = std::abs(sine[i] - std::sin(x));
        const auto dc            = std::abs(cosine[i] - std::cos(x));
        const auto valueError    = ds * (std::abs(2 * y + 0.5f) + ds);
        const auto gradientError = 2 * ds * (std::abs(slope) + dc) + std::abs(2 * y + 0.5f) * dc;
        Require(ds < 0.0003f && dc < 0.0003f, "Device trigonometry");
        Require(
            std::abs(tape.Values()[i] - primal[i]) < valueError + 0.00001f &&
                std::abs(gradient[i] - adjoint[i]) < gradientError + 0.00002f,
            "Warp tape reference");
        Require(
            std::abs(gradient[i] - analytical) < 0.00002f &&
                std::abs(seeded[i] - seed[i] * analytical) < 0.00004f,
            "Seeded tape replay");
    }

    /*
     * Exercise shared operands with no transcendental error allowance.
     */
    const auto derivative = computer.MapHost(input, [](auto x) {
        const auto square = x * x;
        return Grad(square * square + square, x);
    });
    for (std::size_t i = 0; i < input.size(); ++i) {
        const auto x = input[i];
        Require(derivative[i] == 4 * x * x * x + 2 * x, "Shared adjoint contribution");
    }
    Reject([&] { (void)tape.Backward(std::span<const float>{}); });
    Reject([&] { tape.Map([](Value x) { return Local(x).Get(); }); });
    Require(tape.Backward() == gradient, "Failed recording changed tape");

    for (auto& p : triangles[1]) {
        p[2] = 7;
    }
    for (auto& p : triangles[2]) {
        p[0] += 1;
    }
    mesh.Refit(triangles);
    execute();
    Require(distance[1] == 3 && face[1] == 0 && distance[2] == -1 && face[3] == 2, "Mesh refit");

    /*
     * Two primitives overlap the box. One touches the sphere and two lie on the ray.
     * Refit all primitives far away and repeat with a completely empty hierarchy.
     */
    std::array<Bounds, 3> boxes{
        {{{{1, 0, 0}, {2, 1, 1}}},
         {{{0.9f, 0.9f, 0.9f}, {1.1f, 1.1f, 1.1f}}},
         {{{3, -1, -1}, {4, 1, 1}}}}
    };
    const auto overlaps = Overlaps();
    const auto query    = [&](const Bvh& tree) {
        const std::array                      tables{tree.Words()};
        std::array                            count{-1.0f};
        const std::array<std::span<float>, 1> results{count};
        computer.Run(overlaps, {1, results, {}, {}, tables});
        return count[0];
    };
    Bvh tree(boxes);
    Require(query(tree) == 212, "BVH overlap counts");
    Reject([&] { tree.Refit(triangles); });
    boxes.fill(
        Bounds{
            {{20, 20, 20}, {21, 21, 21}}
    });
    tree.Refit(boxes);
    Require(query(tree) == 0, "BVH refit");
    Require(query(Bvh(std::span<const Bounds>{})) == 0, "Empty BVH");
}

/**
 * @brief Verify both sides of a tail group and repeated runtime bindings.
 * @param run Synchronous backend under test.
 * @throws std::runtime_error For incorrect state or missed diagnostics.
 */
void TestBackend(const std::function<void(const Kernel&, const Dispatch&)>& run) {
    /*
     * Only two lanes have table data. All remaining lanes read the zero sentinel.
     */
    const auto                                          domain = Domain();
    std::array<float, 48>                               coords{};
    const std::array<std::span<float>, 1>               grid{coords};
    const std::array                                    dims{2u, 3u, 2u, 4u};
    const std::array                                    data{0x3f800000u, 0x40000000u};
    const std::array<std::span<const std::uint32_t>, 1> tables{data};
    run(domain, {48, grid, {}, dims, tables});
    for (std::uint32_t i = 0; i < 48; ++i) {
        const auto expected =
            i / 24 * 1000 + i / 8 % 3 * 100 + i / 4 % 2 * 10 + i % 4 + (i < 2 ? i + 1 : 0);
        Require(coords[i] == expected, "Four-dimensional domain");
    }
    Reject([&] { run(domain, {47, grid, {}, dims, tables}); });
    Reject([&] { run(domain, {48, grid, {}, {}, tables}); });
    Reject([&] { run(domain, {48, grid, {}, dims}); });

    /*
     * Compare each intrinsic to its independent reference. The tolerance accommodates
     * single-precision device transcendental approximations and rejects NaNs.
     */
    std::array<float, std::size(kSamples)> samples;
    for (std::size_t j = 0; j < samples.size(); ++j) {
        samples[j] = kSamples[j].input_;
    }
    const std::array<std::span<float>, 1> sampleBindings{samples};
    run(ScalarCases(), {static_cast<std::uint32_t>(samples.size()), sampleBindings});
    for (std::size_t j = 0; j < samples.size(); ++j) {
        const auto& test = kSamples[j];
        Observe(test.name_, samples[j]);
        if (!(std::abs(samples[j] - test.expected_) <= 0.0003f)) {
            throw std::runtime_error(
                std::string(test.name_) + " returned " + std::to_string(samples[j]) +
                ", expected " + std::to_string(test.expected_));
        }
    }

    /*
     * The final element is a canary outside the launch range.
     */
    const auto                      kernel = Integrate();
    constexpr std::uint32_t         kCount = 4097;
    std::vector<float>              p(kCount + 1, 10.0f), v(kCount + 1, 2.0f);
    std::array<std::span<float>, 2> buffers{p, v};
    std::array                      step{0.5f};
    run(kernel, {kCount, buffers, step});
    for (std::size_t i = 0; i < kCount; ++i) {
        Require(p[i] == 12 && v[i] == 4, "integration");
    }
    Require(p.back() == 10 && v.back() == 2, "tail");
    step[0] = 0.25f;
    run(kernel, {1, buffers, step});
    Require(p.front() == 13.25f && v.front() == 5, "parameter rebinding");
    run(kernel, {0, buffers, step});
    Reject([&] { run(kernel, {kCount + 2, buffers, step}); });
    Reject([&] { run(kernel, {1, buffers}); });
    buffers[1] = buffers[0];
    Reject([&] { run(kernel, {1, buffers, step}); });

    /*
     * The fourth value does not contribute. Snapshot subtraction must
     * remove the old output even though the same address is overwritten.
     */
    std::array src{1.0f, 2.0f, 3.0f, -4.0f}, dst{8.0f, 12.0f, 9.0f, 14.0f};
    buffers = {src, dst};
    run(Reduce(), {4, buffers});
    for (float x : dst) {
        Require(x == 10.0f, "loop and ordered loads");
    }

    /*
     * A nondegenerate and a zero vector share one padded workgroup.
     */
    std::array                            x{3.0f, 0.0f}, y{4.0f, 0.0f}, z{-1.0f, -1.0f};
    const std::array<std::span<float>, 3> planar{x, y, z};
    run(Geometry(), {2, planar});
    Require(std::abs(z[0] - 2.4f) < 0.00001f && z[1] == 0.0f, "vector normal");
}

/**
 * @brief Allocate unique previous-value tickets under contention and check all unsigned atomics.
 * @return A program with two atomic bindings and one floating result.
 */
Kernel Tickets() {
    return Kernel([] {
        /*
         * Every invocation increments the shared counter. Only the first lane
         * exercises the other operations, preserving an exact sequence of old values.
         */
        const auto counter = AtomicBuffer("counter", 1);
        const auto tickets = Buffer("tickets");
        const auto state   = AtomicBuffer("state", 2);
        const auto i       = Tid();
        const auto zero    = UInt(0);
        const auto ticket  = Exercised::Apply("atomic_add", std::array{counter, zero, UInt(1)});
        tickets.Store(i, Float(ticket));
        If(i < UInt(1), [&] {
            const auto apply = [&](std::string_view name, std::uint32_t operand) {
                return Exercised::Apply(name, std::array{state, zero, UInt(operand)});
            };
            auto sum = apply("atomic_sub", 1);
            sum      = sum + apply("atomic_min", 2);
            sum      = sum + apply("atomic_max", 7);
            sum      = sum + apply("atomic_and", 3);
            sum      = sum + apply("atomic_or", 8);
            sum      = sum + apply("atomic_xor", 9);
            sum      = sum + apply("atomic_exch", 17);
            sum = sum + Exercised::Apply("atomic_cas", std::array{state, zero, UInt(99), UInt(1)});
            sum = sum + Exercised::Apply("atomic_cas", std::array{state, zero, UInt(17), UInt(23)});
            sum = sum + AtomicAdd(state, UInt(2), UInt(100));
            (void)AtomicExchange(state, UInt(1), sum);
        });
    });
}

/**
 * @brief Check launch tails and contention without assuming a thread execution order.
 * @param computer The selected runtime and adapter.
 * @throws std::runtime_error For a lost update, invalid extent or duplicate old value.
 */
void TestAtomics(const Computer& computer) {
    /*
     * The counter is shorter than the dispatch and follows a different
     * binding order from the floating arrays.
     */
    const auto         program = Tickets();
    std::array         counter{0u};
    std::array         state{5u, 0u};
    std::vector<float> tickets(4097, -1.0f);
    computer.Run(program, {tickets}, {}, {}, {counter, state});
    Require(counter[0] == tickets.size(), "Atomic counter");
    Require(
        state[0] == 23 && state[1] == 5 + 4 + 2 + 7 + 3 + 11 + 2 + 17 + 17, "Atomic prior values");
    /*
     * The order of competing lanes is device dependent. Only expose the
     * final counter, the serialized state and its accumulated old values.
     */
    ObserveWord("atomic.count", counter[0]);
    ObserveWord("atomic.state", state[0]);
    ObserveWord("atomic.priors", state[1]);
    std::ranges::sort(tickets);
    for (std::size_t i = 0; i < tickets.size(); ++i) {
        Require(tickets[i] == static_cast<float>(i), "Duplicate atomic ticket");
    }
    Reject([&] { computer.Run(program, {tickets}, {}, {}, {counter, counter}); });
    Reject([&] { computer.Run(program, {tickets}, {}, {}, {std::span(state).first(1), state}); });
}

/**
 * @brief Verify that a scratch range survives passes with no host transfers.
 * @param computer Selected backend.
 * @throws std::runtime_error On stale state or redundant transfers.
 */
void TestResident(const Computer& computer) {
    /*
     * Alternate read and write roles for two arrays. Each iteration adds
     * three to every element. The second kernel reverses the slot order.
     */
    const auto                            produce = Kernel([] {
        const auto state = Input("state");
        const auto temp  = Buffer("temp");
        temp.Store(Tid(), state[Tid()] + 1.0f);
    });
    const auto                            consume = Kernel([] {
        const auto temp  = Input("temp");
        const auto state = Buffer("state");
        state.Store(Tid(), temp[Tid()] + 2.0f);
    });
    std::array<float, 4>                  state{0, 1, 2, 3}, temp{-1, -1, -1, -1};
    const std::array<std::span<float>, 2> forward{state, temp}, reverse{temp, state};
    const Dispatch                        first{4, forward}, second{4, reverse};
    const std::array<std::string, 1>      scratch{"temp"};
    const std::array                      batch{
        Detail::Invocation{produce,  first, scratch},
        Detail::Invocation{consume, second, scratch}
    };
    const Detail::TransferPlan plan(batch, 1024);
    Require(
        plan.storage_.size() == 3 && plan.bindings_[0][1].index_ == plan.bindings_[1][0].index_ &&
            plan.storage_[0].upload_ && plan.storage_[0].writable_ && !plan.storage_[1].upload_ &&
            !plan.storage_[1].writable_,
        "Unexpected scratch transfer");

    TaskGraph graph{produce, consume};
    graph.Scratch("temp");
    Reject([&] { graph.Scratch("unknown"); });
    graph.Repeat(0);
    computer.Run(graph, {state, temp});
    Require(state[0] == 0 && temp[0] == -1, "Zero iterations wrote data");
    graph.Repeat(16);
    computer.Run(graph, {state, temp});
    Require(
        state == std::array{48.0f, 49.0f, 50.0f, 51.0f}, "Resident iteration lost a dependency");
    if (computer.Target().backend_ != Backend::CPU &&
        computer.Target().backend_ != Backend::CPU_JIT &&
        computer.Target().backend_ != Backend::CPP_JIT_LLVM) {
        Require(temp == std::array{-1.0f, -1.0f, -1.0f, -1.0f}, "Scratch was read back");
    }

    /*
     * A partially written result must retain untouched elements. A graph
     * with no visible results must still finish without mapping a buffer.
     */
    const auto partial = Kernel([] {
        const auto output = Buffer("state");
        If(Tid() < UInt(2), [&] { output.Store(Tid(), Constant(7)); });
    });
    computer.Run(partial, {state});
    Require(state == std::array{7.0f, 7.0f, 50.0f, 51.0f}, "Lost conditional output");
    graph.Scratch("state");
    graph.Repeat(1);
    computer.Run(graph, {state, temp});
}

/**
 * @brief Compare dense vectors, worker boundaries and scalar tails against CPU words.
 */
void TestJitLanes(const Computer& computer) {
    const auto              kernel = Kernel([] {
        const auto x     = Input("x");
        const auto y     = Buffer("y");
        const auto scale = Param("scale");
        const auto i     = Tid();
        const auto a     = x[i];
        const auto b     = y[i];
        y.Store(i, ((a + b) - a) * scale / b);
    });
    const Computer          reference(Backend::CPU);
    constexpr std::uint32_t bits[] = {
        0x7fc12345u,
        0xff812345u,
        0x7f812346u,
        0xffc24680u,
        0x80000000u,
        1u,
        0x3f800000u,
        0x40400000u,
        0xc0800000u};
    for (unsigned count : {1u, 3u, 4u, 5u, 14u, 131075u}) {
        std::vector<float> x(count), y(count);
        for (unsigned i = 0; i < count; ++i) {
            x[i] = std::bit_cast<float>(bits[i % std::size(bits)]);
            y[i] = std::bit_cast<float>(bits[(i + 1) % std::size(bits)]);
        }
        auto expected = y;
        for (float factor : {0.5f, -2.0f}) {
            reference.Run(kernel, {x, expected}, {factor});
            computer.Run(kernel, {x, y}, {factor});
            for (unsigned i = 0; i < count; ++i) {
                Require(
                    std::bit_cast<std::uint32_t>(expected[i]) == std::bit_cast<std::uint32_t>(y[i]),
                    "CPU JIT vector or tail mismatch");
            }
        }
    }
}

/**
 * @brief Compare separate synchronous launches with resident spring integration.
 * @param computer Device shared by both paths, including its program cache.
 * @throws std::runtime_error If the two paths disagree on velocity or position.
 */
void MeasureIntegration(const Computer& computer) {
    /*
     * Integrate independent unit springs. Both paths use exactly the same
     * programs, initial state, iteration count and visible final outputs.
     */
    constexpr std::size_t   kCount = 65536;
    constexpr std::uint32_t kSteps = 16;
    const auto              kick   = Kernel([] {
        const auto v = Buffer("v");
        const auto x = Input("x");
        const auto i = Tid();
        v.Store(i, v[i] - x[i] * 0.015625f);
    });
    const auto              drift  = Kernel([] {
        const auto x = Buffer("x");
        const auto v = Input("v");
        const auto i = Tid();
        x.Store(i, x[i] + v[i] * 0.015625f);
    });
#if defined(PARALLIX_HAS_CPP_JIT_LLVM)
    if (computer.Target().backend_ == Backend::CPP_JIT_LLVM) {
        if (const auto* root = std::getenv("NXR_TEST_RUN_DIR")) {
            std::ofstream cpu(std::string(root) + "/spring.cc");
            Require(static_cast<bool>(cpu << CppJitLlvm::Generate(kick)), "Spring source write");
        }
    }
#endif
    TaskGraph graph{kick, drift};
    graph.Repeat(kSteps);
    std::vector<float> v(kCount), x(kCount), initial(kCount);
    for (std::size_t i = 0; i < kCount; ++i) {
        initial[i] = static_cast<float>(i % 257) - 128.0f;
    }
    const auto measure = [&](bool resident) {
        x = initial;
        std::ranges::fill(v, 0.0f);
        const auto start = std::chrono::steady_clock::now();
        if (resident) {
            computer.Run(graph, {v, x});
        } else {
            for (std::uint32_t i = 0; i < kSteps; ++i) {
                computer.Run(kick, {v, x});
                computer.Run(drift, {x, v});
            }
        }
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
            .count();
    };

    /*
     * Warm both paths, alternate order and exclude reset and verification time.
     * Report medians without enforcing a machine-specific speed threshold.
     */
    const auto firstRun  = measure(false);
    const auto expectedX = x;
    const auto expectedV = v;
    measure(true);
    std::array<double, 7> separate{}, resident{};
    for (std::size_t sample = 0; sample < separate.size(); ++sample) {
        for (bool mode : {sample % 2 == 0, sample % 2 != 0}) {
            (mode ? resident : separate)[sample] = measure(mode);
            Require(x == expectedX && v == expectedV, "Resident spring results differ");
        }
    }
    std::ranges::sort(separate);
    std::ranges::sort(resident);
    std::cout << "Spring first run ms including two cold kernels " << firstRun << '\n';
    std::cout << "Spring median ms, 65536 lanes x 16 steps, separate " << separate[3]
              << ", resident " << resident[3] << '\n';
}

/**
 * @brief Run the same programs on every advertised ordinal of a requested API.
 * @param backend Device family being tested.
 * @throws std::runtime_error For an unavailable family or an incorrect result.
 */
void TestDevices(Backend backend) {
    /*
     * Cross-check global discovery against each backend before using its ordinals.
     */
    const auto available = Backends();
    const auto inventory = Devices();
    const auto devices   = Devices(backend);
    Require(std::ranges::count(available, backend) == 1, "Available backend missing or duplicated");
    Require(
        std::ranges::count(inventory, backend, &Device::backend_) ==
            static_cast<std::ptrdiff_t>(devices.size()),
        "Device count mismatch");
    Reject([&] { (void)Computer(backend, 999999u); });
    Require(!IsTensorBackend(backend), "Tensor adapter in general suite");
    Require(!devices.empty(), "Requested backend has no adapters");
    for (const auto& device : devices) {
        std::cout << Name(backend) << " [" << device.index_ << "] " << device.name_ << '\n';

        /*
         * Retain the same selected device across every dispatch in the suite.
         */
        const Computer computer(device);
        BeginComparison(device);
        Exercised::Group("Precision");
        TestPrecision(computer);
        Exercised::Group("Dense");
        TestDense(computer, false);
        Exercised::Group("Spatial");
        TestSpatial(computer);
        Exercised::Group("TiledQueries");
        TestTiledQueries(computer);
        Exercised::Group("Volumes");
        TestVolumes(computer);
        Exercised::Group("GeometryQueries");
        TestGeometryQueries(computer);
        Exercised::Group("Grid");
        TestGrid(computer);
        Exercised::Group("Views");
        TestViews(computer);
        Exercised::Group("Algebra");
        TestAlgebra(computer);
        Exercised::Group("Tiles");
        TestTiles(computer);
        Exercised::Group("Array");
        TestArray(computer);
        Exercised::Group("Textures");
        TestTextures(computer);
        Exercised::Group("Diagnostics");
        TestDiagnostics(computer);
        Exercised::Group("Decomposition");
        TestDecomposition(computer);
        Exercised::Group("Linear");
        TestLinear(computer);
        Exercised::Group("Rigid");
        TestRigid(computer);
        Exercised::Group("Integer");
        TestInteger(computer);
        Exercised::Group("IntegerVectors");
        TestIntegerVectors(computer);
        Exercised::Group("IntegerAdjoints");
        TestIntegerAdjoints(computer);
        Exercised::Group("FloatScalars");
        TestFloatScalars(computer);
        Exercised::Group("Double");
        TestDouble(computer);
        Exercised::Group("FloatVectors");
        TestFloatVectors(computer);
        Exercised::Group("Shaped");
        TestShaped(computer);
        Exercised::Group("TypedAtomic");
        TestAtomic(computer);
        Exercised::Group("Fabric");
        TestFabric(computer);
        Exercised::Group("TileView");
        TestTileView(computer);
        Exercised::Group("TileWrite");
        TestTileWrite(computer);
        Exercised::Group("TileStack");
        TestTileStack(computer);
        Exercised::Group("TileFactor");
        TestTileFactor(computer);
        Exercised::Group("TileFft");
        TestTileFft(computer);
        Exercised::Group("RandomExtra");
        TestRandomExtra(computer);
        Exercised::Group("DeviceBvh");
        TestDeviceBvh(computer);
        Exercised::Group("Resident");
        TestResident(computer);
        if (backend == Backend::CPU_JIT) {
            TestJitLanes(computer);
        }
        Exercised::Group({});
        if (std::getenv("PARALLIX_BENCHMARK")) {
            MeasureIntegration(computer);
            if (backend == Backend::VULKAN || backend == Backend::METAL ||
                backend == Backend::WEBGPU) {
                MeasureDeviceBvh(computer);
            }
        }
        Exercised::Group("Atomics");
        TestAtomics(computer);
        Require(
            computer.Target().backend_ == backend && computer.Target().index_ == device.index_,
            "Computer binding");
        Exercised::Group("Backend");
        TestBackend([&](const Kernel& kernel, const Dispatch& dispatch) {
            computer.Run(kernel, dispatch);
        });

        /*
         * Reuse one simple callback with a returned adapter or an explicit ordinal.
         */
        const std::array x{1.0f, 2.0f, 4.0f};
        const auto       twice = computer.MapHost(x, [](auto value) { return value * 2.0f; });
        const auto sum = Computer(backend, device.index_).MapHost(x, twice, [](auto a, auto b) {
            return a + b;
        });
        Require(sum == std::vector<float>({3, 6, 12}), "Map results");
        /*
         * Keep all reads ahead of the result stores, including aliases and
         * permutations. The callback runs once even with three inputs.
         */
        unsigned recordings = 0;
        const auto [velocity, position] =
            computer.MapHost(x, std::span{twice}, x, [&](auto p, auto v, auto a) {
                ++recordings;
                const auto next = v + a;
                return std::array{next, p + next};
            });
        Require(
            recordings == 1 && velocity == sum && position == std::vector<float>({4, 8, 16}),
            "Multi-output Map snapshots");

        /*
         * Exercise the concise in-place launch using the same target and input as Map.
         */
        auto scaled = x;
        computer.Run(Scale(), {scaled}, {2.0f});
        Require(std::ranges::equal(scaled, twice), "Explicit kernel and Map disagree");

        /*
         * A copied executor may reuse the program but must always rebind the arrays
         * and parameters, including when returning to a previous literal.
         */
        const Computer       copy = computer;
        std::array<float, 2> changed{5, 6};
        copy.Run(Scale(), {changed}, {3});
        Require(changed == std::array{15.0f, 18.0f}, "Cached arguments leaked between launches");
        for (const auto factor : {2.0f, 3.0f, 2.0f}) {
            const auto result = copy.MapHost(changed, [&](auto value) { return value * factor; });
            Require(
                result[0] == 15.0f * factor && result[1] == 18.0f * factor,
                "Stale compiled literal");
        }
        EndComparison();
    }
    Reject([&] {
        const std::array x{1.0f};
        (void)MapHost(x, [](auto v) { return v; }, {backend, 999999u});
    });
}

/**
 * @brief Check program reuse, key separation, capacity and failed compilation recovery.
 * @throws std::runtime_error When the device-local cache violates its contract.
 */
void TestCache() {
    /*
     * Treat each compilation as a unique native handle. Input data, names
     * and storage addresses must not determine graph identity.
     */
    Detail::ProgramCache<int> cache, other;
    int                       calls   = 0;
    const auto                compile = [&] { return ++calls; };
    const auto                graph   = [](float factor, std::string_view name) {
        return Kernel([&] {
            const auto x = Buffer(name);
            const auto i = Tid();
            x.Store(i, x[i] * factor);
        });
    };
    const auto original = Kernel([] {
        const auto x = Buffer("data");
        const auto i = Tid();
        x.Store(i, x[i] * 0.f);
    });
    Require(cache.Get(original, compile) == 1, "First compilation");
    Require(cache.Get(graph(0, "other"), compile) == 1, "Equivalent graph missed cache");
    Require(other.Get(original, compile) == 2, "Programs escaped their device");

    /*
     * Failed misses must not occupy a slot. Keep the original graph hot while
     * inserting more than eight distinct literals into the first context.
     */
    Reject([&] {
        (void)cache.Get(
            graph(1, "data"), []() -> int { throw std::logic_error("Compile failed"); });
    });
    for (int i = 1; i <= 10; ++i) {
        Require(cache.Get(graph(float(i), "data"), compile) == i + 2, "Incorrect program identity");
        Require(cache.Get(original, compile) == 1, "Lost most recently used program");
    }
    Require(cache.Get(graph(1, "data"), compile) == 13, "Stale cache entry survived eviction");
}

/**
 * @brief Ensure invalid graphs fail before execution.
 * @throws std::runtime_error On missing diagnostics or extension projections.
 */
void TestValidation() {
    Reject([] { (void)Tid(); });
    Reject([] { (void)Kernel([] {}); });

    /*
     * A move-only capture is borrowed exactly once. Even a failed nested
     * recording must restore the outer scope before its first store.
     */
    unsigned     recordings = 0;
    const Kernel direct([gain = std::make_unique<float>(2.f), &recordings] {
        ++recordings;
        const auto values = Buffer("values");
        Reject([] { (void)Kernel([] { throw std::logic_error("Nested builder failed"); }); });
        values.Store(Tid(), values[Tid()] * *gain);
    });
    const auto   host = Kernel([] { Buffer("out").Store(Tid(), Constant(1)); }, MathMode::WARP_CPU);
    Require(
        direct.Math() == MathMode::PORTABLE && host.Math() == MathMode::WARP_CPU,
        "Kernel lost its arithmetic contract");

    /*
     * Reject invalid shapes, writable broadcast and overlapping physical ranges.
     * No invalid dispatch may modify a caller buffer.
     */
    std::array<float, 6> pool{1, 2, 3, 4, 5, 6};
    const auto           before = pool;
    const auto           view   = View(pool, {2, 3});
    const Computer       cpu(Backend::CPU);
    std::array           data{1.f, -3.f, 0.25f};
    cpu.Run(direct, data);
    const auto copy = direct;
    cpu.Run(copy, data);
    Require(
        recordings == 1 && data == std::array{4.f, -12.f, 1.f},
        "Kernel copy or launch recorded the graph again");
    Reject([&] { (void)View(pool, {2, 2}); });
    Reject([&] { (void)View(pool, {1, 1, 1, 1, 6}); });
    Reject([&] { (void)view.Transpose(0, 2); });
    Reject([&] { (void)view.Transpose().Reshape({6}); });
    Reject([&] { (void)view.Slice(1, 0, 2, UINT32_MAX); });
    Reject([&] { (void)view.Slice(1, 0, 1, 0); });
    Reject([&] { (void)view.Broadcast(1, 4); });
    Reject([&] { cpu.Run(Scale(), {view.Slice(0, 0, 1).Broadcast(0, 2)}, {2}); });
    Reject([&] { cpu.Run(ViewProduct(), {view, view, view}); });
    /*
     * Keep a visible store in every invalid graph so an empty program
     * cannot accidentally satisfy the rejection check.
     */
    const auto rejectScalar = [](const auto& expression) {
        Reject([&] {
            (void)Kernel([&] {
                Buffer("result").Store(Tid(), Constant(1));
                expression();
            });
        });
    };
    rejectScalar([] { (void)Vec({Float64(1), Constant(1)}); });
    rejectScalar([] { (void)Vec({Constant(1), Float64(1)}); });
    rejectScalar([] { (void)(Vec(3, Float64(1)) * Constant(2)); });
    rejectScalar([] { (void)(Vec(3, Float64(1)) * Float16(2)); });
    rejectScalar([] { (void)Grad(Vec(3, Float64(1)), Float64(1), Vec(3, Constant(1))); });
    rejectScalar([] { (void)Grad(Float64(1), Float64(1), Constant(1)); });
    rejectScalar([] { (void)Grad(Constant(1), Constant(1), Float64(1)); });
    rejectScalar([] { (void)(Float64(1) + Constant(1)); });
    rejectScalar([] { (void)(Float16(1) * Float64(1)); });
    rejectScalar([] { (void)AsFloat64(UInt(1), Constant(1)); });
    rejectScalar([] { (void)Bits64(Local(Float64(1))); });
    rejectScalar([] { (void)Sin(Float64(1)); });
    rejectScalar([] { Local(Float64(1)).Set(Float16(1)); });
    rejectScalar([] { (void)Select(Tid() < UInt(1), Float64(1), Float16(2)); });
    rejectScalar([] { (void)Grad(Float16(1), Float16(1), BFloat16(1)); });
    rejectScalar([] { (void)Grad(BFloat16(1), BFloat16(1), Constant(1)); });
    rejectScalar([] { (void)Grad(Constant(1), Constant(1), Float16(1)); });
    rejectScalar([] { (void)Grad(Vec(2, Float16(1)), Float16(1), Vec(2, Constant(1))); });
    rejectScalar([] { (void)Grad(Float16(1), Local(Float16(2))); });
    rejectScalar([] {
        const auto x = Float16(1), y = Local(x);
        (void)Grad(y.Get() * x, x);
    });
    rejectScalar([] { (void)(Float16(1) + BFloat16(1)); });
    rejectScalar([] { (void)(Float16(1) * Constant(1)); });
    rejectScalar([] { (void)Bits16(Constant(1)); });
    rejectScalar([] { (void)AsBFloat16(Constant(1)); });
    rejectScalar([] { (void)AsUInt(Float16(1)); });
    rejectScalar([] { (void)Float(Local(Float16(1))); });
    rejectScalar([] { Local(Float16(1)).Set(BFloat16(1)); });
    rejectScalar([] { (void)Select(Tid() < UInt(1), Float16(1), BFloat16(2)); });
    rejectScalar([] { (void)Select(Float16(1), Float16(1), Float16(2)); });
    rejectScalar([] { (void)(BFloat16(1) << UInt(1)); });
    rejectScalar([] { (void)Vec({Float16(1), Constant(1)}); });
    rejectScalar([] { (void)Vec({Float16(1), BFloat16(1)}); });
    rejectScalar([] { (void)(Vec(2, Float16(1)) * Constant(2)); });
    rejectScalar([] { (void)(Vec(2, Float16(1)) % Vec(2, Constant(1))); });
    Reject([] { (void)Kernel([] { (void)Size(UInt(1)); }); });
    Require(pool == before, "Invalid view wrote to host data");
    Reject([] { (void)Kernel([] { (void)Buffer("x")[UInt(0)]; }); });
    Reject([] { (void)Kernel([] { (void)Input("x")[Constant(0)]; }); });
    Reject([] {
        (void)Kernel([] {
            const auto x = Input("x");
            const auto y = Buffer("y");
            If(Tid() < UInt(3), [&] { y.Store(Tid(), TileSum(x[Tid()])); });
        });
    });
    Reject([] {
        (void)Kernel([] { TileStore(Buffer("y"), TileExtract(Constant(1), Constant(0))); });
    });
    Reject([] {
        (void)Kernel([] {
            const auto x = Input("x")[Tid()];
            /*
             * Scans remain non-differentiable in Warp 1.20.1. An unhandled
             * exchange must still fail instead of dropping the adjoint.
             */
            TileStore(Buffer("y"), Grad(TileScanInclusive(x), x));
        });
    });
    Reject([] { (void)HashGrid(1, 0, 1); });
    Reject([] { (void)HashGrid(UINT32_MAX, UINT32_MAX, UINT32_MAX); });

    /*
     * A rejected rebuild must preserve the previous packed table.
     */
    HashGrid                    grid(2, 2, 2);
    const std::array<Point3, 1> positions{{{1, 2, 3}}};
    grid.Build(positions, 1);
    const auto snapshot = std::vector<std::uint32_t>(grid.Words().begin(), grid.Words().end());
    Reject([&] { grid.Build(positions, 0); });
    Reject([&] { grid.Build(positions, 1, std::array{0, 1}); });
    Reject([&] { grid.Build(std::array<Point3, 1>{{{NAN, 0, 0}}}, 1); });
    Require(std::ranges::equal(snapshot, grid.Words()), "Grid rebuild lost previous data");
    Reject([] { (void)Kernel([] { Input("x").Store(Tid(), Constant(1.0f)); }); });
    Reject([] {
        (void)Kernel([] {
            (void)Input("x");
            (void)Param("x");
        });
    });
    Reject([] {
        (void)Kernel([] {
            const auto y = Buffer("y");
            auto       x = Constant(0);
            If(x < 1.0f, [&] { x = Constant(1); });
            y.Store(Tid(), x);
        });
    });
    Reject([] {
        (void)Kernel([] {
            const auto id = Tid();
            (void)Kernel([&] { Buffer("x").Store(id, Constant(2)); });
        });
    });

    /*
     * One logical query returns several typed projections. Lowering must
     * diagnose missing implementations rather than emitting dummy values.
     */
    const auto query = Kernel([] {
        const auto     out = Buffer("distance");
        const auto     ray = Input("ray");
        const Operator op{
            "query", {"input<f32>"},
             {"bool", "f32"},
             Effect::READ
        };
        const auto hit = Call(op, std::array{ray});
        If(hit[0], [&] { out.Store(Tid(), hit[1]); });
    });
    Require(query.Extensions().size() == 1, "extension");
    Reject([&] { (void)LevelZero::Generate(query); });
    Reject([&] { (void)OpenCl::Generate(query); });
    Reject([&] { (void)Hip::Generate(query); });
    Reject([&] { (void)Vulkan::Generate(query); });
    Reject([&] { (void)WebGpu::Generate(query); });
    Reject([&] { Cpu::Run(query, {}); });
}

}

/**
 * @brief Run portable checks and optional device comparisons.
 * @return Zero on success and nonzero on the first failed check.
 */
int main() {
    try {
        /*
         * The opt-in stress run has a separate success marker. Its
         * larger per-device traces cannot certify the normal smoke suite.
         */
        std::vector<std::uint32_t> reference;
        const auto*                stress      = std::getenv("PARALLIX_WARP_STRESS");
        std::size_t                differences = 0;

        /*
         * A pipe saves hundreds of megabytes of temporary disk space.
         * Retain its contents once for deterministic replay across devices.
         * The regular file path continues to read one batch at a time.
         */
        std::istringstream memory;
        std::ifstream      file;
        const bool         fromPipe = stress && std::string_view(stress) == "-";
        if (fromPipe) {
            std::string             data;
            std::array<char, 65536> block{};
            while (std::cin.read(block.data(), block.size()) || std::cin.gcount()) {
                if (data.size() + std::cin.gcount() > 324000020u) {
                    throw std::runtime_error("Oversized Warp stress stream");
                }
                data.append(block.data(), std::cin.gcount());
            }
            if (!std::cin.eof()) {
                throw std::runtime_error("Failed to read Warp stress stream");
            }
            memory.str(std::move(data));
        } else if (stress) {
            file.open(stress, std::ios::binary);
        }

        const auto run = [&](Backend backend) {
            if (!stress) {
                TestDevices(backend);
                return;
            }
            const auto devices = Devices(backend);
            Require(!devices.empty(), "Requested stress backend has no adapters");
            for (const auto& device : devices) {
                std::istream& input = fromPipe ? static_cast<std::istream&>(memory) : file;
                input.clear();
                input.seekg(0);
                differences += TestWarpStress(Computer(device), input, reference);
            }
        };
        /*
         * A sweep uses all discovered adapters. Explicit requests still
         * require a working device even when discovery found none. Tensor
         * devices run their own reference workload only in the normal suite.
         */
        run(Backend::CPU);
        /*
         * Only a clean Warp CPU comparison can serve as a device reference.
         * Leave the full word count in the log on a failing CPU run.
         */
        if (stress && differences) {
            std::cout << "Warp stress mismatched words " << differences << '\n';
            return 1;
        }
        const bool sweep = std::getenv("PARALLIX_TEST_ALL") != nullptr;
        const auto test  = [&](Backend backend, const char* flag) {
            const bool dedicated = IsTensorBackend(backend);
            const bool requested = std::getenv(flag) != nullptr;
            if (stress && dedicated && !requested) {
                return;
            }
            if (!requested && (!(sweep || (backend == Backend::CPU_JIT &&
                                           !std::getenv("PARALLIX_TEST_CPU_ONLY"))) ||
                               Devices(backend).empty())) {
                return;
            }
            if (dedicated) {
                TestTensorDevices(backend);
            } else {
                run(backend);
            }
        };
        test(Backend::CPU_JIT, "PARALLIX_TEST_CPU_JIT");
        test(Backend::CPP_JIT_LLVM, "PARALLIX_TEST_CPP_JIT_LLVM");
        test(Backend::DIRECTX_12, "PARALLIX_TEST_DIRECTX_12");
        test(Backend::CUDA, "PARALLIX_TEST_CUDA");
        test(Backend::OPENCL, "PARALLIX_TEST_OPENCL");
        test(Backend::LEVEL_ZERO, "PARALLIX_TEST_LEVEL_ZERO");
        test(Backend::HIP, "PARALLIX_TEST_HIP");
        test(Backend::METAL, "PARALLIX_TEST_METAL");
        test(Backend::WEBGPU, "PARALLIX_TEST_WEBGPU");
        test(Backend::VULKAN, "PARALLIX_TEST_VULKAN");
        test(Backend::OPENVINO, "PARALLIX_TEST_OPENVINO");
        test(Backend::CORE_ML, "PARALLIX_TEST_CORE_ML");
        test(Backend::MPS_GRAPH, "PARALLIX_TEST_MPS_GRAPH");
        test(Backend::BNNS, "PARALLIX_TEST_BNNS");
        if (stress) {
            std::cout << "Warp stress mismatched words " << differences << '\n';
            return differences ? 1 : 0;
        }
        TestValidation();
        VerifyCode(Detail::Recording::LowerViews(Dense(5, 3, true)), "dense");
        TestCache();
        TestWarp();
        TestExpressions();
        TestContracts();
        VerifyCode(Detail::Recording::LowerViews(ViewProduct()), "view-product");
        VerifyCode(Detail::Recording::LowerViews(RayBatch()), "ray-batch");
        VerifyCode(Detail::Recording::LowerViews(Lookup()), "lookup");
        const std::array<Triangle, 3> buildFaces{};
        const DeviceBvh               tree(buildFaces);
        std::size_t                   stage = 0;
        for (const auto& kernel : tree.Stages()) {
            VerifyCode(kernel, "bvh-build-" + std::to_string(stage++));
        }
        VerifyCode(DeviceTrace(tree), "bvh-query");
        VerifyCode(Detail::Recording::LowerViews(SignedDistance()), "signed-distance");
        VerifyCode(IndexedProbe(), "indexed-probe");
        std::array<float, 12>              points{}, velocities{};
        const std::array<std::uint32_t, 6> topology{2, 0, 1, 1, 3, 2};
        const DeviceBvh indexed(View(points, {4, 3}), topology, View(velocities, {4, 3}));
        VerifyCode(Detail::Recording::LowerViews(indexed.Stages()[0]), "indexed-range");
        VerifyCode(indexed.Stages()[1], "indexed-keys");
        VerifyCode(indexed.Stages()[3], "indexed-leaves");
        VerifyCode(IndexedProbe(&indexed), "indexed-query");
        std::size_t tileId     = 0;
        unsigned    geometryId = 0;
        for (const auto& probe : GeometryProbes()) {
            VerifyCode(
                Detail::Recording::LowerViews(probe), "geometry-" + std::to_string(geometryId++));
        }
        unsigned tiledQueryId = 0, volumeId = 0;
        for (const auto& probe : TiledQueryProbes()) {
            VerifyCode(probe, "tiled-query-" + std::to_string(tiledQueryId++));
        }
        for (const auto& probe : VolumeProbes()) {
            VerifyCode(
                Detail::Recording::LowerViews(probe), "volume-" + std::to_string(volumeId++));
        }
        for (const auto& probe : TileProbes()) {
            VerifyCode(probe, "tiles-" + std::to_string(tileId++));
        }
        const auto verifyPrograms = [&](std::string_view           name,
                                        const std::vector<Kernel>& programs) {
            unsigned i = 0;
            for (const auto& program : programs) {
                VerifyCode(program, std::string(name) + "-" + std::to_string(i++));
            }
        };
        verifyPrograms("arrays", ArrayProbes());
        verifyPrograms("textures", TextureProbes());
        verifyPrograms("diagnostics", DiagnosticProbes());
        verifyPrograms("decompose", DecompositionProbes());
        verifyPrograms("linear", LinearProbes());
        verifyPrograms("rigid", RigidProbes());
        verifyPrograms("integer", IntegerProbes());
        verifyPrograms("vector-integer", IntegerVectorProbes());
        verifyPrograms("integer-adjoint", IntegerAdjointProbes());
        verifyPrograms("float-scalar", FloatScalarProbes());
        verifyPrograms("double", DoubleProbes());
        verifyPrograms("vector-float", FloatVectorProbes());
        verifyPrograms("shaped", ShapedProbes());
        verifyPrograms("typed-atomic", AtomicProbes());
        verifyPrograms("fabric", FabricProbes());
        VerifyCode(Detail::Recording::LowerViews(ComboProbe()), "combo");
        VerifyCode(FeedbackProbe(3986876783u), "feedback");
        verifyPrograms("tile-view", TileViewProbes());
        verifyPrograms("tile-write", TileWriteProbes());
        verifyPrograms("tile-stack", TileStackProbes());
        verifyPrograms("tile-factor", TileFactorProbes());
        verifyPrograms("tile-fft", TileFftProbes());
        verifyPrograms("random-extra", RandomExtraProbes());
        VerifyCode(Detail::Recording::LowerViews(TileEdges()), "tile-edges");
        VerifyCode(Detail::Recording::MaskTail(TileTail()), "tile-tail");
        VerifyCode(Algebra(), "algebra");
        VerifyCode(Sampling(), "sampling");
        VerifyCode(MeshContacts(), "contacts");
        VerifyCode(GridProbe(), "hash-grid");
        VerifyCode(Tickets(), "atomics");
        VerifyCode(Rigid(), "rigid");
        VerifyCode(MatrixError(), "matrix");
        VerifyCode(Trace(), "trace");
        VerifyCode(Overlaps(), "overlaps");
        VerifyCode(RandomSamples(), "random");
        VerifyCode(Domain(), "domain");
        VerifyCode(ScalarCases(), "scalar");
        VerifyCode(Integrate(), "integration");
        VerifyCode(Geometry(), "geometry");
        VerifyCode(Reduce(), "reduction");
        if (!ComparisonsPassed()) {
            std::cout << "Parallix bit comparison failed\n";
            return 1;
        }
        std::cout << "Parallix checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
