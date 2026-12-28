/**
 * @file computer.cc
 * @brief Open a device once and route every invocation through its bound executor.
 */

#include "computer.h"

#include "diagnostic-output.h"
#include "dispatch.h"
#include "device-bvh.h"
#include "driver.h"
#include "device-memory.h"
#include "nodes/index.h"
#include "task-graph.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace XOS::Parallix {

namespace {
/**
 * @brief Infer a common launch extent from a nonempty list of arrays.
 * @param buffers Equal-length float arrays.
 * @return Checked logical size.
 * @throws std::invalid_argument For invalid array counts or sizes.
 */
std::uint32_t CountElements(std::span<const std::span<float>> buffers) {
    if (!buffers.size() || buffers.begin()->size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::invalid_argument("Expected at least one array with a 32-bit extent");
    }
    const auto size = static_cast<std::uint32_t>(buffers.begin()->size());
    for (auto buffer : buffers) {
        if (buffer.size() != size) {
            throw std::invalid_argument("Array lengths must match");
        }
    }
    return size;
}
}

/**
 * @brief Initialize a device returned by discovery or chosen explicitly.
 * @param device Backend and adapter ordinal. The display name is informational.
 * @throws std::invalid_argument For an unavailable target.
 * @throws std::runtime_error For driver initialization failure.
 */
Computer::Computer(const Device& device)
    : resident_(std::make_shared<Detail::ResidentContext>()), target_(device) {
    resident_->submit_ = Detail::WithDiagnostics(
        Detail::FindDriver(device.backend_).Open(device.index_, *resident_));
}

/**
 * @brief Initialize an adapter on a selected backend.
 * @param backend Execution API.
 * @param index Backend-local device ordinal, starting at zero.
 * @throws std::invalid_argument For an unavailable target.
 * @throws std::runtime_error For driver initialization failure.
 */
Computer::Computer(Backend backend, std::uint32_t index) : Computer(Device(backend, index)) {
}

/**
 * @brief Inspect the bound device.
 * @return Borrowed selection valid for this computer’s lifetime.
 */
const Device& Computer::Target() const noexcept {
    return target_;
}

/**
 * @brief Run synchronously on a specific backend and ordinal.
 * @param kernel Frozen program.
 * @param dispatch Host bindings borrowed for this call.
 * @throws std::invalid_argument For invalid bindings or target selection.
 * @throws std::runtime_error For compilation or device failure.
 */
void Computer::Run(const Kernel& kernel, const Dispatch& dispatch) const {
    const Detail::Invocation launch{kernel, dispatch};
    resident_->submit_({&launch, 1}, 1);
}

/**
 * @brief Infer the launch size from equal-length arrays.
 * @param kernel Frozen program.
 * @param buffers Borrowed arrays in declaration order.
 * @param parameters Scalar arguments in declaration order.
 * @param tables Read-only word tables, each with an independent extent.
 * @param atomics Writable unsigned arrays for atomic operations.
 * @throws std::invalid_argument For inconsistent inputs or an unavailable target.
 * @throws std::runtime_error For compiler or device failure.
 */
void Computer::Run(
    const Kernel&                                         kernel,
    std::initializer_list<std::span<float>>               buffers,
    std::initializer_list<float>                          parameters,
    std::initializer_list<std::span<const std::uint32_t>> tables,
    std::initializer_list<std::span<std::uint32_t>>       atomics) const {
    Run(kernel, Dispatch{CountElements(buffers), buffers, parameters, {}, tables, atomics});
}

/**
 * @brief Replay an ordered task graph synchronously on the bound device.
 * @param graph Immutable task graph.
 * @param dispatch Shared logical domain and bindings in first-use order, borrowed for this call.
 * @throws std::invalid_argument For inconsistent bindings or invalid launch dimensions.
 * @throws std::runtime_error On device failure. Partial results are unspecified.
 */
void Computer::Run(const TaskGraph& graph, const Dispatch& dispatch) const {
    graph.Replay(*this, dispatch);
}

