/**
 * @file tape.cc
 * @brief Record and replay device maps without transferring intermediate arrays.
 */

#include "tape.h"

#include "device-memory.h"
#include "diagnostic-log.h"
#include "diagnostic-output.h"
#include "invocation.h"
#include "nodes/gradient.h"
#include "nodes/tile-access.h"
#include "nodes/tile-view.h"
#include "ir/recording.h"

#include <algorithm>
#include <deque>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

/**
 * @brief Begin an empty recording.
 * @param computer Computer retained by shared native state.
 * @throws std::invalid_argument When resident arrays are unavailable.
 */
Tape::Tape(const Computer& computer) : computer_(computer) {
    if (!computer_.SupportsDeviceArrays()) {
        throw std::invalid_argument("Tape requires device arrays");
    }
}

/**
 * @brief Start a unary chain from one owned upload.
 * @param computer Target retained for the lifetime of this tape.
 * @param input Host values borrowed through construction.
 * @throws std::invalid_argument On unsupported devices or invalid extents.
 * @throws std::runtime_error On transfer failure.
 */
Tape::Tape(const Computer& computer, std::span<const float> input)
    : Tape(computer, computer.Upload(input)) {
}

/**
 * @brief Start a unary chain from existing device data.
 * @param computer Target retained for the lifetime of this tape.
 * @param input Original array shared through backward.
 * @throws std::invalid_argument For foreign or invalid input.
 */
Tape::Tape(const Computer& computer, const DeviceArray& input) : Tape(computer) {
    current_ = Track(input);
}

/**
 * @brief Compute a single resident gradient.
 * @param output Recorded root, differentiated as a sum when seed is absent.
 * @param input Tracked array to differentiate with respect to.
 * @param seed Optional resident output weights of the same shape.
 * @return Resident input gradient.
 * @throws std::invalid_argument On mismatched arrays or changed saved values.
 * @throws std::runtime_error On execution failure.
 */
DeviceArray Tape::Gradient(
    const DeviceArray&                output,
    const DeviceArray&                input,
    const std::optional<DeviceArray>& seed) const {
    return Gradients(output, std::array{input}, seed).front();
}

/**
 * @brief Append a stage to the unary chain started at construction.
 * @param expression Pure scalar callback recorded once.
 * @return This tape for chaining.
 * @throws std::logic_error For missing chain input or an unsupported expression.
 * @throws std::runtime_error On execution failure.
 */
Tape& Tape::Map(const std::function<Value(Value)>& expression) {
    const auto result = Map(Output(), expression);
    current_          = Find(result);
    snapshot_.reset();
    return *this;
}

/**
 * @brief Access the unary chain result without any synchronization.
 * @return Shared device handle, valid beyond the tape lifetime.
 * @throws std::logic_error When this tape has no unary chain or its data changed.
 */
DeviceArray Tape::Output() const {
    if (!current_) {
        throw std::logic_error("Start the chain with Tape(computer, input)");
    }
    const auto& result = variables_[*current_].value_;
    (void)Find(result);
    return result;
}

/**
 * @brief Read the unary chain result on demand and cache this host snapshot.
 * @return Borrowed values valid until the next chain mutation or destruction.
 * @throws std::logic_error For a missing or invalidated chain.
 * @throws std::runtime_error On transfer failure.
 */
std::span<const float> Tape::Values() const {
    const auto result = Output();
    if (!snapshot_) {
        snapshot_ = result.Get();
    }
    return *snapshot_;
}

/**
 * @brief Differentiate a unary chain without leaving the device.
 * @param seed Optional resident output weights, defaulting to ones.
 * @return Device gradient of the original input.
 * @throws std::logic_error For an invalid chain or mismatched seed.
 * @throws std::runtime_error On execution failure.
 */
DeviceArray Tape::BackwardDevice(const std::optional<DeviceArray>& seed) const {
    const auto result = Output();
    return Gradient(result, variables_.front().value_, seed);
}

/**
 * @brief Read the input gradient of the sum of the unary chain output.
 * @return Owned host gradient.
 * @throws std::logic_error For a missing or invalidated chain.
 * @throws std::runtime_error On execution or transfer failure.
 */
