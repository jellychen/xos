/**
 * @file storage.cc
 * @brief Describe the byte ranges shared by native device uploads and readbacks.
 */

#include "storage.h"

#include "device-memory.h"
#include "view-layout.h"

#include <stdexcept>

namespace XOS::Parallix::Detail {

/**
 * @brief Measure the active byte extent even for unmapped GPU buffers.
 * @return Number of bytes required by a native storage binding.
 */
std::size_t Storage::Size() const noexcept {
    return memory_ ? memory_->size_ * sizeof(float) : bytes_.size();
}

/**
 * @brief Order validated ranges by device binding slot.
 * @param kernel Frozen declaration order.
 * @param dispatch Borrowed host views.
 * @param limit Maximum bytes per storage buffer.
 * @return Borrowed ranges valid until the end of submission.
 * @throws std::length_error For an oversized device buffer.
 */
std::vector<Storage>
BindStorage(const Kernel& kernel, const Dispatch& dispatch, std::uint64_t limit) {
    /*
     * Floating arrays occupy the prefix in declaration order. Atomic arrays
     * follow them, with independent extents and unconditional copy-back.
     */
    std::vector<Storage> slots;
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ == Op::INPUT || node.op_ == Op::BUFFER) {
            /*
             * Device APIs require nonempty storage. Empty read-only views
             * always select index zero and discard the loaded value.
             */
            static float sentinel = 0;
            auto         range    = ActiveStorage(dispatch, node.data_);
            const auto*  memory   = dispatch.views_.empty() || !dispatch.views_[node.data_].Size()
                                        ? nullptr
                                        : Storage::Memory(dispatch.views_[node.data_]);
            if (!memory && range.empty()) {
                range = {&sentinel, 1};
            }
            slots.push_back(
                {std::as_writable_bytes(range), node.op_ == Op::BUFFER, !memory, memory});
        }
    }
    /*
     * An unconditional lane store before any load covers the whole dense
     * output. Gaps in a strided view and conditional writes need preservation.
     */
    std::vector<bool> seen(slots.size());
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ == Op::LOAD || node.op_ == Op::STORE) {
            const auto i = kernel.Nodes()[node.inputs_[0]].data_;
            if (!seen[i] && node.op_ == Op::STORE && !node.block_ &&
                slots[i].Size() == dispatch.count_ * sizeof(float)) {
                slots[i].upload_ = false;
            }
            seen[i] = true;
        }
    }
    for (auto array : dispatch.atomics_) {
        slots.push_back({std::as_writable_bytes(array), true});
    }
    for (const auto& slot : slots) {
        if (slot.Size() > limit) {
            throw std::length_error("Storage binding exceeds device limits");
        }
    }
    return slots;
}

}  // namespace XOS::Parallix::Detail
