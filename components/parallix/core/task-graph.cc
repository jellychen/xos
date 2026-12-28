/**
 * @file task-graph.cc
 * @brief Record and replay ordered kernel launches with named, rebindable resources.
 */

#include "task-graph.h"

#include "computer.h"
#include "invocation.h"
#include "nodes/index.h"
#include "ir/recording.h"
#include "resident-context.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <unordered_set>

namespace XOS::Parallix {

namespace {

/**
 * @brief Own per-task argument lists only during one synchronous replay.
 */
struct Arguments {
    /**
     * @brief Local float arrays ordered by declaration.
     */
    std::vector<std::span<float>> buffers_;

    /**
     * @brief Local array views used instead of flat spans for strided launches.
     */
    std::vector<View> views_;

    /**
     * @brief Local scalar parameters ordered by declaration.
     */
    std::vector<float> parameters_;

    /**
     * @brief Local read-only tables ordered by declaration.
     */
    std::vector<std::span<const std::uint32_t>> tables_;

    /**
     * @brief Local atomic arrays ordered by declaration.
     */
    std::vector<std::span<std::uint32_t>> atomics_;
};

/**
 * @brief Select task-local values from a shared binding list.
 * @param source Graph-wide borrowed arguments.
 * @param indices Global slot per task argument.
 * @return Ordered local bindings. Array data stays borrowed.
 */
template <typename T>
std::vector<T> Gather(std::span<const T> source, const std::vector<std::size_t>& indices) {
    /*
     * Indices are resolved at construction and global counts checked before replay.
     */
    std::vector<T> values;
    values.reserve(indices.size());
    for (auto index : indices) {
        values.push_back(source[index]);
    }
    return values;
}

}

/**
 * @brief Freeze kernels and resolve their binding names in order of first use.
 * @param kernels Nonempty ordered programs copied during construction.
 * @throws std::invalid_argument For unsupported operations or incompatible bindings.
 */
TaskGraph::TaskGraph(std::span<const Kernel> kernels) {
    if (kernels.empty()) {
        throw std::invalid_argument("Expected at least one task");
    }

    /*
     * Names identify resources across tasks. Reject changes of storage class
     * while allowing the same float array to alternate between reads and writes.
     */
    std::unordered_set<std::string> seen;
    const auto                      bind = [&](auto& global, auto names) {
        std::vector<std::size_t> indices;
        for (const auto& name : names) {
            const auto it = std::ranges::find(global, name);
            indices.push_back(static_cast<std::size_t>(it - global.begin()));
            if (it == global.end()) {
                if (!seen.insert(name).second) {
                    throw std::invalid_argument("Incompatible task binding: " + name);
                }
                global.push_back(name);
            }
        }
        return indices;
    };
    steps_.reserve(kernels.size());
    for (const auto& kernel : kernels) {
        CheckSupport(kernel, "TaskGraph", MathMode::WARP_CPU);
        auto& step = steps_.emplace_back(
            Step{
                kernel,
                bind(buffers_, kernel.Buffers()),
                bind(parameters_, kernel.Parameters()),
                bind(tables_, kernel.Tables()),
                bind(atomics_, kernel.Atomics())});

        /*
         * A shared counter cannot change length between launches.
         */
        for (std::size_t i = 0; i < step.atomics_.size(); ++i) {
            const auto slot  = step.atomics_[i];
            const auto count = kernel.AtomicLengths()[i];
            if (slot == lengths_.size()) {
                lengths_.push_back(count);
            } else if (lengths_[slot] != count) {
                throw std::invalid_argument("Inconsistent atomic extent: " + atomics_[slot]);
            }
        }
    }
    fused_ = Fuse(repeats_);
}

/**
 * @brief Freeze kernels and resolve their binding names in order of first use.
 * @param kernels Nonempty ordered programs copied during construction.
 * @throws std::invalid_argument For unsupported operations or incompatible bindings.
 */
TaskGraph::TaskGraph(std::initializer_list<Kernel> kernels)
    : TaskGraph(std::span<const Kernel>(kernels)) {
}

/**
 * @brief Set ordered iterations, rebuilding the per-lane loop only when the count changes.
 * @param count Number of iterations. Zero validates without executing.
 * @throws std::bad_alloc On allocation failure during recording.
 */
void TaskGraph::Repeat(std::uint32_t count) {
    if (count != repeats_) {
        fused_   = Fuse(count);
        repeats_ = count;
    }
}

/**
 * @brief Fuse only straight-line kernels whose array accesses all address the current lane.
 * @param count Iterations to record without barriers between independent lanes.
 * @return A single program preserving binding order, or no program when a boundary is needed.
 * @throws std::bad_alloc On allocation failure during recording.
 */
std::optional<Kernel> TaskGraph::Fuse(std::uint32_t count) const {
    /*
     * Bound register pressure and leave a storage slot for packed arguments.
     * No speculative fusion of arbitrary calls, gathers, effects or regions.
     */
    constexpr std::size_t kMaxNodes   = 256;
    constexpr std::size_t kMaxBuffers = 7;
    if (!count || steps_.empty() || (steps_.size() == 1 && count == 1) ||
        buffers_.size() > kMaxBuffers || !tables_.empty() || !atomics_.empty()) {
        return {};
    }
    std::size_t       nodes = 0;
    std::vector<bool> writes(buffers_.size()), readsInitial(buffers_.size());
    const auto        math  = steps_.front().kernel_.Math();
    const auto        width = steps_.front().kernel_.BlockSize();
    for (const auto& step : steps_) {
        const auto ops = step.kernel_.Nodes();
        nodes += ops.size();
        if (nodes > kMaxNodes || step.kernel_.BlockSize() != width || step.kernel_.Math() != math ||
            step.kernel_.DenseShape() || !step.kernel_.Diagnostics().empty()) {
            return {};
        }
        for (const auto& op : ops) {
            if (op.block_ || op.inputs_.size() > 3) {
                return {};
            }
            switch (op.op_) {
            case Op::TID:
            case Op::COUNT:
            case Op::PARAM:
            case Op::INPUT:
            case Op::BUFFER:
            case Op::UINT:
            case Op::LITERAL:
            case Op::ADD:
            case Op::SUB:
            case Op::MUL:
            case Op::FMA:
            case Op::DIV:
            case Op::NEG:
            case Op::ABS:
            case Op::SELECT:
            case Op::LT:
            case Op::LE:
            case Op::CAST:
            case Op::AS_UINT:
            case Op::AS_FLOAT: break;
            case Op::LOAD:
            case Op::STORE:    {
                if (ops[op.inputs_[1]].op_ != Op::TID) {
                    return {};
                }
                const auto slot = step.buffers_[ops[op.inputs_[0]].data_];
                if (op.op_ == Op::STORE) {
                    writes[slot] = true;
                } else if (!writes[slot]) {
                    readsInitial[slot] = true;
                }
                break;
            }
            default: return {};
            }
        }
    }

    /*
     * A reader sees the last write to its slot. Snapshot each expression
     * before updating loop locals so a later store cannot change a prior load.
     */
    return Kernel(
        [&] {
            const auto         lane = Tid();
            std::vector<Value> params, buffers, state;
            for (const auto& name : parameters_) {
                params.push_back(Param(name));
            }
            for (std::size_t i = 0; i < buffers_.size(); ++i) {
                const auto array   = writes[i] ? Buffer(buffers_[i]) : Input(buffers_[i]);
                const auto initial = readsInitial[i] ? array[lane] : Constant(0.f);
                buffers.push_back(array);
                state.push_back(count > 1 && writes[i] ? Local(initial) : initial);
            }
            const auto record = [&] {
                auto current = state;
                for (std::size_t i = 0; i < current.size(); ++i) {
                    if (count > 1 && writes[i] && readsInitial[i]) {
                        current[i] = state[i].Get();
                    }
                }
                std::vector<Value> values;
                for (const auto& step : steps_) {
                    const auto ops = step.kernel_.Nodes();
                    values.resize(ops.size());
                    for (std::size_t i = 0; i < ops.size(); ++i) {
                        const auto& op = ops[i];
                        switch (op.op_) {
                        case Op::INPUT:
                        case Op::BUFFER: break;
                        case Op::TID:    values[i] = lane; break;
                        case Op::PARAM:  values[i] = params[step.parameters_[op.data_]]; break;
                        case Op::LOAD:
                            values[i] = current[step.buffers_[ops[op.inputs_[0]].data_]];
                            break;
                        case Op::STORE:
                            current[step.buffers_[ops[op.inputs_[0]].data_]] =
                                values[op.inputs_[2]];
                            break;
                        default: {
                            std::array<Value, 3> args{};
                            for (std::size_t j = 0; j < op.inputs_.size(); ++j) {
                                args.at(j) = values[op.inputs_[j]];
                            }
                            values[i] = Detail::Recording::Current().Append(
                                op.op_,
                                op.type_,
                                std::span(args).first(op.inputs_.size()),
                                op.data_);
                        }
                        }
                    }
                }
                for (std::size_t i = 0; i < current.size(); ++i) {
                    if (writes[i]) {
                        if (count == 1) {
                            state[i] = current[i];
                        } else {
                            state[i].Set(current[i]);
                        }
                    }
                }
            };
            if (count == 1) {
                record();
            } else {
                ForRange(UInt(count), [&](Value) { record(); });
            }
            for (std::size_t i = 0; i < state.size(); ++i) {
                if (writes[i]) {
                    buffers[i].Store(lane, count == 1 ? state[i] : state[i].Get());
                }
            }
        },
        width,
        math);
}

/**
 * @brief Omit the final GPU readback of a temporary float or atomic array.
 * @param name Existing binding. Its initial values still matter for partial writes.
 * @throws std::invalid_argument For an unknown or immutable table binding.
 * @details The bound host range has unspecified contents after execution on any backend.
 */
void TaskGraph::Scratch(std::string_view name) {
    if (std::ranges::find(buffers_, name) == buffers_.end() &&
        std::ranges::find(atomics_, name) == atomics_.end()) {
        throw std::invalid_argument("Unknown scratch array");
    }
    if (std::ranges::find(scratch_, name) == scratch_.end()) {
        scratch_.emplace_back(name);
    }
}

/**
 * @brief Validate all mapped arguments before submitting the first task.
 * @param computer Selected execution context.
 * @param dispatch Shared logical domain and bindings in first-use order, borrowed for this call.
 * @throws std::invalid_argument For inconsistent bindings or invalid launch dimensions.
 * @throws std::runtime_error On device failure. Partial results are unspecified.
 */
void TaskGraph::Replay(const Computer& computer, const Dispatch& dispatch) const {
    /*
     * Check graph-wide aliasing even for ranges that never appear together
     * in one task. No captured data pointers survive a replay.
     */
    if (steps_.empty() || parameters_.size() != dispatch.parameters_.size() ||
        tables_.size() != dispatch.tables_.size()) {
        throw std::invalid_argument("Task graph argument count mismatch");
    }
    Detail::ValidateStorage(buffers_, lengths_, dispatch);

    /*
     * Allocate stable per-task lists before creating borrowed dispatch views.
     * Validate later tasks before earlier ones can mutate any caller data.
     */
    std::vector<Arguments> arguments;
    arguments.reserve(steps_.size());
    std::vector<Dispatch> launches;
    launches.reserve(steps_.size());
    for (const auto& step : steps_) {
        const auto& local = arguments.emplace_back(
            Arguments{
                dispatch.views_.empty() ? Gather(dispatch.buffers_, step.buffers_)
                                        : std::vector<std::span<float>>{},
                dispatch.views_.empty() ? std::vector<View>{}
                                        : Gather(dispatch.views_, step.buffers_),
                Gather(dispatch.parameters_, step.parameters_),
                Gather(dispatch.tables_, step.tables_),
                Gather(dispatch.atomics_, step.atomics_)});
        const auto& launch = launches.emplace_back(
            Dispatch{
                dispatch.count_,
                local.buffers_,
                local.parameters_,
                dispatch.shape_,
                local.tables_,
                local.atomics_,
                local.views_});
        Validate(step.kernel_, launch);
    }

    /*
     * Validation above retains every original contract. The fused program
     * uses exactly the global slot order and never elides a visible output.
     */
    if (fused_) {
        const Detail::Invocation launch{*fused_, dispatch, scratch_};
        computer.resident_->submit_({&launch, 1}, 1);
        return;
    }

    /*
     * Submit once so native queues can retain arrays across dependent dispatches.
     */
    std::vector<Detail::Invocation> batch;
    batch.reserve(steps_.size());
    for (std::size_t i = 0; i < steps_.size(); ++i) {
        batch.push_back({steps_[i].kernel_, launches[i], scratch_});
    }
    if (repeats_) {
        computer.resident_->submit_(batch, repeats_);
    }
}

}  // namespace XOS::Parallix