std::vector<float> Tape::Backward() const {
    return BackwardDevice().Get();
}

/**
 * @brief Read a weighted input gradient of a unary chain.
 * @param seed One host weight per logical output element.
 * @return Owned host gradient.
 * @throws std::logic_error For an invalid chain or mismatched seed.
 * @throws std::runtime_error On execution or transfer failure.
 */
std::vector<float> Tape::Backward(std::span<const float> seed) const {
    const auto result = Output();
    if (seed.size() != result.Size()) {
        throw std::invalid_argument("Tape seed size mismatch");
    }
    auto weights = computer_.Upload(seed);
    weights.view_.SetShape(result.Shape());
    return BackwardDevice(weights).Get();
}

/**
 * @brief Fetch and consume recorded Print messages, including replay and adjoint output.
 * @return All pending batches in submission order, empty when no new prints were recorded.
 * @throws std::runtime_error On transfer failure, malformed output or a batch over 64 KiB.
 */
std::string Tape::GetLog() const {
    /*
     * Drain even a rejected batch. Its sticky overflow flag must not
     * prevent a caller from retrieving output from subsequent stages.
     */
    auto        pending = std::exchange(logs_, {});
    std::string result;
    for (const auto& log : pending) {
        result += Detail::ReadLog(*log);
    }
    return result;
}

/**
 * @brief Attach one lazily allocated log to all stages of a tape submission.
 * @param batch Launches borrowing the returned log through submission.
 * @return Retained state or null for a batch without diagnostics.
 * @throws std::runtime_error For device allocation or initialization failure.
 */
std::shared_ptr<Detail::DiagnosticLog> Tape::PrepareLog(std::span<Detail::Invocation> batch) const {
    /*
     * Printed rejects loops and nested control flow. Each tape site can
     * therefore reserve at most one complete record per logical lane.
     * Include the two header words and saturate before the next addition.
     */
    std::uint64_t capacity = 2;
    bool          hasSites = false;
    for (const auto& launch : batch) {
        for (const auto& site : launch.kernel_.Diagnostics()) {
            hasSites                  = true;
            const std::uint64_t count = std::min(launch.dispatch_.count_, site.max_lanes_);
            capacity                  = std::min<std::uint64_t>(
                Detail::kDiagnosticWords, capacity + count * (1 + site.words_));
        }
    }
    /*
     * Even a statically false guard needs the binding for its header.
     */
    if (!hasSites) {
        return {};
    }

    /*
     * Native devices download only the proven upper bound. CPU executors
     * share the fixed-size atomic span contract with synchronous dispatch.
     */
    auto log = std::make_shared<Detail::DiagnosticLog>();
    if (computer_.resident_->allocate_) {
        log->device_ = computer_.Zeros(static_cast<std::size_t>(capacity));
        log->memory_ = log->device_->memory_.get();
    } else {
        log->words_.resize(Detail::kDiagnosticWords);
    }
    for (auto& launch : batch) {
        const auto& sites = launch.kernel_.Diagnostics();
        log->sites_.insert(log->sites_.end(), sites.begin(), sites.end());
        launch.log_ = log.get();
    }
    return log;
}

/**
 * @brief Resolve a tracked logical view and verify its allocation generation.
 * @param value Array on this tape.
 * @return Stable index of the corresponding variable.
 * @throws std::invalid_argument For untracked, aliased or overwritten data.
 */
std::size_t Tape::Find(const DeviceArray& value) const {
    const auto& memory = computer_.ResolveArray(value);
    const auto  it     = indices_.find(&memory);
    if (it == indices_.end()) {
        throw std::invalid_argument("Array was not recorded on this tape");
    }
    const auto& saved = variables_[it->second];
    if (saved.version_ != memory.version_.load()) {
        throw std::invalid_argument("A saved tape array was overwritten");
    }
    if (saved.value_.view_.Offset() != value.view_.Offset() ||
        !std::ranges::equal(saved.value_.Shape(), value.Shape()) ||
        !std::ranges::equal(saved.value_.Strides(), value.Strides())) {
        throw std::invalid_argument("Clone distinct views before using them on one tape");
    }
    return it->second;
}

