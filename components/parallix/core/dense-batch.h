/**
 * @file dense-batch.h
 * @brief Validate tensor-only executors before accessing any borrowed array.
 */

#ifndef PARALLIX_CORE_DENSE_BATCH_H
#define PARALLIX_CORE_DENSE_BATCH_H

#include "invocation.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Borrow the four verified bindings of one fully connected layer.
 */
struct DenseBatch {
    /**
     * @brief Tensor dimensions and activation from the original kernel.
     */
    DenseLayout layout_;

    /**
     * @brief Independent rows per prediction.
     */
    std::uint32_t rows_;

    /**
     * @brief Contiguous input, weights, bias and destination in declaration order.
     */
    std::span<float> input_, weights_, bias_, output_;
};

/**
 * @brief Require a single dense kernel with continuous row-major bindings.
 * @param batch Validated nonempty launch list borrowed for this call.
 * @param backend Name used for unsupported graph diagnostics.
 * @return Borrowed arrays valid until the synchronous dispatch completes.
 * @throws std::invalid_argument For a different graph or a strided view.
 */
[[nodiscard]] DenseBatch BindDense(std::span<const Invocation> batch, std::string_view backend);

}  // namespace XOS::Parallix::Detail

#endif
