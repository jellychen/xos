/**
 * @file transfer-plan.cc
 * @brief Resolve device storage once across dependent launches.
 */

#include "transfer-plan.h"

#include "bvh-layout.h"
#include "device-memory.h"
#include "diagnostic-log.h"
#include "diagnostic-output.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>

namespace XOS::Parallix::Detail {

/**
 * @brief Validate the entire batch before any device side effects.
 * @param batch Ordered programs with either all empty or all nonempty domains.
 * @param backend Diagnostic name.
 * @param available Allow WARP_CPU only for host execution or deferred target selection.
 * @return True when the domain has at least one lane.
 * @throws std::invalid_argument On invalid bindings or unsupported operations.
 */
bool HasWork(std::span<const Invocation> batch, std::string_view backend, MathMode available) {
    for (const auto& launch : batch) {
        CheckSupport(launch.kernel_, backend, available);
        if (launch.scene_) {
            /*
             * Never fabricate a host range for device-only memory. Validate
             * the native extent and allow precisely its empty placeholder.
             */
            const auto  names    = launch.kernel_.Atomics();
            const auto  it       = std::ranges::find(names, kScene);
            const auto  slot     = static_cast<std::size_t>(it - names.begin());
            const auto& dispatch = launch.dispatch_;
            if (it == names.end() || dispatch.atomics_.size() != names.size() ||
                !dispatch.atomics_[slot].empty() || launch.log_ ||
                launch.scene_->size_ != launch.kernel_.AtomicLengths()[slot] ||
                !launch.kernel_.Diagnostics().empty()) {
                throw std::invalid_argument("Invalid native BVH binding");
            }
            ValidateBound(launch.kernel_, dispatch, slot);
        } else if (launch.log_ && launch.log_->memory_) {
            /*
             * Device logs occupy a native slot outside the host spans.
             * Validate only user arguments before binding that slot.
             */
            if (launch.log_->memory_->size_ < 2 || launch.log_->memory_->size_ > kDiagnosticWords ||
                launch.log_->device_->Size() != launch.log_->memory_->size_) {
                throw std::invalid_argument("Incorrect resident log length");
            }
            Validate(launch.kernel_, launch.dispatch_);
        } else {
            ValidateInvocation(launch.kernel_, launch.dispatch_);
        }
        if ((!launch.dispatch_.count_) != (!batch.front().dispatch_.count_)) {
            throw std::invalid_argument("Inconsistent task domain");
        }
    }
    return !batch.empty() && batch.front().dispatch_.count_;
}

/**
 * @brief Assign a single allocation per active range in a checked batch.
 * @param batch Borrowed invocations sharing a validated graph domain.
 * @param limit Maximum byte size per binding.
 * @throws std::length_error When a binding is too large.
 */
TransferPlan::TransferPlan(std::span<const Invocation> batch, std::uint64_t limit) {
    /*
     * Graph validation excludes overlapping global ranges. First use determines
     * the upload requirement. Any visible writer requires one final readback.
     */
    std::unordered_map<const void*, std::size_t> shared;
    for (const auto& [kernel, dispatch, scratch, discard, log, scene] : batch) {
        auto& slots  = bindings_.emplace_back();
        auto  ranges = BindStorage(kernel, dispatch, limit);
        if (scene) {
            const auto names = kernel.Atomics();
            const auto it    = std::ranges::find(names, kScene);
            if (it == names.end() || scene->size_ > limit / sizeof(std::uint32_t)) {
                throw std::length_error("Invalid device hierarchy storage");
            }
            const auto slot = kernel.Buffers().size() + (it - names.begin());
            ranges.at(slot) = {std::as_writable_bytes(scene->elements_), true, false, scene};
        }
        if (log && log->memory_ && !kernel.Diagnostics().empty()) {
            /*
             * Mapped Metal allocations retain their native byte range.
             * Unmapped devices resolve only the allocation identity.
             */
            const auto* memory = log->memory_;
            if (memory->size_ > limit / sizeof(float)) {
                throw std::length_error("Resident log exceeds storage limits");
            }
            ranges.push_back({std::as_writable_bytes(memory->elements_), true, false, memory});
        }
        for (auto range : ranges) {
            const auto i = slots.size();
            /*
             * Only synchronous host logs need an upload and readback.
             * Its slot is outside the user-visible name space.
             */
            std::string_view name;
            if (i < kernel.Buffers().size()) {
                name = kernel.Buffers()[i];
            } else if (i - kernel.Buffers().size() < kernel.Atomics().size()) {
                name = kernel.Atomics()[i - kernel.Buffers().size()];
            }
            /*
             * A device-only buffer has no host address. Compare allocation
             * identity across graph steps without mapping or downloading it.
             */
            const void* key =
                range.memory_ ? static_cast<const void*>(range.memory_) : range.bytes_.data();
            const auto [it, first] = shared.emplace(key, storage_.size());
            slots.push_back({it->second, range.writable_});
            range.writable_ = range.writable_ && std::ranges::find(scratch, name) == scratch.end();
            if (first) {
                if (std::ranges::find(discard, name) != discard.end()) {
                    range.upload_ = false;
                }
                storage_.push_back(range);
            } else {
                auto& prior = storage_[it->second];
                if (prior.Size() != range.Size()) {
                    throw std::invalid_argument("Inconsistent shared storage extent");
                }
                prior.writable_ = prior.writable_ || range.writable_;
            }
        }

        /*
         * Repeated kernels often use identical arguments, including large BVH
         * tables. Reuse their device block when the complete payload matches.
         */
        auto words = PackArguments(dispatch);
        if (words.size() > limit / sizeof(std::uint32_t)) {
            throw std::length_error("Argument buffer exceeds device limits");
        }
        const auto found = std::ranges::find(words_, words);
        if (found == words_.end()) {
            auto& owned = words_.emplace_back(std::move(words));
            slots.push_back({storage_.size(), false});
            storage_.push_back({std::as_writable_bytes(std::span(owned)), false});
        } else {
            const auto data = std::as_writable_bytes(std::span(*found)).data();
            const auto it   = std::ranges::find_if(
                storage_, [data](const auto& s) { return s.bytes_.data() == data; });
            slots.push_back({static_cast<std::size_t>(it - storage_.begin()), false});
        }
    }
}

}  // namespace XOS::Parallix::Detail