/**
 * @brief Reuse a variable or register a new independent array.
 * @param value Input or fresh result to retain.
 * @return Stable variable index.
 * @throws std::invalid_argument For invalid arrays or conflicting views.
 */
std::size_t Tape::Track(const DeviceArray& value) {
    const auto& memory = computer_.ResolveArray(value);
    if (indices_.contains(&memory)) {
        return Find(value);
    }
    const auto index = variables_.size();
    variables_.push_back({value, memory.version_.load(), {}, {}});
    indices_.emplace(&memory, index);
    return index;
}

/**
 * @brief Record both kernels from a single call to the expression.
 * @param inputs Nonempty list of borrowed device inputs.
 * @param expression Pure scalar expression over the input lanes.
 * @return New resident output after successful submission.
 * @throws std::logic_error For invalid bindings or an unsupported derivative.
 * @throws std::runtime_error On device failure.
 */
DeviceArray Tape::Record(
    std::span<const DeviceArray>                        inputs,
    const std::function<Value(std::span<const Value>)>& expression) {
    const auto start = variables_.size();
    try {
        /*
         * Repeated arguments use the same scalar load. Their contributions
         * combine inside the derivative before the single array update.
         */
        std::vector<std::size_t> parents, slots;
        std::vector<DeviceArray> bindings;
        for (const auto& input : inputs) {
            if (!std::ranges::equal(input.Shape(), inputs.front().Shape())) {
                throw std::invalid_argument("Tape input shapes must match");
            }
            const auto index = Track(input);
            const auto it    = std::ranges::find(parents, index);
            slots.push_back(it - parents.begin());
            if (it == parents.end()) {
                parents.push_back(index);
                bindings.push_back(input);
            }
        }

        /*
         * Freeze the primal before seeding the derivative. Each output
         * is fully overwritten so linear paths need no initial clears.
         */
        std::optional<Kernel> forward;
        auto                  reverse = Kernel([&] {
            const auto         lane = Tid();
            std::vector<Value> columns, arguments;
            for (std::size_t i = 0; i < parents.size(); ++i) {
                columns.push_back(Input("input" + std::to_string(i))[lane]);
            }
            for (const auto slot : slots) {
                arguments.push_back(columns[slot]);
            }
            /*
             * A tile is a recording-local view. Export its logical lanes, not
             * the opaque handle, to the resident array and the reverse sweep.
             * Short tiles contribute zeros outside their logical extent.
             */
            Detail::Recording::Current().WatchPrints();
            const auto output = expression(arguments);
            const auto result = Detail::IsTile(output) ? TileRead(output) : output;
            forward           = Detail::Recording::Current().Forward(result);
            const auto slopes = XOS::Parallix::Gradients(result, columns, Input("seed")[lane]);
            for (std::size_t i = 0; i < columns.size(); ++i) {
                const auto sum = Buffer("gradient" + std::to_string(i));
                sum.Store(lane, slopes[i]);
            }
        });

        /*
         * Validate saved arguments again in case a callback wrote to them.
         * Only a successfully submitted output becomes part of the graph.
         */
        for (const auto& input : bindings) {
            (void)Find(input);
        }
        auto output = computer_.AllocateArray(inputs.front().Size());
        output.view_.SetShape(inputs.front().Shape());
        bindings.push_back(output);
        if (forward->Diagnostics().empty()) {
            computer_.RunResident(*forward, bindings, {});
        } else if (output.Size()) {
            /*
             * The output is a fresh private allocation. Submit it with
             * the saved input views and a private, deferred device log.
             */
            std::vector<View> views;
            for (const auto& binding : bindings) {
                views.push_back(binding.view_);
                views.back().read_only_ = true;
            }
            views.back().read_only_ = false;
            const Dispatch     dispatch{views.back().Size(), {}, {}, output.Shape(), {}, {}, views};
            Detail::Invocation launch{*forward, dispatch};
            auto               log     = PrepareLog({&launch, 1});
            const auto&        context = computer_.resident_;
            const std::lock_guard lock(context->mutex_);
            context->Retire(false);
            for (const auto parent : parents) {
                (void)Find(variables_[parent].value_);
            }
            context->submit_({&launch, 1}, 1);
            ++output.memory_->version_;
            logs_.push_back(std::move(log));
        }
        const auto index           = Track(output);
        variables_[index].inputs_  = std::move(parents);
        variables_[index].reverse_ = std::move(reverse);
        return output;
    } catch (...) {
        /*
         * Failed recordings must not retain new leaves or invalidate
         * the previous output of a successfully recorded chain.
         */
        while (variables_.size() > start) {
            indices_.erase(variables_.back().value_.memory_.get());
            variables_.pop_back();
        }
        throw;
    }
}

