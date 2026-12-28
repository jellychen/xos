/**
 * @file rigid.cc
 * @brief Compare quaternion and rigid pose operations with independent Warp CPU derivatives.
 */

#include "rigid.h"

#include "comparison.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/linear-access.h>
#include <parallix/core/nodes/warp.h>

#include <array>
#include <bit>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Layout shared by the small fixture and the binary stress producer.
 */
struct Layout {
    /**
     * @brief Audit stream name.
     */
    std::string_view label_;

    /**
     * @brief Source scalars per lane.
     */
    unsigned inputs_;

    /**
     * @brief Forward and individual cotangent results per lane.
     */
    unsigned outputs_;
};

/**
 * @brief Shapes emitted by rigid-reference.py in order.
 */
constexpr Layout kLayouts[] = {
    {"rigid.quaternion",  9, 136},
    {  "rigid.rotation",  7,  33},
    { "rigid.transform", 18, 204}
};

/**
 * @brief Append scalar or shaped components to a flat output row.
 * @param row Destination result row.
 * @param value One scalar or shaped output.
 * @throws std::logic_error For invalid handles.
 */
void Append(std::vector<Value>& row, Value value) {
    if (Detail::IsLinear(value)) {
        const auto flat = Components(value);
        row.insert(row.end(), flat.begin(), flat.end());
    } else {
        row.push_back(value);
    }
}

/**
 * @brief Reproduce a Warp Tape seed with the algebraic kind of its output.
 * @param result Differentiated result.
 * @return Scalar, vector, quaternion, transform or matrix seed.
 * @throws std::logic_error For an unexpected result shape.
 */
Value Seed(Value result) {
    const auto x = Constant(0.75f), y = Constant(-1.25f), z = Constant(2.5f), w = Constant(-3.5f);
    if (!Detail::IsLinear(result)) {
        return x;
    }
    switch (Components(result).size()) {
    case 3: return Vec({x, y, z});
    case 4: return Quat(x, y, z, w);
    case 7: return Pose(Vec({x, y, z}), Quat(w, Constant(1), Constant(0.375f), Constant(-0.5f)));
    case 9:
        return Mat({
            {              x,           y,                z},
            {              w, Constant(1), Constant(0.375f)},
            {Constant(-0.5f), Constant(3),     Constant(-2)}
        });
    default: throw std::logic_error("Unexpected rigid seed shape");
    }
}

/**
 * @brief Record every primal first, then differentiate each result independently.
 * @param data Input scalars in fixture order.
 * @return Forward outputs followed by one set of slopes per operator.
 * @throws std::logic_error For invalid overload or gradient binding.
 */
std::vector<Value> Results(std::span<const Value> data) {
    std::vector<Value>                                row;
    std::vector<std::pair<Value, std::vector<Value>>> derivatives;
    const auto call = [&](std::string_view             name,
                          std::initializer_list<Value> args,
                          std::initializer_list<Value> targets = {}) {
        const auto result = Exercised::Apply(name, args);
        Append(row, result);
        if (args.size()) {
            derivatives.emplace_back(result, targets.size() ? targets : args);
        }
    };
    const auto vec  = [&](unsigned i) { return Vec(data.subspan(i, 3)); };
    const auto quat = [&](unsigned i) {
        return Exercised::Apply("quaternion", data.subspan(i, 4));
    };
    const auto pose = [&](unsigned i) {
        return Exercised::Apply("transformation", std::array{vec(i), quat(i + 3)});
    };
    if (data.size() == 9) {
        const auto a = quat(0), b = quat(4), t = data[8];
        call("add", {a, b});
        call("sub", {a, b});
        call("neg", {a});
        call("pos", {a});
        call("mul", {a, b});
        call("mul", {a, t});
        call("mul", {t, a}, {a, t});
        call("div", {a, t});
        call("div", {t, b}, {b, t});
        call("lerp", {a, b, t});
        call("normalize", {a});
        call("quat_inverse", {a});
        call("dot", {a, b});
        call("length", {a});
        call("length_sq", {a});
    } else if (data.size() == 7) {
        const auto q = Quat(vec(0), data[3]), p = vec(4);
        call("quat_rotate", {q, p});
        call("quat_rotate_inv", {q, p});
        call("quat_to_matrix", {q});
    } else {
        const auto a = pose(0), b = pose(7), p = vec(14), t = data[17];
        call("transform_multiply", {a, b});
        call("mul", {a, b});
        call("transform_inverse", {a});
        call("add", {a, b});
        call("sub", {a, b});
        call("mul", {a, t});
        call("mul", {t, a}, {a, t});
        call("lerp", {a, b, t});
        call("transform_point", {a, p});
        call("transform_vector", {a, p});
        call("transform_get_translation", {a});
        call("transform_get_rotation", {a});
        call("transform_identity", {});
    }
    for (const auto& [result, targets] : derivatives) {
        for (auto slope : Gradients(result, targets, Seed(result))) {
            Append(row, slope);
        }
    }
    return row;
}

/**
 * @brief Read either fixture format and count every differing result bit pattern.
 * @param computer Selected device.
 * @param input Text or binary reference stream.
 * @param lanes Number of examples for each group.
 * @param binary Read binary stress format without writing smoke observations.
 * @param seed Input seed for stress diagnostics.
 * @return Count of unequal words.
 * @throws std::runtime_error For malformed input or failed dispatch.
 */
