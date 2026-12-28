/**
 * @file model.h
 * @brief Encode Core ML neural network specifications for dense tensor batches.
 */

#ifndef PARALLIX_BACKEND_CORE_ML_MODEL_H
#define PARALLIX_BACKEND_CORE_ML_MODEL_H

#include "../../core/dense-batch.h"

namespace XOS::Parallix::CoreMl {

/**
 * @brief Serialize a validated dense layer into an in-memory Core ML model.
 * @param batch Checked input dimensions, neuron-major weights and bias.
 * @return Owned binary specification without any user-provided identifiers.
 * @throws std::length_error If the model exceeds the protobuf size limit.
 */
[[nodiscard]] std::string Model(const Detail::DenseBatch& batch);

}  // namespace XOS::Parallix::CoreMl

#endif
