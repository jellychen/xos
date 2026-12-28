/**
 * @file dispatch.cc
 * @brief Implement dispatch operations for a recorded program.
 */

#include "dispatch.h"

#include "storage.h"

#include "view-layout.h"

#include <bit>
#include <limits>
#include <stdexcept>

namespace XOS::Parallix {

/**
 * @brief Reject unlowered operations before generating code or writing memory.
 * @param kernel Frozen program.
 * @param backend Diagnostic target name.
 * @param available Allow WARP_CPU only for host execution or deferred target selection.
 * @throws std::invalid_argument For unimplemented extensions or an empty kernel.
 */
void CheckSupport(const Kernel& kernel, std::string_view backend, MathMode available) {
    if (kernel.Math() == MathMode::WARP_CPU && available != MathMode::WARP_CPU) {
        throw std::invalid_argument(std::string(backend) + " does not support Warp CPU math");
    }
    if (kernel.Nodes().empty()) {
        throw std::invalid_argument("Empty kernel");
    }
    if (!kernel.Extensions().empty()) {
        throw std::invalid_argument(
            std::string(backend) + ": unsupported operation " + kernel.Extensions().front().name_);
    }
    if (!kernel.Resources().empty()) {
        throw std::invalid_argument(
            std::string(backend) + ": unsupported resource " + kernel.Resources().front());
    }
}

/**
 * @brief Validate a binding set before device submission.
 * @param kernel Frozen declaration order.
 * @param dispatch Borrowed invocation arguments.
 * @throws std::invalid_argument For inconsistent extents, counts or overlapping storage.
 */
void Validate(const Kernel& kernel, const Dispatch& dispatch) {
    ValidateBound(kernel, dispatch, SIZE_MAX);
}

/**
 * @brief Check logical bindings including an optional native atomic allocation.
 * @param kernel Frozen program.
 * @param dispatch Arguments for one launch.
 * @param nativeSlot Already checked device allocation or SIZE_MAX.
 * @throws std::invalid_argument For invalid views, shapes or storage.
 */
void ValidateBound(const Kernel& kernel, const Dispatch& dispatch, std::size_t nativeSlot) {
    /*
     * Guard products before multiplication. Kernels may only request axes that
     * are present in the bound domain, including for a zero-size submission.
     */
    const auto rank = dispatch.shape_.empty() ? 1u : dispatch.shape_.size();
    if (rank > 4 || kernel.Tables().size() != dispatch.tables_.size() ||
        kernel.AtomicLengths().size() != dispatch.atomics_.size()) {
        throw std::invalid_argument("Invalid rank or table count");
    }
    /*
     * Extra lanes above UINT32_MAX would wrap to valid IDs before the
     * device-side bounds check. The last legal padded ID is UINT32_MAX.
     */
    const auto padded = std::uint64_t(kernel.BlockCount(dispatch.count_)) * kernel.BlockSize();
    if (padded > std::uint64_t(UINT32_MAX) + 1) {
        throw std::length_error("Padded launch exceeds 32-bit indexing");
    }
    std::uint64_t product = 1;
    for (auto size : dispatch.shape_) {
        product *= size;
        if (product > std::numeric_limits<std::uint32_t>::max()) {
            throw std::invalid_argument("Logical domain exceeds 32-bit indexing");
        }
    }
    if (!dispatch.shape_.empty() && product != dispatch.count_) {
        throw std::invalid_argument("Shape product must equal launch count");
    }
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ == Op::EXTENT && node.data_ >= rank) {
            throw std::invalid_argument("Requested coordinate exceeds launch rank");
        }
    }

    /*
     * Devices use word offsets relative to the start of the packed argument buffer.
     */
    std::uint64_t size = 5ull + dispatch.parameters_.size() + 3ull * dispatch.tables_.size() +
                         std::uint64_t(Detail::kViewWords) * Detail::ArrayCount(dispatch);
    if (size > UINT32_MAX) {
        throw std::length_error("Array metadata exceeds 32-bit indexing");
    }
    for (const auto table : dispatch.tables_) {
        size += table.size();
        if (size > std::numeric_limits<std::uint32_t>::max()) {
            throw std::length_error("Table offset exceeds 32-bit indexing");
        }
    }

    if (kernel.Buffers().size() != Detail::ArrayCount(dispatch) ||
        kernel.Parameters().size() != dispatch.parameters_.size()) {
        throw std::invalid_argument("Kernel argument count mismatch");
    }

    Detail::ValidateStorage(kernel.Buffers(), kernel.AtomicLengths(), dispatch, nativeSlot);
    if (const auto* layout = kernel.DenseShape()) {
        /*
         * A partial last row would let CPU and tensor compilers disagree
         * about the sample count. Check all products before narrowing.
         */
        const auto rows   = dispatch.count_ / layout->outputs_;
        const auto length = [&](std::size_t index) {
            return dispatch.views_.empty() ? dispatch.count_ : dispatch.views_[index].Size();
        };
        if (dispatch.count_ % layout->outputs_ ||
            length(0) != std::uint64_t(rows) * layout->inputs_ ||
            length(1) != std::uint64_t(layout->inputs_) * layout->outputs_ ||
            length(2) != layout->outputs_) {
            throw std::invalid_argument(
                "Dense expects input, row-major weights, bias and complete output rows");
        }
    }

    /*
     * Validate the logical shape before any submission, including a
     * zero-length view or a launch with no work. Dense inputs inherit
     * the dispatch domain while independent views retain their own rank.
     */
    for (std::size_t i = 0; i < kernel.required_ranks_.size(); ++i) {
        const auto expected = kernel.required_ranks_[i];
        const auto actual   = dispatch.views_.empty() ? rank : dispatch.views_[i].Shape().size();
        if (expected && actual != expected) {
            throw std::invalid_argument("Unexpected input rank: " + kernel.Buffers()[i]);
        }
    }

    /*
     * Validate the complete texture chain before the first write. Plain
     * buffers inherit the dispatch extent. Views have an independent size.
     */
    for (std::size_t i = 0; i < kernel.required_inputs_.size(); ++i) {
        const auto length = dispatch.views_.empty() ? dispatch.count_ : dispatch.views_[i].Size();
        if (length < kernel.required_inputs_[i]) {
            throw std::invalid_argument("Truncated input: " + kernel.Buffers()[i]);
        }
    }
    /*
     * A truncated scatter would silently lose contributions. Check the
     * logical input size before any forward or reverse writes are submitted.
     */
    for (const auto& [input, adjoint] : kernel.adjoint_slots_) {
        const auto length =
            dispatch.views_.empty() ? dispatch.count_ : dispatch.views_[input].Size();
        if (length != kernel.AtomicLengths()[adjoint]) {
            throw std::invalid_argument("Derivative length mismatch: " + kernel.Buffers()[input]);
        }
    }
    for (std::size_t i = 0; i < kernel.required_tables_.size(); ++i) {
        if (dispatch.tables_[i].size() < kernel.required_tables_[i]) {
            throw std::invalid_argument("Truncated table: " + kernel.Tables()[i]);
        }
    }

    /*
     * Every writable lane owns a distinct element. Reads can use any input
     * extent, including an empty array or a repeated singleton.
     */
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ == Op::BUFFER && !dispatch.views_.empty()) {
            const auto& view = dispatch.views_[node.data_];
            if (view.Size() != dispatch.count_ || view.HasBroadcast()) {
                throw std::invalid_argument("Output needs one distinct element per thread");
            }
        }
        if (node.op_ == Op::ARRAY_EXTENT) {
            const auto slot = kernel.Nodes()[node.inputs_[0]].data_;
            if (node.data_ >= Detail::Describe(dispatch, slot)[Detail::kViewRank]) {
                throw std::invalid_argument("Requested axis exceeds array rank");
            }
        }
    }
}

