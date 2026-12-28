/**
 * @file execute.mm
 * @brief Lower dense layers to MPSGraph operations on a selected Metal queue.
 */

#include "execute.h"

#include "../../core/dense-batch.h"
#include "../../core/transfer-plan.h"

#include <memory>
#include <mutex>
#include <stdexcept>

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <MetalPerformanceShadersGraph/MetalPerformanceShadersGraph.h>
#import <TargetConditionals.h>

namespace XOS::Parallix::MpsGraph {
namespace {

/**
 * @brief Keep discovery and selection on the same stable device ordering.
 * @return Process-owned Metal device list.
 */
NSArray<id<MTLDevice>>* Adapters() {
#if TARGET_OS_OSX && !TARGET_OS_MACCATALYST
    static NSArray<id<MTLDevice>>* const kDevices = MTLCopyAllDevices();
#else
    static id<MTLDevice> const           kDevice  = MTLCreateSystemDefaultDevice();
    static NSArray<id<MTLDevice>>* const kDevices = kDevice ? @[ kDevice ] : @[];
#endif
    return kDevices;
}

/**
 * @brief Cache one tensor graph without retaining caller buffers or weights.
 */
struct API_AVAILABLE(macos(11.0), ios(14.0)) Program {
    /**
     * @brief Compiled shapes, with zero rows denoting an empty cache.
     */
    DenseLayout   layout_{};
    std::uint32_t rows_{};

    /**
     * @brief Retained tensor graph, placeholders and output.
     */
    MPSGraph*       graph_ = nil;
    MPSGraphTensor* x_     = nil;
    MPSGraphTensor* w_     = nil;
    MPSGraphTensor* b_     = nil;
    MPSGraphTensor* y_     = nil;

    /**
     * @brief Serialize graph replacement and synchronous execution on shared computers.
     */
    std::mutex mutex_;

    /**
     * @brief Construct a tensor graph for this shape, with weights as dynamic inputs.
     * @param batch Borrowed descriptor containing the dimensions.
     */
    void Build(const Detail::DenseBatch& batch) {
        if (rows_ == batch.rows_ && layout_ == batch.layout_) {
            return;
        }
        rows_             = 0;
        layout_           = batch.layout_;
        graph_            = [MPSGraph new];
        const auto tensor = [&](NSArray<NSNumber*>* shape) {
            return [graph_ placeholderWithShape:shape dataType:MPSDataTypeFloat32 name:nil];
        };
        x_             = tensor(@[ @(batch.rows_), @(layout_.inputs_) ]);
        w_             = tensor(@[ @(layout_.outputs_), @(layout_.inputs_) ]);
        b_             = tensor(@[ @1, @(layout_.outputs_) ]);
        auto transpose = [graph_ transposeTensor:w_ dimension:0 withDimension:1 name:nil];
        auto product   = [graph_ matrixMultiplicationWithPrimaryTensor:x_
                                                     secondaryTensor:transpose
                                                                name:nil];
        auto sum       = [graph_ additionWithPrimaryTensor:product secondaryTensor:b_ name:nil];
        y_             = layout_.relu_ ? [graph_ reLUWithTensor:sum name:nil] : sum;
        rows_          = batch.rows_;
    }

    /**
     * @brief Bind fresh tensors and synchronize only the requested model output.
     * @param queue Borrowed queue for the chosen adapter.
     * @param batch Validated contiguous storage.
     * @throws std::runtime_error For allocation or execution failure.
     */
    void Predict(id<MTLCommandQueue> queue, const Detail::DenseBatch& batch) {
        std::lock_guard lock(mutex_);
        @try {
            Build(batch);
            const auto feed = [&](MPSGraphTensor* placeholder, std::span<const float> values) {
                auto buffer = [queue.device newBufferWithBytes:values.data()
                                                        length:values.size_bytes()
                                                       options:MTLResourceStorageModeShared];
                if (!buffer) {
                    throw std::runtime_error("MPSGraph input allocation failed");
                }
                return [[MPSGraphTensorData alloc] initWithMTLBuffer:buffer
                                                               shape:placeholder.shape
                                                            dataType:MPSDataTypeFloat32];
            };
            auto feeds = @{
                x_ : feed(x_, batch.input_),
                w_ : feed(w_, batch.weights_),
                b_ : feed(b_, batch.bias_)
            };
            auto results = [graph_ runWithMTLCommandQueue:queue
                                                    feeds:feeds
                                            targetTensors:@[ y_ ]
                                         targetOperations:nil];
            auto output  = results[y_].mpsndarray;
            if (!output || output.dataType != MPSDataTypeFloat32 ||
                [output lengthOfDimension:0] != batch.layout_.outputs_ ||
                [output lengthOfDimension:1] != batch.rows_) {
                throw std::runtime_error("Unexpected MPSGraph output");
            }
            [output readBytes:batch.output_.data() strideBytes:nil];
        } @catch (NSException* error) {
            throw std::runtime_error(error.description.UTF8String);
        }
    }
};

}

/**
 * @brief Enumerate available MPSGraph adapters in selection order.
 * @return Owned device names, empty on unsupported operating systems.
 */
std::vector<std::string> DeviceNames() {
    @autoreleasepool {
        std::vector<std::string> result;
        if (@available(macOS 11.0, iOS 14.0, *)) {
            for (id<MTLDevice> device in Adapters()) {
                result.emplace_back(device.name.UTF8String);
            }
        }
        return result;
    }
}

/**
 * @brief Bind a tensor compiler to a specific Metal queue.
 * @param ordinal Zero-based adapter number.
 * @return Synchronous dense executor sharing a graph cache.
 * @throws std::invalid_argument If the adapter is unavailable.
 * @throws std::runtime_error For queue creation failure.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    @autoreleasepool {
        if (ordinal >= DeviceNames().size()) {
            throw std::invalid_argument("Invalid MPSGraph ordinal");
        }
        if (@available(macOS 11.0, iOS 14.0, *)) {
            auto queue = [Adapters()[ordinal] newCommandQueue];
            if (!queue) {
                throw std::runtime_error("MPSGraph queue creation failed");
            }
            auto program = std::make_shared<Program>();
            return
                [queue, program](std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
                    @autoreleasepool {
                        if (Detail::HasWork(batch, "MPSGraph") && repeats) {
                            program->Predict(queue, Detail::BindDense(batch, "MPSGraph"));
                        }
                    }
                };
        }
        throw std::invalid_argument("MPSGraph unavailable");
    }
}

}  // namespace XOS::Parallix::MpsGraph
