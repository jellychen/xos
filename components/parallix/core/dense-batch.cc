/**
 * @file dense-batch.cc
 * @brief Share exact shape and contiguity checks across tensor runtimes.
 */

#include "dense-batch.h"

#include "view-layout.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Parallix::Detail {

/**
 * @brief Bind exactly the layer whose dimensions have passed dispatch validation.
 * @param batch Checked invocation list.
 * @param backend Target name for unsupported operations.
 * @return Tensor spans borrowed until prediction finishes.
 * @throws std::invalid_argument For a multi-step batch, general kernel or noncontiguous view.
 */
DenseBatch BindDense(std::span<const Invocation> batch, std::string_view backend) {
    if (batch.size() != 1 || !batch.front().kernel_.DenseShape()) {
        throw std::invalid_argument(std::string(backend) + " requires a single Dense kernel");
    }
    const auto& args = batch.front().dispatch_;
    if (!std::ranges::all_of(args.views_, &View::IsContiguous)) {
        throw std::invalid_argument(std::string(backend) + " requires contiguous tensor views");
    }
    const auto layout = *batch.front().kernel_.DenseShape();
    return {
        layout,
        args.count_ / layout.outputs_,
        ActiveStorage(args, 0),
        ActiveStorage(args, 1),
        ActiveStorage(args, 2),
        ActiveStorage(args, 3)};
}

}  // namespace XOS::Parallix::Detail
