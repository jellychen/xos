/**
 * @file dense-layout.h
 * @brief Describe the exact tensor interpretation of a dense scalar program.
 */

#ifndef PARALLIX_CORE_IR_DENSE_LAYOUT_H
#define PARALLIX_CORE_IR_DENSE_LAYOUT_H

#include <cstdint>

namespace XOS::Parallix {

/**
 * @brief Shape shared by all samples in a row-major fully connected layer.
 */
struct DenseLayout {
    /**
     * @brief Number of input columns in one sample.
     */
    std::uint32_t inputs_;

    /**
     * @brief Number of weight rows and output values per sample.
     */
    std::uint32_t outputs_;

    /**
     * @brief Apply a rectifier to each biased output.
     */
    bool relu_;

    /**
     * @brief Compare all specialization attributes.
     * @param other Candidate layout.
     * @return True for the same dimensions and activation.
     */
    [[nodiscard]] bool operator==(const DenseLayout& other) const noexcept = default;
};

}  // namespace XOS::Parallix

#endif