/**
 * @brief Replay tasks with a shared extent inferred from the first float array.
 * @param graph Immutable task graph.
 * @param buffers Borrowed float arrays in first-use order.
 * @param parameters Borrowed scalar parameters in first-use order.
 * @param tables Borrowed read-only tables in first-use order.
 * @param atomics Borrowed atomic arrays in first-use order.
 * @throws std::invalid_argument For inconsistent bindings or invalid launch dimensions.
 * @throws std::runtime_error On device failure. Partial results are unspecified.
 */
void Computer::Run(
    const TaskGraph&                                      graph,
    std::initializer_list<std::span<float>>               buffers,
    std::initializer_list<float>                          parameters,
    std::initializer_list<std::span<const std::uint32_t>> tables,
    std::initializer_list<std::span<std::uint32_t>>       atomics) const {
    Run(graph, Dispatch{CountElements(buffers), buffers, parameters, {}, tables, atomics});
}

/**
 * @brief Infer the domain from the first writable view or the first input when all are read-only.
 * @param kernel Frozen kernel.
 * @param views Borrowed array views in declaration order.
 * @param parameters Runtime scalar values.
 * @param tables Borrowed word tables.
 * @param atomics Borrowed atomic arrays.
 * @throws std::invalid_argument For inconsistent domains or bindings.
 * @throws std::runtime_error For compilation or execution failure.
 */
void Computer::Run(
    const Kernel&                                         kernel,
    std::initializer_list<View>                           views,
    std::initializer_list<float>                          parameters,
    std::initializer_list<std::span<const std::uint32_t>> tables,
    std::initializer_list<std::span<std::uint32_t>>       atomics) const {
    RunViews(kernel, views, parameters, tables, atomics);
}

/**
 * @brief Infer the domain from the first writable view or the first input when all are read-only.
 * @param graph Frozen task sequence.
 * @param views Borrowed array views in first-use order.
 * @param parameters Runtime scalar values.
 * @param tables Borrowed word tables.
 * @param atomics Borrowed atomic arrays.
 * @throws std::invalid_argument For inconsistent domains or bindings.
 * @throws std::runtime_error For compilation or execution failure.
 */
void Computer::Run(
    const TaskGraph&                                      graph,
    std::initializer_list<View>                           views,
    std::initializer_list<float>                          parameters,
    std::initializer_list<std::span<const std::uint32_t>> tables,
    std::initializer_list<std::span<std::uint32_t>>       atomics) const {
    RunViews(graph, views, parameters, tables, atomics);
}

/**
 * @brief Evaluate an expression on each input element.
 * @param input Borrowed source array.
 * @param expression Called once to record the scalar operation.
 * @return Owned results. Original arrays stay unchanged.
 * @throws std::logic_error For invalid graphs, sizes or device selection.
 * @throws std::runtime_error For backend failures.
 */
std::vector<float> Computer::MapHost(
    std::span<const float>             input,
    const std::function<Value(Value)>& expression) const {
    return Detail::MapExpression(
        *this, std::forward_as_tuple(input, expression), std::make_index_sequence<1>{});
}

/**
 * @brief Evaluate a binary expression on two equal-length arrays.
 * @param left First array.
 * @param right Second array with matching extent.
 * @param expression Called once to record the scalar operation.
 * @return Owned results. Original arrays stay unchanged.
 * @throws std::logic_error For invalid graphs, sizes or device selection.
 * @throws std::runtime_error For backend failures.
 */
std::vector<float> Computer::MapHost(
    std::span<const float>                    left,
    std::span<const float>                    right,
    const std::function<Value(Value, Value)>& expression) const {
    return Detail::MapExpression(
        *this, std::forward_as_tuple(left, right, expression), std::make_index_sequence<2>{});
}

/**
 * @brief Build on this device and explicitly download the packed hierarchy.
 * @param tree Borrowed geometry and build kernels.
 * @return Owned snapshot suitable for host refit or a later launch.
 * @throws std::runtime_error For device failure.
 */
Bvh Computer::BuildBvh(const DeviceBvh& tree) const {
    Bvh result(std::span<const Bounds>{});
    result.words_ = tree.Submit(*this, nullptr, {});
    return result;
}