namespace Detail {

/**
 * @brief Check active memory extents and aliasing across all bindings in a launch or task graph.
 * @param buffers Ordered float array labels.
 * @param lengths Required atomic extents.
 * @param dispatch Borrowed host views.
 * @param nativeSlot Internal device-only binding with no host interval.
 * @throws std::invalid_argument For inconsistent extents or overlapping ranges.
 */
void ValidateStorage(
    std::span<const std::string>   buffers,
    std::span<const std::uint32_t> lengths,
    const Dispatch&                dispatch,
    std::size_t                    nativeSlot) {
    if ((!dispatch.views_.empty() && !dispatch.buffers_.empty()) ||
        buffers.size() != ArrayCount(dispatch) || lengths.size() != dispatch.atomics_.size()) {
        throw std::invalid_argument("Storage binding count mismatch");
    }

    /*
     * Compare only the active prefixes. Aliasing would invalidate the independent
     * lane guarantee and the copy-back order used by GPU launches.
     */
    for (std::size_t i = 0; i < dispatch.atomics_.size(); ++i) {
        const auto target = dispatch.atomics_[i];
        if (i == nativeSlot && target.empty()) {
            continue;
        }
        if (target.size() != lengths[i]) {
            throw std::invalid_argument("Atomic array extent mismatch");
        }
        const auto check = [&](std::span<const std::uint32_t> other) {
            const std::less<const std::uint32_t*> less;
            if (!other.empty() && less(target.data(), other.data() + other.size()) &&
                less(other.data(), target.data() + target.size())) {
                throw std::invalid_argument("Atomic binding aliases another array");
            }
        };
        for (auto prior : dispatch.atomics_.first(i)) {
            check(prior);
        }
        for (auto table : dispatch.tables_) {
            check(table);
        }
    }
    const auto overlaps = [](std::span<const float> a, std::span<const float> b) {
        const std::less<const float*> less;
        return !a.empty() && !b.empty() && less(a.data(), b.data() + b.size()) &&
               less(b.data(), a.data() + a.size());
    };
    for (std::size_t i = 0; i < ArrayCount(dispatch); ++i) {
        if (dispatch.views_.empty() && dispatch.buffers_[i].size() < dispatch.count_) {
            throw std::invalid_argument("Short buffer: " + buffers[i]);
        }
        const auto current = ActiveStorage(dispatch, i);
        if (overlaps(current, dispatch.parameters_)) {
            throw std::invalid_argument("Parameter alias");
        }

        /*
         * Opaque device-only arrays have no host address interval.
         * A repeated handle still aliases its original binding.
         */
        const auto* allocation =
            dispatch.views_.empty() ? nullptr : Storage::Memory(dispatch.views_[i]);
        for (std::size_t j = 0; j < i; ++j) {
            if (allocation && allocation == Storage::Memory(dispatch.views_[j])) {
                if (!dispatch.views_[i].Size() || !dispatch.views_[j].Size() ||
                    Storage::CanShare(dispatch.views_[i], dispatch.views_[j])) {
                    continue;
                }
                throw std::invalid_argument("Overlapping buffers");
            }
            if (overlaps(current, ActiveStorage(dispatch, j))) {
                throw std::invalid_argument("Overlapping buffers");
            }
        }
    }
}

}  // namespace Detail

