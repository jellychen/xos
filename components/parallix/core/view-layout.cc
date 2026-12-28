/**
 * @file view-layout.cc
 * @brief Share logical dimensions and physical array strides across execution targets.
 */

#include "view-layout.h"

#include "device-memory.h"
#include "storage.h"

#include <algorithm>

namespace XOS::Parallix::Detail {

/**
 * @brief Count ordinary or explicitly strided arrays.
 * @param dispatch Borrowed launch.
 * @return Number of float bindings.
 */
std::size_t ArrayCount(const Dispatch& dispatch) noexcept {
    return dispatch.views_.empty() ? dispatch.buffers_.size() : dispatch.views_.size();
}

/**
 * @brief Select the physical interval to upload for one validated array.
 * @param dispatch Checked launch.
 * @param slot Float binding index.
 * @return Active span including any strided gaps.
 */
std::span<float> ActiveStorage(const Dispatch& dispatch, std::size_t slot) noexcept {
    return dispatch.views_.empty() ? dispatch.buffers_[slot].first(dispatch.count_)
                                   : dispatch.views_[slot].Storage();
}

/**
 * @brief Encode a shape independently of the launch domain.
 * @param dispatch Checked launch.
 * @param slot Float binding index.
 * @return Fixed-width descriptor for one array.
 */
ViewLayout Describe(const Dispatch& dispatch, std::size_t slot) noexcept {
    /*
     * Ordinary dense arrays inherit the launch shape. Unused axes are singletons.
     */
    ViewLayout words{};
    std::fill_n(words.begin() + kViewExtent, 4, 1u);
    if (dispatch.views_.empty()) {
        words[kViewPresent] = dispatch.buffers_[slot].data() != nullptr;
        words[kViewSize]    = dispatch.count_;
        words[kViewRank] =
            dispatch.shape_.empty() ? 1u : static_cast<std::uint32_t>(dispatch.shape_.size());
        words[kViewExtent] = dispatch.count_;
        std::copy_n(
            dispatch.shape_.begin(),
            std::min<std::size_t>(4, dispatch.shape_.size()),
            words.begin() + kViewExtent);
        return words;
    }

    /*
     * Negative strides start at the high end of each reversed axis. Arithmetic
     * uses unsigned wrap on the device, with valid final offsets guaranteed by View.
     */
    const auto& view  = dispatch.views_[slot];
    const auto  shape = view.Shape();
    /*
     * An unmapped device allocation has no host pointer. Use its original
     * allocation size even after slicing to zero elements. Never expose
     * the host address or infer presence from a device padding buffer.
     */
    const auto* memory  = Storage::Memory(view);
    words[kViewPresent] = memory ? memory->size_ != 0 : view.Storage().data() != nullptr;
    words[kViewSize]    = view.Size();
    words[kViewRank]    = static_cast<std::uint32_t>(shape.size());
    std::copy(shape.begin(), shape.end(), words.begin() + kViewExtent);
    if (view.Size() && (view.Offset() || !view.IsContiguous())) {
        words[kViewOrigin]  = view.Offset();
        words[kViewStrided] = 1;
        for (std::size_t axis = 0; axis < shape.size(); ++axis) {
            const auto stride         = view.Strides()[axis];
            words[kViewStride + axis] = static_cast<std::uint32_t>(stride);
            if (stride < 0) {
                words[kViewOrigin] += static_cast<std::uint32_t>(-stride) * (shape[axis] - 1);
            }
        }
    }
    return words;
}

/**
 * @brief Locate an array field after the shape, scalar and table descriptors.
 * @param kernel Frozen program.
 * @param slot Binding index.
 * @param field Word index inside the array descriptor.
 * @return Word offset in the shared argument block.
 */
std::uint32_t ViewOffset(const Kernel& kernel, std::size_t slot, std::size_t field) noexcept {
    return static_cast<std::uint32_t>(
        5 + kernel.Parameters().size() + 2 * kernel.Tables().size() + slot * kViewWords + field);
}

}  // namespace XOS::Parallix::Detail