/**
 * @brief Construct a hierarchy and query it without intermediate host readback.
 * @param tree Device construction plan.
 * @param query Consumer with a tree.Bind() declaration.
 * @param dispatch Query bindings excluding the generated tree.
 * @throws std::invalid_argument For incompatible bindings.
 * @throws std::runtime_error For device failure.
 */
void Computer::Run(const DeviceBvh& tree, const Kernel& query, const Dispatch& dispatch) const {
    (void)tree.Submit(*this, &query, dispatch);
}

/**
 * @brief Build and query a hierarchy with equal-length host bindings.
 * @param tree Device construction plan.
 * @param query Consumer with a tree.Bind() declaration.
 * @param buffers Float arrays in query declaration order.
 * @param parameters Scalar query arguments.
 * @throws std::invalid_argument For incompatible bindings.
 * @throws std::runtime_error For device failure.
 */
void Computer::Run(
    const DeviceBvh&                        tree,
    const Kernel&                           query,
    std::initializer_list<std::span<float>> buffers,
    std::initializer_list<float>            parameters) const {
    Run(tree, query, Dispatch{CountElements(buffers), buffers, parameters});
}

/**
 * @brief Run a borrowed dynamic list of equal-length arrays.
 * @param program Frozen kernel or task sequence.
 * @param buffers Disjoint borrowed spans in binding order.
 * @param parameters Optional scalar arguments.
 * @throws std::invalid_argument For inconsistent bindings.
 * @throws std::runtime_error On execution failure.
 */
void Computer::RunArrays(
    const Kernel&                     program,
    std::span<const std::span<float>> buffers,
    std::span<const float>            parameters) const {
    Run(program, Dispatch{CountElements(buffers), buffers, parameters});
}

/**
 * @brief Run a borrowed dynamic list of equal-length arrays.
 * @param program Frozen kernel or task sequence.
 * @param buffers Disjoint borrowed spans in binding order.
 * @param parameters Optional scalar arguments.
 * @throws std::invalid_argument For inconsistent bindings.
 * @throws std::runtime_error On execution failure.
 */
void Computer::RunArrays(
    const TaskGraph&                  program,
    std::span<const std::span<float>> buffers,
    std::span<const float>            parameters) const {
    Run(program, Dispatch{CountElements(buffers), buffers, parameters});
}

/**
 * @brief Build and query a hierarchy with borrowed array bindings.
 * @param tree Device construction plan.
 * @param query Consumer declaring tree.Bind().
 * @param buffers Equal-length query arrays.
 * @param parameters Scalar query arguments.
 * @throws std::invalid_argument For incompatible bindings.
 * @throws std::runtime_error For device failure.
 */
void Computer::RunArrays(
    const DeviceBvh&                  tree,
    const Kernel&                     query,
    std::span<const std::span<float>> buffers,
    std::span<const float>            parameters) const {
    Run(tree, query, Dispatch{CountElements(buffers), buffers, parameters});
}

/**
 * @brief Select one common domain for host views and resident buffers.
 * @param program Kernel or task graph.
 * @param views Checked array bindings in program order.
 * @param parameters Runtime scalar values.
 * @param tables Borrowed read-only word tables.
 * @param atomics Borrowed atomic storage.
 * @param tree Optional retained hierarchy for a query kernel.
 * @throws std::invalid_argument For an invalid binding.
 * @throws std::runtime_error On execution failure.
 */
