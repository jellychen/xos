/**
 * @file execute.mm
 * @brief Apply a row-major dense layer with Apple's Accelerate CPU primitives.
 */

#include "execute.h"

#include "../../core/dense-batch.h"
#include "../../core/transfer-plan.h"

#include <stdexcept>

#import <Accelerate/Accelerate.h>

namespace XOS::Parallix::Bnns {
namespace {

/*
 * These native filters accept borrowed weights directly on macOS 11 and
 * iOS 14. Newer BNNSGraph APIs require a separately compiled model.
 */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

/**
 * @brief Create a packed float descriptor with the fastest dimension first.
 * @param width Number of columns.
 * @param data Optional weights borrowed until filter destruction.
 * @return Descriptor with inferred contiguous strides.
 */
API_AVAILABLE(macos(11.0), ios(14.0))

BNNSNDArrayDescriptor Vector(std::uint32_t width, float* data = nullptr) {
    BNNSNDArrayDescriptor descriptor{};
    descriptor.data      = data;
    descriptor.layout    = BNNSDataLayoutVector;
    descriptor.data_type = BNNSDataTypeFloat32;
    descriptor.size[0]   = width;
    return descriptor;
}

/**
 * @brief Apply a fully connected CPU filter with weights in neuron-major order.
 * @param batch Validated synchronous tensor bindings.
 * @throws std::runtime_error For filter creation or execution failure.
 */
API_AVAILABLE(macos(11.0), ios(14.0))

void Predict(const Detail::DenseBatch& batch) {
    const auto                        shape = batch.layout_;
    BNNSLayerParametersFullyConnected layer{};
    layer.i_desc         = Vector(shape.inputs_);
    layer.o_desc         = Vector(shape.outputs_);
    layer.bias           = Vector(shape.outputs_, batch.bias_.data());
    layer.w_desc         = Vector(shape.inputs_, batch.weights_.data());
    layer.w_desc.layout  = BNNSDataLayoutRowMajorMatrix;
    layer.w_desc.size[1] = shape.outputs_;
    layer.activation.function =
        shape.relu_ ? BNNSActivationFunctionRectifiedLinear : BNNSActivationFunctionIdentity;
    auto filter = BNNSFilterCreateLayerFullyConnected(&layer, nullptr);
    if (!filter) {
        throw std::runtime_error("BNNS failed to build a dense layer");
    }
    const auto status = BNNSFilterApplyBatch(
        filter,
        batch.rows_,
        batch.input_.data(),
        shape.inputs_,
        batch.output_.data(),
        shape.outputs_);
    BNNSFilterDestroy(filter);
    if (status) {
        throw std::runtime_error("BNNS dense execution failed");
    }
}

#pragma clang diagnostic pop

}

/**
 * @brief Enumerate the system Accelerate CPU executor.
 * @return One host adapter on supported Apple operating systems.
 */
std::vector<std::string> DeviceNames() {
    if (@available(macOS 11.0, iOS 14.0, *)) {
        return {"Apple Accelerate CPU (BNNS)"};
    }
    return {};
}

/**
 * @brief Select the Accelerate host tensor executor.
 * @param ordinal Must be zero on a supported system.
 * @return Synchronous executor for dense kernels.
 * @throws std::invalid_argument For an unavailable device.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    if (ordinal >= DeviceNames().size()) {
        throw std::invalid_argument("Invalid BNNS ordinal");
    }
    return [](std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
        if (Detail::HasWork(batch, "BNNS") && repeats) {
            /*
             * Repeated read-only predictions overwrite the same complete
             * destination. No step consumes an earlier result.
             */
            const auto bindings = Detail::BindDense(batch, "BNNS");
            if (@available(macOS 11.0, iOS 14.0, *)) {
                Predict(bindings);
                return;
            }
            throw std::runtime_error("BNNS unavailable");
        }
    };
}

}  // namespace XOS::Parallix::Bnns
