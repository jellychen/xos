/**
 * @file execute.cc
 * @brief Interpret an element kernel on disjoint CPU ranges without a JIT.
 */

#include "execute.h"

#include "../../core/host-angle.h"
#include "../../core/host-double.h"
#include "../../core/host-gaussian.h"
#include "../../core/diagnostic-output.h"
#include "../../core/host-breakpoint.h"
#include "../../core/nodes/atomic.h"
#include "../../core/ir/recording.h"
#include "../../core/view-layout.h"

#include <atomic>
#include <algorithm>
#include <bit>
#include <cmath>
#include <exception>
#include <optional>
#include <stdexcept>
#include <thread>

namespace XOS::Parallix::Cpu {

namespace {
/**
 * @brief Map a valid flat logical index to the backing span.
 * @param layout Validated descriptor.
 * @param index In-range logical element.
 * @return Physical offset in elements.
 */
std::uint32_t Address(const Detail::ViewLayout& layout, std::uint32_t index) noexcept {
    if (!layout[Detail::kViewStrided]) {
        return index;
    }

    /*
     * Unsigned wrap implements reversed axes identically to device code.
     */
    auto offset = layout[Detail::kViewOrigin];
    for (auto n = layout[Detail::kViewRank]; n > 1; --n) {
        const auto extent = layout[Detail::kViewExtent + n - 1];
        offset += (index % extent) * layout[Detail::kViewStride + n - 1];
        index /= extent;
    }
    return offset + index * layout[Detail::kViewStride];
}

/**
 * @brief Interpret one lane in statement order using worker-owned registers.
 * @param kernel Checked scalar program.
 * @param dispatch Validated host arguments.
 * @param layouts Array descriptors shared by all workers.
 * @param lane Exclusive output element.
 * @param values Scratch for float snapshots and predicates.
 * @param indices Exact integer registers for induction variables.
 */
void Evaluate(
    const Kernel&                       kernel,
    const Dispatch&                     dispatch,
    std::span<const Detail::ViewLayout> layouts,
    std::uint32_t                       lane,
    std::span<float>                    values,
    std::span<std::uint32_t>            indices) noexcept {
    /*
     * Only structured edges may change the program counter. One instruction
     * represents each value, so subsequent writes never invalidate a load.
     */
    const auto nodes = kernel.Nodes();
    for (std::size_t pc = 0; pc < nodes.size(); ++pc) {
        const auto& node    = nodes[pc];
        const auto& args    = node.inputs_;
        auto&       value   = values[pc];
        const auto  operand = [&](std::size_t i) { return values[args[i]]; };
        /*
         * Most arithmetic never takes this branch. Native NaN propagation
         * can depend on operand allocation, so resolve ties explicitly.
         */
        const auto arithmetic = [&](float result) {
            if (std::isnan(result) && node.nan_inputs_) [[unlikely]] {
                /*
                 * On Warp CPU a signaling NaN takes precedence over a
                 * quiet NaN. Within each class prefer the first operand.
                 */
                const auto left  = std::bit_cast<std::uint32_t>(operand(0)) & 0x7fffffffu;
                const auto right = std::bit_cast<std::uint32_t>(operand(1));
                if (left >= 0x7fc00000u && (right & 0x7fffffffu) - 0x7f800001u < 0x003fffffu) {
                    return std::bit_cast<float>(right | 0x00400000u);
                }
                for (std::size_t j = 0; j < 2; ++j) {
                    if (std::isnan(operand(j))) {
                        return std::bit_cast<float>(
                            std::bit_cast<std::uint32_t>(operand(j)) | 0x00400000u);
                    }
                }
            }
            return result;
        };

        /*
         * The integer bank carries exact IDs and addresses independently of
         * floating values. The graph has already checked all operand kinds.
         */
        auto&      word = indices[pc];
        const auto bits = [&](std::size_t slot) { return indices[args[slot]]; };
        if (node.type_ == "u32" || node.type_ == "local<u32>") {
            switch (node.op_) {
            case Op::UINT: word = static_cast<std::uint32_t>(node.data_); continue;
            case Op::PADDED_EXTENT:
            case Op::EXTENT:
                word = node.data_ < dispatch.shape_.size()
                           ? dispatch.shape_[node.data_]
                           : (node.data_ == 0 ? dispatch.count_ : 1);
                continue;
            case Op::TABLE_SIZE:
                word = static_cast<std::uint32_t>(dispatch.tables_[node.data_].size());
                continue;
            case Op::READ_WORD: {
                const auto data = dispatch.tables_[node.data_];
                word            = bits(1) < data.size() ? data[bits(1)] : 0;
                continue;
            }
            case Op::LOCAL:
            case Op::GET:     word = bits(0); continue;
            case Op::SELECT:  word = operand(0) != 0 ? bits(1) : bits(2); continue;
            case Op::ADD:     word = bits(0) + bits(1); continue;
            case Op::SUB:     word = bits(0) - bits(1); continue;
            case Op::MUL:     word = bits(0) * bits(1); continue;
            case Op::DIV:     word = bits(1) ? bits(0) / bits(1) : 0; continue;
            case Op::REM:     word = bits(1) ? bits(0) % bits(1) : 0; continue;
            case Op::BIT_AND: word = bits(0) & bits(1); continue;
            case Op::BIT_OR:  word = bits(0) | bits(1); continue;
            case Op::BIT_XOR: word = bits(0) ^ bits(1); continue;
            case Op::SHL:     word = bits(0) << (bits(1) & 31u); continue;
            case Op::SHR:     word = bits(0) >> (bits(1) & 31u); continue;
            default:          break;
            }
        }
        switch (node.op_) {
        case Op::BREAKPOINT:   Detail::HostBreakpoint(); break;
        case Op::BUFFER:
        case Op::INPUT:        break;
        case Op::TABLE:        break;
        case Op::ARRAY_FIELD:
        case Op::ARRAY_EXTENT: {
            const auto offset =
                node.op_ == Op::ARRAY_EXTENT ? Detail::kViewExtent + node.data_ : node.data_;
            word = layouts[nodes[args[0]].data_][offset];
            break;
        }
        case Op::TO_UINT:     word = static_cast<std::uint32_t>(operand(0)); break;
        case Op::AS_UINT:     word = std::bit_cast<std::uint32_t>(operand(0)); break;
        case Op::ATOMIC_LOAD: {
            const auto                     binding = nodes[args[0]].data_;
            std::atomic_ref<std::uint32_t> address(dispatch.atomics_[binding][bits(1)]);
            word = address.load(std::memory_order_relaxed);
            break;
        }
        case Op::AS_FLOAT:      value = std::bit_cast<float>(bits(0)); break;
        case Op::UINT:
        case Op::EXTENT:
        case Op::PADDED_EXTENT:
        case Op::READ_WORD:
        case Op::TABLE_SIZE:
        case Op::BIT_AND:
        case Op::BIT_OR:
        case Op::BIT_XOR:
        case Op::SHL:
        case Op::SHR:
        case Op::REM:           std::terminate();
        case Op::ATOMIC_BUFFER: break;
        case Op::ATOMIC:        {
            /*
             * Use native fetch operations on contended counters. C++20 needs
             * a compare-exchange loop only for unsigned minimum and maximum.
             */
            const auto                     binding = nodes[args[0]].data_;
            std::atomic_ref<std::uint32_t> address(dispatch.atomics_[binding][bits(1)]);
            constexpr auto                 kOrder      = std::memory_order_relaxed;
            const auto                     operandWord = bits(2);
            const auto                     operation   = static_cast<AtomicOp>(node.data_);
            switch (operation) {
            case AtomicOp::ADD:      word = address.fetch_add(operandWord, kOrder); break;
            case AtomicOp::SUB:      word = address.fetch_sub(operandWord, kOrder); break;
            case AtomicOp::AND:      word = address.fetch_and(operandWord, kOrder); break;
            case AtomicOp::OR:       word = address.fetch_or(operandWord, kOrder); break;
            case AtomicOp::XOR:      word = address.fetch_xor(operandWord, kOrder); break;
            case AtomicOp::EXCHANGE: word = address.exchange(operandWord, kOrder); break;
            case AtomicOp::CAS:
                word = operandWord;
                address.compare_exchange_strong(word, bits(3), kOrder);
                break;
            case AtomicOp::MIN:
            case AtomicOp::MAX:
                word = address.load(kOrder);
                for (;;) {
                    const auto next = operation == AtomicOp::MIN ? std::min(word, operandWord)
                                                                 : std::max(word, operandWord);
                    if (address.compare_exchange_weak(word, next, kOrder)) {
                        break;
                    }
                }
                break;
            }
            break;
        }
        case Op::GROUP_LOAD:
        case Op::GROUP_STORE:
        case Op::GROUP_BARRIER:
        case Op::EXCHANGE:      std::terminate();
        case Op::SPILL:         indices[nodes.size() + node.data_ + bits(0)] = bits(1); break;
        case Op::RELOAD:        word = indices[nodes.size() + node.data_ + bits(0)]; break;
        case Op::TID:           indices[pc] = lane; break;
        case Op::COUNT:         indices[pc] = dispatch.count_; break;
        case Op::CAST:          value = static_cast<float>(indices[args[0]]); break;
        case Op::LITERAL:
            value = std::bit_cast<float>(static_cast<std::uint32_t>(node.data_));
            break;
        case Op::PARAM: value = dispatch.parameters_[node.data_]; break;
        case Op::LOAD:  {
            const auto slot  = nodes[args[0]].data_;
            const auto index = bits(1);
            if (dispatch.views_.empty()) {
                value = dispatch.buffers_[slot][index];
            } else {
                const auto& view = dispatch.views_[slot];
                value = index < view.Size() ? view.Storage()[Address(layouts[slot], index)] : 0.0f;
            }
            break;
        }
        case Op::STORE: {
            const auto slot = nodes[args[0]].data_;
            if (dispatch.views_.empty()) {
                dispatch.buffers_[slot][bits(1)] = operand(2);
            } else {
                dispatch.views_[slot].Storage()[Address(layouts[slot], bits(1))] = operand(2);
            }
            break;
        }
        case Op::ADD:  value = arithmetic(operand(0) + operand(1)); break;
        case Op::SUB:  value = arithmetic(operand(0) - operand(1)); break;
        case Op::MUL:  value = arithmetic(operand(0) * operand(1)); break;
        case Op::FMA:  value = std::fma(operand(0), operand(1), operand(2)); break;
        case Op::DIV:  value = arithmetic(operand(0) / operand(1)); break;
        case Op::NEG:  value = -operand(0); break;
        case Op::ABS:  value = std::abs(operand(0)); break;
        case Op::SQRT: value = std::sqrt(operand(0)); break;
        case Op::SIN:
            value = node.data_ == Detail::kPairedAngle ? Detail::HostAngle(operand(0))[1]
                                                       : std::sin(operand(0));
            break;
        case Op::COS: {
            if (node.data_ != Detail::kPairedAngle) {
                value = std::cos(operand(0));
                break;
            }
            /*
             * Adjacent projections of the same node share one reduction.
             * Graph rewrites may leave just one projection in use.
             */
            const auto pair = Detail::HostAngle(operand(0));
            value           = pair[0];
            if (pc + 1 < nodes.size() && nodes[pc + 1].op_ == Op::SIN &&
                nodes[pc + 1].data_ == Detail::kPairedAngle &&
                nodes[pc + 1].inputs_[0] == args[0]) {
                values[++pc] = pair[1];
            }
            break;
        }
        case Op::TRUNC:   value = std::trunc(operand(0)); break;
        case Op::FLOOR:   value = std::floor(operand(0)); break;
        case Op::CEIL:    value = std::ceil(operand(0)); break;
        case Op::TAN:     value = std::tan(operand(0)); break;
        case Op::ASIN:    value = std::asin(operand(0)); break;
        case Op::ACOS:    value = std::acos(operand(0)); break;
        case Op::ATAN:    value = std::atan(operand(0)); break;
        case Op::SINH:    value = std::sinh(operand(0)); break;
        case Op::COSH:    value = std::cosh(operand(0)); break;
        case Op::TANH:    value = std::tanh(operand(0)); break;
        case Op::ATAN2:   value = std::atan2(operand(0), operand(1)); break;
        case Op::LOG10:   value = std::log10(operand(0)); break;
        case Op::ERF:     value = std::erf(operand(0)); break;
        case Op::ERFC:    value = std::erfc(operand(0)); break;
        case Op::ERFINV:  value = Detail::HostInverseError(operand(0), false); break;
        case Op::ERFCINV: value = Detail::HostInverseError(operand(0), true); break;
        case Op::CBRT:    value = std::cbrt(operand(0)); break;
        case Op::POW:     value = std::pow(operand(0), operand(1)); break;
        case Op::EXP:     value = std::exp(operand(0)); break;
        case Op::LOG:     value = std::log(operand(0)); break;
        case Op::LOG2:    value = std::log2(operand(0)); break;
        case Op::MIN:     value = std::fmin(operand(0), operand(1)); break;
        case Op::MAX:     value = std::fmax(operand(0), operand(1)); break;
        case Op::LT:
            value = nodes[args[0]].type_ == "u32" ? bits(0) < bits(1) : operand(0) < operand(1);
            break;
        case Op::LE:
            value = nodes[args[0]].type_ == "u32" ? bits(0) <= bits(1) : operand(0) <= operand(1);
            break;
        case Op::SELECT: value = operand(0) != 0 ? operand(1) : operand(2); break;
        case Op::GET:
        case Op::LOCAL:  value = operand(0); break;
        case Op::SET:
            if (nodes[args[0]].type_ == "local<u32>") {
                indices[args[0]] = bits(1);
            } else {
                values[args[0]] = operand(1);
            }
            break;
        case Op::IF:
            if (operand(0) == 0) {
                pc = node.data_;
            }
            break;
        case Op::WHILE: break;
        case Op::TEST:
            if (operand(0) == 0) {
                pc = nodes[node.data_].data_;
            }
            break;
        case Op::LOOP:

            /*
             * A lane exists only for nonempty dispatches. Start at zero on
             * entry and jump directly to the body for subsequent iterations.
             */
            indices[pc] = 0;
            break;
        case Op::END:
            if (nodes[node.data_].op_ == Op::WHILE ||
                (nodes[node.data_].op_ == Op::LOOP && ++indices[node.data_] < dispatch.count_)) {
                pc = node.data_;
            }
            break;
        case Op::CALL: {
            /*
             * Host binary64 calls always own the next two u32 projections.
             * Extensions are rejected by CheckSupport before any lane runs.
             */
            const auto packed = [&](std::size_t first) -> std::uint64_t {
                return first < args.size() ? (std::uint64_t{bits(first + 1)} << 32) | bits(first)
                                           : 0;
            };
            const auto result = Detail::HostDouble(packed(0), packed(2), packed(4), node.data_);
            indices[pc + 1]   = static_cast<std::uint32_t>(result);
            indices[pc + 2]   = static_cast<std::uint32_t>(result >> 32);
            pc += 2;
            break;
        }
        case Op::RESOURCE:
        case Op::BLOCK_DIM:
        case Op::RESULT:    std::terminate();
        }
    }
}

}

/**
 * @brief Interpret an element kernel on disjoint CPU ranges without a JIT.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @throws std::invalid_argument For invalid arguments or unlowered operations.
 * @throws std::system_error If a worker cannot be started.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch) {
    CheckSupport(kernel, "CPU", MathMode::WARP_CPU);
    if (!kernel.Diagnostics().empty() && dispatch.atomics_.size() == kernel.Atomics().size()) {
        Computer(Backend::CPU).Run(kernel, dispatch);
        return;
    }
    Detail::ValidateInvocation(kernel, dispatch);
    if (!dispatch.count_) {
        return;
    }

    /*
     * Allocate scratch before starting workers. A small launch stays on the
     * calling thread. Every other range has exactly one owner until join.
     */
    std::vector<Detail::ViewLayout> layouts;
    for (std::size_t i = 0; i < kernel.Buffers().size(); ++i) {
        layouts.push_back(Detail::Describe(dispatch, i));
    }
    std::optional<Kernel> lowered;
    if (kernel.HasCollectives()) {
        if (dispatch.count_ % kernel.BlockSize()) {
            lowered.emplace(Detail::Recording::LowerGroups(Detail::Recording::MaskTail(kernel)));
        } else {
            lowered.emplace(Detail::Recording::LowerGroups(kernel));
        }
    }
    const auto& program = lowered ? *lowered : kernel;
    const auto  count   = Detail::HostWorkItems(kernel, dispatch.count_);

#if defined(__cpp_lib_jthread) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
    constexpr std::size_t kGrain  = 1024;
    const auto            workers = std::min<std::size_t>(
        std::max(1u, std::thread::hardware_concurrency()), 1 + (dispatch.count_ - 1) / kGrain);
#else
    constexpr std::size_t kWorkers = 1;
    const auto            workers  = kWorkers;
#endif
    std::vector<std::vector<float>> values(workers, std::vector<float>(program.Nodes().size()));
    std::vector<std::vector<std::uint32_t>> indices(
        workers, std::vector<std::uint32_t>(program.Nodes().size() + program.ScratchWords()));
    const auto run = [&](std::size_t worker) {
        const auto begin = std::uint64_t(count) * worker / workers;
        const auto end   = std::uint64_t(count) * (worker + 1) / workers;
        for (auto i = begin; i < end; ++i) {
            Evaluate(
                program,
                dispatch,
                layouts,
                static_cast<std::uint32_t>(i),
                values[worker],
                indices[worker]);
        }
    };
#if defined(__cpp_lib_jthread) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
    std::vector<std::jthread> threads;
    for (std::size_t i = 1; i < workers; ++i) {
        threads.emplace_back(run, i);
    }
#endif
    run(0);
}

/**
 * @brief Describe the host interpreter.
 * @return One process-local CPU target.
 */
std::vector<std::string> DeviceNames() {
    return {"Host CPU"};
}

/**
 * @brief Initialize the selected Cpu adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    if (ordinal != 0) {
        throw std::invalid_argument("Invalid CPU ordinal");
    }
    return [](std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
        for (std::uint32_t iteration = 0; iteration < repeats; ++iteration) {
            for (const auto& launch : batch) {
                Run(launch.kernel_, launch.dispatch_);
            }
        }
    };
}

}  // namespace XOS::Parallix::Cpu