template <typename Program>
void Computer::RunViews(
    const Program&                                  program,
    std::span<const View>                           views,
    std::span<const float>                          parameters,
    std::span<const std::span<const std::uint32_t>> tables,
    std::span<const std::span<std::uint32_t>>       atomics,
    const ResidentBvh*                              tree) const {
    if (views.empty() || views.size() != program.Buffers().size()) {
        throw std::invalid_argument("Expected one view per float array");
    }

    /*
     * Inputs may be shorter or longer than the first writable array.
     * A read-only program instead uses its first input as the domain.
     */
    std::size_t slot = 0;
    if constexpr (std::same_as<Program, Kernel>) {
        for (const auto& node : program.Nodes()) {
            if (node.op_ == Op::BUFFER) {
                slot = node.data_;
                break;
            }
        }
    } else {
        for (const auto& step : program.steps_) {
            const auto nodes  = step.kernel_.Nodes();
            const auto output = std::ranges::find(nodes, Op::BUFFER, &Node::op_);
            if (output != nodes.end()) {
                slot = step.buffers_[output->data_];
                break;
            }
        }
    }
    const auto&    domain = views[slot];
    const Dispatch dispatch{domain.Size(), {}, parameters, domain.Shape(), tables, atomics, views};
    if constexpr (std::same_as<Program, Kernel>) {
        if (tree) {
            QueryResident(*tree, program, dispatch);
            return;
        }
    }
    Run(program, dispatch);
}

/**
 * @brief Check whether this computer can retain float arrays across launches.
 * @return True for a backend with native persistent storage.
 */
bool Computer::SupportsDeviceArrays() const noexcept {
    switch (target_.backend_) {
    case Backend::CPU:
    case Backend::CPU_JIT:
    case Backend::CPP_JIT_LLVM: return true;
    default:                    return resident_ && resident_->allocate_;
    }
}

/**
 * @brief Verify allocation ownership and obtain its native metadata.
 * @param array Candidate handle.
 * @return Shared allocation metadata.
 * @throws std::invalid_argument For foreign or moved-from handles.
 */
const Detail::DeviceMemory& Computer::ResolveArray(const DeviceArray& array) const {
    if (!array.memory_ || array.memory_->owner_ != resident_) {
        throw std::invalid_argument("Device array belongs to a different computer");
    }
    return *array.memory_;
}

/**
 * @brief Allocate one resident float range with the backend's native lifetime.
 * @param size Logical element count.
 * @return Newly allocated device range.
 * @throws std::invalid_argument For unsupported targets or sizes.
 * @throws std::runtime_error For native allocation failure.
 */
DeviceArray Computer::AllocateArray(std::size_t size) const {
    if (!SupportsDeviceArrays()) {
        throw std::invalid_argument("Selected backend does not support device arrays");
    }
    return DeviceArray(Detail::DeviceMemory::Allocate(resident_, size));
}

/**
 * @brief Copy a float array into a new resident allocation once.
 * @param values Host data borrowed only during this call.
 * @return A shared handle tied to this computer.
 * @throws std::invalid_argument For unsupported targets or sizes.
 * @throws std::runtime_error On device allocation failure.
 */
DeviceArray Computer::Upload(std::span<const float> values) const {
    auto                  result = AllocateArray(values.size());
    const std::lock_guard lock(resident_->mutex_);
    result.memory_->Write(values);
    return result;
}

/**
 * @brief Allocate zero-initialized resident storage without an input vector.
 * @param size Number of float elements.
 * @return A shared handle tied to this computer.
 * @throws std::invalid_argument For unsupported targets or sizes.
 * @throws std::runtime_error On device allocation failure.
 */
DeviceArray Computer::Zeros(std::size_t size) const {
    auto result = AllocateArray(size);

    /*
     * Avoid a host image for unmapped buffers. Use a normal ordered
     * store kernel for devices without guaranteed zero initialization.
     */
    if (size && !resident_->zero_initialized_) {
        if (result.memory_->elements_.empty()) {
            static const auto kClear = Kernel([] { Buffer("data").Store(Tid(), Constant(0.f)); });
            Run(kClear, result);
        } else {
            std::ranges::fill(result.memory_->elements_, 0.0f);
        }
    }
    return result;
}

/**
 * @brief Replace an existing allocation's contents after prior device uses complete.
 * @param array Resident destination.
 * @param values Equal-length host source.
 * @throws std::invalid_argument For a foreign handle or length mismatch.
 * @throws std::runtime_error On deferred device failure.
 */