/**
 * @brief Encode the shared scalar binding used by device programs.
 * @param dispatch Borrowed invocation.
 * @return Count, four extents, parameter bits, table descriptors and contents.
 */
std::vector<std::uint32_t> PackArguments(const Dispatch& dispatch) {
    /*
     * Keep count as an integer to avoid losing large indices to f32 rounding.
     */
    if (dispatch.shape_.size() > 4) {
        throw std::invalid_argument("Expected at most four axes");
    }
    std::vector<std::uint32_t> words{dispatch.count_, dispatch.count_, 1, 1, 1};
    for (std::size_t i = 0; i < dispatch.shape_.size() && i < 4; ++i) {
        words[i + 1] = dispatch.shape_[i];
    }
    for (auto value : dispatch.parameters_) {
        words.push_back(std::bit_cast<std::uint32_t>(value));
    }

    /*
     * Each descriptor stores an absolute word offset and a length. Clamp invalid
     * indices to the extra zero word so even an empty table has a safe address.
     */
    auto slot = words.size();
    words.resize(slot + 2 * dispatch.tables_.size());
    for (std::size_t i = 0; i < Detail::ArrayCount(dispatch); ++i) {
        const auto layout = Detail::Describe(dispatch, i);
        words.insert(words.end(), layout.begin(), layout.end());
    }
    for (const auto table : dispatch.tables_) {
        words[slot++] = static_cast<std::uint32_t>(words.size());
        words[slot++] = static_cast<std::uint32_t>(table.size());
        words.insert(words.end(), table.begin(), table.end());
        words.push_back(0);
    }
    return words;
}

}  // namespace XOS::Parallix