/**
 * @brief Accumulate weighted output adjoints in reverse topological order.
 * @param outputs Distinct recorded roots from one or more independent domains.
 * @param inputs Tracked targets in caller order.
 * @param seeds Matching device weights, empty for unit weights.
 * @return Device adjoints without host synchronization.
 * @throws std::invalid_argument On unknown targets, stale data or invalid seeds.
 * @throws std::runtime_error On device failure.
 */
std::vector<DeviceArray> Tape::Reverse(
    std::span<const DeviceArray> outputs,
    std::span<const DeviceArray> inputs,
    std::span<const DeviceArray> seeds) const {
    /*
     * Validate every root before allocating scratch storage. Like a Warp
     * gradient dictionary each output has exactly one initial cotangent.
     */
    if (outputs.empty() || (!seeds.empty() && outputs.size() != seeds.size())) {
        throw std::invalid_argument("Expected outputs and one seed per output");
    }
    std::vector<bool> active(variables_.size()), keep(variables_.size());
    std::size_t       root = 0;
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        const auto index = Find(outputs[i]);
        if (active[index]) {
            throw std::invalid_argument("Duplicate tape output");
        }
        if (!seeds.empty()) {
            (void)computer_.ResolveArray(seeds[i]);
            if (!std::ranges::equal(outputs[i].Shape(), seeds[i].Shape())) {
                throw std::invalid_argument("Tape seed shape mismatch");
            }
        }
        active[index] = true;
        root          = std::max(root, index);
    }
    for (const auto& input : inputs) {
        keep[Find(input)] = true;
    }
    for (auto i = root + 1; i-- > 0;) {
        if (active[i]) {
            for (const auto parent : variables_[i].inputs_) {
                (void)Find(variables_[parent].value_);
                active[parent] = true;
            }
        }
    }

    /*
     * Parents are always recorded before their children. Mark exactly
     * those derivatives that can reach a requested target. A sibling
     * primal may still be read without replaying its own reverse kernel.
     */
    auto              needed = keep;
    std::vector<bool> propagate(root + 1), receives(root + 1);
    for (std::size_t i = 0; i <= root; ++i) {
        if (active[i]) {
            for (const auto parent : variables_[i].inputs_) {
                if (needed[parent]) {
                    needed[i]        = true;
                    propagate[i]     = true;
                    receives[parent] = true;
                }
            }
        }
    }

    /*
     * Give each task stable views and dispatch storage. The last binding
     * is a dense destination in the domain of this task. A batch keeps their dependency order
     * without constructing a named graph or copying any frozen kernels.
     */
    std::vector<std::vector<View>>  views;
    std::deque<Dispatch>            launches;
    std::vector<Detail::Invocation> batch;
    const auto enqueue = [&](const Kernel& kernel, std::vector<View> bindings, std::size_t reads) {
        for (std::size_t i = 0; i < reads; ++i) {
            bindings[i].read_only_ = true;
        }
        const auto& slots  = views.emplace_back(std::move(bindings));
        const auto& launch = launches.emplace_back(
            Dispatch{slots.back().Size(), {}, {}, slots.back().Shape(), {}, {}, slots});
        batch.push_back({kernel, launch});
    };

    /*
     * Only private, fully consumed gradients enter the reuse pool.
     * Never recycle caller seeds, requested gradients or saved primals.
     */
    std::unordered_map<std::size_t, std::vector<DeviceArray>> free;
    const auto recycle = [&](DeviceArray&& slot) { free[slot.Size()].push_back(std::move(slot)); };
    const auto acquire = [&](const DeviceArray& domain) {
        auto&      pool   = free[domain.Size()];
        const bool reuse  = !pool.empty();
        auto       result = reuse ? std::move(pool.back()) : computer_.AllocateArray(domain.Size());
        if (reuse) {
            pool.pop_back();
        }
        result.view_.SetShape(domain.Shape());
        return result;
    };
    static const auto kCopy = Kernel([] {
        const auto seed = Input("seed");
        Buffer("copy").Store(Tid(), seed[Tid()]);
    });
    static const auto kOnes = Kernel([] { Buffer("ones").Store(Tid(), Constant(1.f)); });
    static const auto kAdd  = Kernel([] {
        const auto term = Input("term");
        const auto sum  = Buffer("sum");
        const auto lane = Tid();
        sum.Store(lane, sum[lane] + term[lane]);
    });
    std::vector<std::optional<DeviceArray>> sums(variables_.size());
    /*
     * A root may itself be an ancestor of another output. In that case
     * later contributions must be added to a private copy of the seed.
     * Borrow terminal seeds directly when no returned gradient aliases them.
     */
    std::vector<bool> borrowed(root + 1);
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        const auto index = Find(outputs[i]);
        if (!needed[index]) {
            continue;
        }
        if (!seeds.empty() && !keep[index] && !receives[index]) {
            sums[index]     = seeds[i];
            borrowed[index] = true;
            continue;
        }
        sums[index] = acquire(outputs[i]);
        if (seeds.empty()) {
            enqueue(kOnes, {sums[index]->view_}, 0);
        } else {
            enqueue(kCopy, {seeds[i].view_, sums[index]->view_}, 1);
        }
    }

    /*
     * A first contribution writes the final slot directly. Only shared
     * subexpressions need a temporary and a deterministic ordered add.
     */
    for (auto i = root + 1; i-- > 0;) {
        const auto& variable = variables_[i];
        if (!propagate[i] || !variable.reverse_) {
            continue;
        }
        std::vector<View> bindings;
        bindings.reserve(2 * variable.inputs_.size() + 1);
        for (const auto parent : variable.inputs_) {
            bindings.push_back(variables_[parent].value_.view_);
        }
        bindings.push_back(sums[i]->view_);
        std::vector<std::pair<std::size_t, DeviceArray>> terms;
        for (const auto parent : variable.inputs_) {
            /*
             * The compiled stage still writes one result per input.
             * Recycle unused outputs immediately after the stage.
             */
            if (!needed[parent] || sums[parent]) {
                const auto& term = terms.emplace_back(parent, acquire(variable.value_)).second;
                bindings.push_back(term.view_);
            } else {
                sums[parent] = acquire(variable.value_);
                bindings.push_back(sums[parent]->view_);
            }
        }
        enqueue(*variable.reverse_, std::move(bindings), variable.inputs_.size() + 1);
        for (auto& [parent, term] : terms) {
            if (needed[parent]) {
                enqueue(kAdd, {term.view_, sums[parent]->view_}, 1);
            }
            recycle(std::move(term));
        }
        if (!keep[i] && !borrowed[i]) {
            recycle(std::move(*sums[i]));
            sums[i].reset();
        }
    }

    /*
     * Recheck generations under the same queue lock used by writers.
     * All destinations are new allocations private to this replay.
     */
    if (std::ranges::any_of(batch, [](const auto& step) { return step.dispatch_.count_ != 0; })) {
        auto                  log     = PrepareLog(batch);
        const auto&           context = computer_.resident_;
        const std::lock_guard lock(context->mutex_);
        context->Retire(false);
        for (std::size_t i = 0; i <= root; ++i) {
            if (active[i] &&
                variables_[i].version_ != variables_[i].value_.memory_->version_.load()) {
                throw std::invalid_argument("A saved tape array was overwritten");
            }
        }
        context->submit_(batch, 1);
        if (log) {
            logs_.push_back(std::move(log));
        }
    }

    /*
     * Repeated requests share a result. Disconnected targets may belong
     * to another domain and need their own correctly shaped zero array.
     */
    std::vector<DeviceArray> results;
    for (const auto& input : inputs) {
        auto& result = sums[Find(input)];
        if (!result) {
            result = computer_.Zeros(input.Size());
            result->view_.SetShape(input.Shape());
        }
        results.push_back(*result);
    }
    return results;
}

}  // namespace XOS::Parallix