void Computer::Write(const DeviceArray& array, std::span<const float> values) const {
    const auto& target = ResolveArray(array);
    if (values.size() != array.Size() || array.view_.HasBroadcast()) {
        throw std::invalid_argument("Invalid device write length or broadcast destination");
    }
    if (!array.CoversStorage()) {
        if (!values.empty()) {
            const auto source = Upload(values);
            resident_->Copy(source.view_, array.view_);
        }
        return;
    }
    const std::lock_guard lock(resident_->mutex_);
    resident_->Retire(true);
    target.Write(values);
}

/**
 * @brief Wait for queued operations and fetch one resident array.
 * @param array Resident source.
 * @return Independent host snapshot.
 * @throws std::invalid_argument For a foreign handle.
 * @throws std::runtime_error On deferred device failure.
 */
std::vector<float> Computer::Read(const DeviceArray& array) const {
    (void)ResolveArray(array);
    return array.Get();
}

/**
 * @brief Copy the current result into existing host storage.
 * @param array Resident source.
 * @param result Equal-length destination.
 * @throws std::invalid_argument For a foreign handle or length mismatch.
 * @throws std::runtime_error On deferred device failure.
 */
void Computer::Read(const DeviceArray& array, std::span<float> result) const {
    (void)ResolveArray(array);
    array.Get(result);
}

/**
 * @brief Complete previously submitted resident work without copying any results.
 * @throws std::runtime_error On deferred device failure.
 */
void Computer::Synchronize() const {
    const std::lock_guard lock(resident_->mutex_);
    resident_->Retire(true);
}

/**
 * @brief Preserve native storage when preparing checked per-kernel views.
 * @param program Kernel or ordered graph.
 * @param arrays Handles from this context.
 * @param parameters Runtime scalar values.
 * @param tree Optional retained hierarchy for a query kernel.
 * @throws std::invalid_argument For invalid arguments or ownership.
 * @throws std::runtime_error On device failure.
 */
template <typename Program>
void Computer::RunResident(
    const Program&               program,
    std::span<const DeviceArray> arrays,
    std::span<const float>       parameters,
    const ResidentBvh*           tree) const {
    if (arrays.empty() || arrays.size() != program.Buffers().size()) {
        throw std::invalid_argument("Expected one device array per float binding");
    }
    /*
     * Keep each original extent. A dense layer's input, weights, bias and
     * output need distinct sizes even when their storage is never staged.
     */
    std::vector<View> views;
    views.reserve(arrays.size());
    for (const auto& array : arrays) {
        views.push_back(ReadOnlyView(array));
    }

    /*
     * Different slices of one allocation can safely be bound together
     * when every step only reads them. A single writer forbids aliasing.
     */
    if constexpr (std::same_as<Program, Kernel>) {
        for (const auto& node : program.Nodes()) {
            if (node.op_ == Op::BUFFER) {
                views[node.data_].read_only_ = false;
            }
        }
    } else {
        for (const auto& step : program.steps_) {
            for (const auto& node : step.kernel_.Nodes()) {
                if (node.op_ == Op::BUFFER) {
                    views[step.buffers_[node.data_]].read_only_ = false;
                }
            }
        }
    }

    /*
     * Reclaim completed command buffers without stalling the queue.
     * Under queue pressure the context may retire older work first.
     */
    const std::lock_guard lock(resident_->mutex_);
    resident_->Retire(false);
    RunViews(program, views, parameters, {}, {}, tree);

    /*
     * Invalidate saved primals even for writes through a different view.
     * One generation covers the entire graph submitted under this lock.
     */
    for (std::size_t i = 0; i < views.size(); ++i) {
        if (!views[i].read_only_ && views[i].Size()) {
            ++arrays[i].memory_->version_;
        }
    }
}

template void Computer::RunResident(
    const Kernel&,
    std::span<const DeviceArray>,
    std::span<const float>,
    const ResidentBvh*) const;
template void Computer::RunResident(
    const TaskGraph&,
    std::span<const DeviceArray>,
    std::span<const float>,
    const ResidentBvh*) const;

/**
 * @brief Inspect logical array transfers without waiting for GPU completion.
 * @return Cumulative counts shared by copies of this computer.
 */
ArrayTraffic Computer::ArrayTransfers() const {
    const std::lock_guard lock(resident_->mutex_);
    return resident_->traffic_;
}

