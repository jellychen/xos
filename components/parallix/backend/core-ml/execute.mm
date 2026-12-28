/**
 * @file execute.mm
 * @brief Execute only models whose Core ML plan prefers the Neural Engine on every layer.
 */

#include "execute.h"

#include "model.h"
#include "plan.h"
#include "../../core/transfer-plan.h"

#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>

#import <CoreML/CoreML.h>
#import <Foundation/Foundation.h>

namespace XOS::Parallix::CoreMl {
namespace {

/**
 * @brief Convert a missing framework result into a readable failure.
 * @param error Optional error provided by Core ML.
 * @throws std::runtime_error Always, preserving available diagnostics.
 */
[[noreturn]] void Fail(NSError* error) {
    throw std::runtime_error(error ? error.description.UTF8String : "Core ML returned no result");
}

/**
 * @brief Inspect one compiled model under exactly the same policy as prediction.
 * @param asset In-memory neural network specification.
 * @param configuration CPU and Neural Engine allowlist.
 * @return Counts of supported and preferred Neural Engine layers.
 * @throws std::runtime_error If Core ML cannot provide the plan.
 */
API_AVAILABLE(macos(14.4), ios(17.4))

Plan Placement(MLModelAsset* asset, MLModelConfiguration* configuration) {
    auto                   ready   = dispatch_semaphore_create(0);
    __block MLComputePlan* plan    = nil;
    __block NSError*       failure = nil;
    [MLComputePlan loadModelAsset:asset
                    configuration:configuration
                completionHandler:^(MLComputePlan* value, NSError* error) {
                  plan    = value;
                  failure = error;
                  dispatch_semaphore_signal(ready);
                }];
    dispatch_semaphore_wait(ready, DISPATCH_TIME_FOREVER);
    if (!plan) {
        Fail(failure);
    }
    Plan result;
    for (MLModelStructureNeuralNetworkLayer* layer in plan.modelStructure.neuralNetwork.layers) {
        auto usage = [plan computeDeviceUsageForNeuralNetworkLayer:layer];
        ++result.layers_;
        if ([usage.preferredComputeDevice isKindOfClass:MLNeuralEngineComputeDevice.class]) {
            ++result.preferred_;
        }
        for (id<MLComputeDeviceProtocol> device in usage.supportedComputeDevices) {
            if ([device isKindOfClass:MLNeuralEngineComputeDevice.class]) {
                ++result.supported_;
                break;
            }
        }
    }
    return result;
}

/**
 * @brief Prepare a checked asset and optionally load its executable.
 * @param batch Validated contiguous arrays.
 * @param executable Receives the retained model, or null for plan inspection only.
 * @return Placement for the same weights, shape and activation.
 * @throws std::invalid_argument If execution was requested without full Neural Engine preference.
 * @throws std::runtime_error On framework errors.
 * @throws std::length_error For an oversized model.
 */
API_AVAILABLE(macos(14.4), ios(17.4))

Plan Prepare(const Detail::DenseBatch& batch, MLModel* __strong* executable) {
    const auto specification = Model(batch);
    NSData*    data  = [NSData dataWithBytes:specification.data() length:specification.size()];
    NSError*   error = nil;
    auto       asset = [MLModelAsset modelAssetWithSpecificationData:data error:&error];
    if (!asset) {
        Fail(error);
    }
    auto configuration         = [MLModelConfiguration new];
    configuration.computeUnits = MLComputeUnitsCPUAndNeuralEngine;
    const auto plan            = Placement(asset, configuration);
    if (!executable) {
        return plan;
    }
    if (!plan.PrefersNeuralEngine()) {
        throw std::invalid_argument(
            "Core ML prefers Neural Engine for " + std::to_string(plan.preferred_) + "/" +
            std::to_string(plan.layers_) + " layers, execution rejected");
    }

    /*
     * A preferred device is a planning decision, not a runtime counter.
     * Core ML remains responsible for the final scheduling decision.
     */
    auto             ready   = dispatch_semaphore_create(0);
    __block MLModel* model   = nil;
    __block NSError* failure = nil;
    [MLModel loadModelAsset:asset
              configuration:configuration
          completionHandler:^(MLModel* value, NSError* detail) {
            model   = value;
            failure = detail;
            dispatch_semaphore_signal(ready);
          }];
    dispatch_semaphore_wait(ready, DISPATCH_TIME_FOREVER);
    if (!model) {
        Fail(failure);
    }
    *executable = model;
    return plan;
}

/**
 * @brief Serialize Core ML predictions and specialize only on immutable model data.
 */
struct API_AVAILABLE(macos(14.4), ios(17.4)) Program {
    /**
     * @brief Protect cached model replacement and prediction through copied computers.
     */
    std::mutex mutex_;

    /**
     * @brief Shape and complete parameter snapshot used by the current executable.
     */
    DenseLayout        layout_{};
    std::uint32_t      rows_{};
    std::vector<float> weights_, bias_;

    /**
     * @brief Model retained after an accepted plan until parameters change.
     */
    MLModel* model_ = nil;