std::size_t
Compare(const Computer& computer, std::istream& input, unsigned lanes, bool binary, unsigned seed) {
    const auto  graphs      = RigidProbes(lanes);
    std::size_t differences = 0, samples = 0;
    for (unsigned group = 0; group < std::size(kLayouts); ++group) {
        const auto [label, stride, count] = kLayouts[group];
        const auto                 width  = stride + count;
        std::vector<std::uint32_t> rows(lanes * width);
        if (binary) {
            std::uint32_t size{};
            if (!input.read(reinterpret_cast<char*>(&size), sizeof(size)) || size != width ||
                !input.read(
                    reinterpret_cast<char*>(rows.data()), rows.size() * sizeof(std::uint32_t))) {
                throw std::runtime_error("Invalid rigid stress block");
            }
        } else {
            for (auto& value : rows) {
                if (!(input >> value)) {
                    throw std::runtime_error("Invalid rigid reference word");
                }
            }
        }
        std::vector<float> data(lanes * stride);
        for (unsigned lane = 0; lane < lanes; ++lane) {
            for (unsigned col = 0; col < stride; ++col) {
                data[lane * stride + col] = std::bit_cast<float>(rows[lane * width + col]);
            }
        }
        std::vector<std::uint32_t> words(lanes * count, UINT32_MAX);
        const std::array           outputs{std::span<std::uint32_t>(words)};
        const std::array           views{View(data)};
        computer.Run(graphs[group], Dispatch{lanes, {}, {}, {}, {}, outputs, views});
        for (unsigned col = 0; col < count; ++col) {
            unsigned failures = 0;
            for (unsigned lane = 0; lane < lanes; ++lane) {
                const auto word     = words[lane * count + col];
                const auto expected = rows[lane * width + stride + col];
                if (!binary) {
                    ObserveWord(label, word);
                }
                if (word != expected && ++failures <= 2) {
                    std::cerr << label << " seed " << seed << " column " << col << " lane " << lane
                              << " Warp 0x" << std::hex << expected << " device 0x" << word
                              << std::dec << '\n';
                }
            }
            differences += failures;
        }
        samples += words.size();
    }
    if (!binary) {
        input >> std::ws;
    }
    if (input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after rigid examples");
    }
    if (binary) {
        const auto& device = computer.Target();
        std::cout << "PARALLIX_WARP_STRESS," << Name(device.backend_) << ',' << device.index_ << ','
                  << seed << ',' << lanes << ',' << samples << ',' << differences << ",rigid\n";
    }
    return differences;
}
}  // namespace

/**
 * @brief Build typed f32 quaternion, rotation and rigid transform probes.
 * @param lanes Number of examples per group.
 * @return Kernels in reference order.
 * @throws std::logic_error For invalid shapes or derivative results.
 */
std::vector<Kernel> RigidProbes(unsigned lanes) {
    if (lanes < 9 || lanes > 65536) {
        throw std::invalid_argument("Invalid rigid sample count");
    }
    std::vector<Kernel> graphs;
    for (const auto& layout : kLayouts) {
        graphs.push_back(Kernel([&] {
            const auto input = Input("input"), out = AtomicBuffer("out", lanes * layout.outputs_);
            std::vector<Value> data;
            for (unsigned i = 0; i < layout.inputs_; ++i) {
                data.push_back(input[Tid() * UInt(layout.inputs_) + UInt(i)]);
            }
            const auto result = Results(data);
            if (result.size() != layout.outputs_) {
                throw std::logic_error("Rigid result layout mismatch");
            }
            for (unsigned i = 0; i < layout.outputs_; ++i) {
                (void)AtomicExchange(
                    out, Tid() * UInt(layout.outputs_) + UInt(i), AsUInt(result[i]));
            }
        }));
    }
    return graphs;
}

/**
 * @brief Compare every forward and gradient word with the compact Warp CPU reference.
 * @param computer Selected device.
 * @throws std::runtime_error For an invalid reference or any differing bits.
 */
void TestRigid(const Computer& computer) {
    std::ifstream input("benchmark/parallix/rigid-reference.txt");
    if (Compare(computer, input, 37, false, 41717)) {
        throw std::runtime_error("Rigid reference mismatch");
    }
}

/**
 * @brief Compare large randomized rigid workloads with independent Warp CPU derivatives.
 * @param computer Selected device.
 * @param input Binary payload after the common stress header.
 * @param seed Input seed for diagnostics.
 * @param lanes Examples per group.
 * @param blocks Number of groups in the stream.
 * @return Number of differing raw words.
 * @throws std::runtime_error For malformed layouts or failed dispatch.
 */
std::size_t TestRigidStress(
    const Computer& computer,
    std::istream&   input,
    std::uint32_t   seed,
    std::uint32_t   lanes,
    std::uint32_t   blocks) {
    if (blocks != std::size(kLayouts)) {
        throw std::runtime_error("Unexpected rigid block count");
    }
    return Compare(computer, input, lanes, true, seed);
}
}  // namespace XOS::Parallix