/**
 * @brief Apply independent scalar updates in one device loop without intermediate arrays.
 * @param input Resident initial state, borrowed during recording and unchanged by the update.
 * @param steps Number of applications per element, in the unsigned 32-bit range.
 * @param update Pure FP32 expression recorded once for positive counts and never retained.
 * @return Independent resident result with the input shape, a copy for zero steps.
 * @throws std::invalid_argument For a foreign input, invalid count or missing callback.
 * @throws std::logic_error For invalid node expressions.
 * @throws std::runtime_error On device failure.
 */
DeviceArray Computer::Iterate(
    const DeviceArray&                 input,
    std::int64_t                       steps,
    const std::function<Value(Value)>& update) const {
    if (!update || !std::in_range<std::uint32_t>(steps)) {
        throw std::invalid_argument("Iterate requires an expression and a 32-bit unsigned count");
    }
    if (steps == 0) {
        (void)ResolveArray(input);
        return input.Clone();
    }
    if (steps == 1) {
        return Map(input, update);
    }

    /*
     * Load before the loop and store after it. The loop body observes
     * the previous value of this lane only, with no cross-lane barrier.
     */
    return Map(input, [&](Value initial) {
        const auto state = Local(initial);
        ForRange(UInt(static_cast<std::uint32_t>(steps)), [&](Value) {
            state.Set(update(state.Get()));
        });
        return state.Get();
    });
}

/**
 * @brief Record one element-wise operation with persistent inputs and new outputs.
 * @param inputs Equal-length resident inputs, including repeated handles.
 * @param count Number of result arrays.
 * @param record Callback recording one expression per output.
 * @return Independent resident outputs in expression order.
 * @throws std::invalid_argument For an invalid array or inconsistent length.
 * @throws std::runtime_error For device failure.
 */
std::vector<DeviceArray> Computer::MapResident(
    std::span<const DeviceArray>                                         inputs,
    std::size_t                                                          count,
    const std::function<void(std::span<const Value>, std::span<Value>)>& record) const {
    /*
     * Deduplicate identical source handles. Reusing x in Map(x, x, ...)
     * requires only one native input and never aliases a writable binding.
     */
    const auto               size = inputs.front().Size();
    std::vector<DeviceArray> bindings;
    std::vector<std::size_t> indices;
    for (const auto& input : inputs) {
        (void)ResolveArray(input);
        if (input.Size() != size) {
            throw std::invalid_argument("Map array lengths must match");
        }
        const auto it = std::ranges::find_if(bindings, [&](const auto& prior) {
            return prior.memory_ == input.memory_ && prior.view_.Offset() == input.view_.Offset() &&
                   std::ranges::equal(prior.Shape(), input.Shape()) &&
                   std::ranges::equal(prior.Strides(), input.Strides());
        });
        indices.push_back(static_cast<std::size_t>(it - bindings.begin()));
        if (it == bindings.end()) {
            bindings.push_back(input);
        }
    }

    /*
     * Record all expressions before allocating the outputs. Every lane
     * overwrites each result, so no initialization or upload is required.
     */
    const auto kernel = Kernel([&] {
        const auto         lane = Tid();
        std::vector<Value> columns(bindings.size()), values, results(count);
        for (std::size_t i = 0; i < columns.size(); ++i) {
            columns[i] = Input("input" + std::to_string(i))[lane];
        }
        for (const auto i : indices) {
            values.push_back(columns[i]);
        }
        record(values, results);
        for (std::size_t i = 0; i < count; ++i) {
            Buffer("result" + std::to_string(i)).Store(lane, Detail::MapElement(results[i]));
        }
    });
    const auto offset = bindings.size();
    for (std::size_t i = 0; i < count; ++i) {
        bindings.push_back(AllocateArray(size));
        bindings.back().view_.SetShape(inputs.front().Shape());
    }
    RunResident(kernel, bindings, {});
    bindings.erase(bindings.begin(), bindings.begin() + offset);
    return bindings;
}

}  // namespace XOS::Parallix