    /**
     * @brief Refresh weights by content and borrow this call's input for synchronous prediction.
     * @param batch Contiguous input, weight, bias and destination tensors.
     * @throws std::invalid_argument For a plan with any non-ANE layer.
     * @throws std::runtime_error If model loading, prediction or output validation fails.
     * @throws std::length_error For an oversized model.
     */
    void Predict(const Detail::DenseBatch& batch) {
        std::lock_guard lock(mutex_);
        const auto      shape = batch.layout_;
        if (!model_ || layout_ != shape || rows_ != batch.rows_ ||
            std::memcmp(weights_.data(), batch.weights_.data(), batch.weights_.size_bytes()) ||
            std::memcmp(bias_.data(), batch.bias_.data(), batch.bias_.size_bytes())) {
            /*
             * Keep the old model usable if compilation or allocation fails.
             */
            MLModel* compiled = nil;
            Prepare(batch, &compiled);
            std::vector<float> weights(batch.weights_.begin(), batch.weights_.end());
            std::vector<float> bias(batch.bias_.begin(), batch.bias_.end());
            weights_.swap(weights);
            bias_.swap(bias);
            layout_ = shape;
            rows_   = batch.rows_;
            model_  = compiled;
        }
        NSError* error = nil;
        auto     input =
            [[MLMultiArray alloc] initWithDataPointer:batch.input_.data()
                                                shape:@[ @(rows_), @(shape.inputs_), @1, @1 ]
                                             dataType:MLMultiArrayDataTypeFloat32
                                              strides:@[ @(shape.inputs_), @1, @1, @1 ]
                                          deallocator:nil
                                                error:&error];
        if (!input) {
            Fail(error);
        }
        auto features = [[MLDictionaryFeatureProvider alloc]
            initWithDictionary:@{@"x" : [MLFeatureValue featureValueWithMultiArray:input]}
                         error:&error];
        if (!features) {
            Fail(error);
        }
        auto prediction = [model_ predictionFromFeatures:features error:&error];
        auto y          = [prediction featureValueForName:@"y"].multiArrayValue;
        if (!y) {
            Fail(error);
        }
        if (y.dataType != MLMultiArrayDataTypeFloat32 ||
            ![y.shape isEqualToArray:@[ @(rows_), @(shape.outputs_), @1, @1 ]]) {
            throw std::runtime_error("Unexpected Core ML output layout");
        }

        /*
         * Core ML may pad the channel or sample stride. Validate the
         * maximum physical offset before the first host write.
         */
        const auto   rowStride     = y.strides[0].unsignedIntegerValue;
        const auto   channelStride = y.strides[1].unsignedIntegerValue;
        __block bool copied        = false;
        [y getBytesWithHandler:^(const void* data, NSInteger size) {
          if (size <= 0 || !data || !rowStride || !channelStride) {
              return;
          }
          const auto count = static_cast<std::size_t>(size) / sizeof(float);
          if (!count || (batch.rows_ - 1) > (count - 1) / rowStride ||
              (shape.outputs_ - 1) > (count - 1 - (batch.rows_ - 1) * rowStride) / channelStride) {
              return;
          }
          const auto* source = static_cast<const float*>(data);
          if (channelStride == 1 && rowStride == shape.outputs_) {
              std::memcpy(batch.output_.data(), source, batch.output_.size_bytes());
          } else {
              for (std::size_t r = 0; r < batch.rows_; ++r) {
                  for (std::size_t j = 0; j < shape.outputs_; ++j) {
                      batch.output_[r * shape.outputs_ + j] =
                          source[r * rowStride + j * channelStride];
                  }
              }
          }
          copied = true;
        }];
        if (!copied) {
            throw std::runtime_error("Invalid Core ML output strides");
        }
    }
};

}

/**
 * @brief Report one system-managed Core ML target if an available ANE can be queried.
 * @return A single policy label or an empty list without usable Neural Engine support.
 */
std::vector<std::string> DeviceNames() {
    @autoreleasepool {
        if (@available(macOS 14.4, iOS 17.4, *)) {
            for (id<MLComputeDeviceProtocol> device in MLModel.availableComputeDevices) {
                if ([device isKindOfClass:MLNeuralEngineComputeDevice.class]) {
                    auto neural = static_cast<MLNeuralEngineComputeDevice*>(device);
                    return {
                        "Apple Neural Engine (" + std::to_string(neural.totalCoreCount) +
                        " cores, Core ML plan required)"};
                }
            }
        }
        return {};
    }
}

/**
 * @brief Return the layer plan for the actual shape and parameter values.
 * @param kernel Dense scalar graph.
 * @param dispatch Training-independent inference bindings borrowed for inspection.
 * @return Plan describing candidate devices and preferences.
 * @throws std::invalid_argument For unsupported programs or layouts.
 * @throws std::runtime_error If the platform cannot supply a plan.
 * @throws std::length_error For oversized tensor data.
 */
Plan Inspect(const Kernel& kernel, const Dispatch& dispatch) {
    @autoreleasepool {
        const Detail::Invocation item{kernel, dispatch};
        const std::span          batch(&item, 1);
        if (!Detail::HasWork(batch, "Core ML")) {
            throw std::invalid_argument("Core ML inspection requires nonempty inputs");
        }
        if (@available(macOS 14.4, iOS 17.4, *)) {
            return Prepare(Detail::BindDense(batch, "Core ML"), nullptr);
        }
        throw std::runtime_error("MLComputePlan unavailable");
    }
}

/**
 * @brief Require a system-managed Neural Engine and reject CPU-preferred plans.
 * @param ordinal Must be zero since Core ML chooses the physical accelerator.
 * @return Shared, synchronous dense model executor.
 * @throws std::invalid_argument If Neural Engine planning is unavailable.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    if (ordinal >= DeviceNames().size()) {
        throw std::invalid_argument("Invalid Core ML Neural Engine selection");
    }
    if (@available(macOS 14.4, iOS 17.4, *)) {
        auto program = std::make_shared<Program>();
        return [program](std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
            @autoreleasepool {
                if (Detail::HasWork(batch, "Core ML") && repeats) {
                    program->Predict(Detail::BindDense(batch, "Core ML"));
                }
            }
        };
    }
    throw std::invalid_argument("Core ML placement information unavailable");
}

}  // namespace XOS::Parallix::CoreMl
