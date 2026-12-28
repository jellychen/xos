/**
 * @file execute.mm
 * @brief Compile MSL, dispatch on the selected Metal device and copy writable arrays back.
 */

#include "execute.h"

#include "../../core/device-memory.h"
#include "../../core/program-cache.h"
#include "../../core/transfer-plan.h"

#include "msl.h"

#include <cstring>
#include <memory>
#include <stdexcept>

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <TargetConditionals.h>

namespace XOS::Parallix::Metal {

namespace {
/**
 * @brief Retain one stable process-local Metal device ordering.
 * @return Borrowed devices retained for the process lifetime.
 */
NSArray<id<MTLDevice>>* Adapters() {
#if TARGET_OS_OSX && !TARGET_OS_MACCATALYST
    static NSArray<id<MTLDevice>>* const kAdapters = MTLCopyAllDevices();
#else
    static id<MTLDevice> const           kDevice   = MTLCreateSystemDefaultDevice();
    static NSArray<id<MTLDevice>>* const kAdapters = kDevice ? @[ kDevice ] : @[];
#endif
    return kAdapters;
}

}

/**
 * @brief List available Metal adapters.
 * @return Owned labels in launch ordinal order.
 * @throws std::runtime_error On driver failure.
 */
std::vector<std::string> DeviceNames() {
    @autoreleasepool {
        std::vector<std::string> names;
        for (id<MTLDevice> device in Adapters()) {
            names.emplace_back(device.name.UTF8String);
        }
        return names;
    }
}

namespace {
/**
 * @brief Allocate one persistent shared Metal buffer on the selected device.
 * @param ordinal Zero-based Metal device index.
 * @param count Nonzero number of floats.
 * @param elements Receives the CPU-visible range of the buffer.
 * @return ARC-retained native allocation.
 * @throws std::invalid_argument For invalid dimensions or device index.
 * @throws std::runtime_error For an unavailable allocation.
 */
std::shared_ptr<void>
Allocate(std::uint32_t ordinal, std::size_t count, std::span<float>& elements) {
    @autoreleasepool {
        if (ordinal >= Adapters().count || !count) {
            throw std::invalid_argument("Invalid resident Metal allocation");
        }
        id<MTLDevice> device = Adapters()[ordinal];
        if (count > device.maxBufferLength / sizeof(float)) {
            throw std::invalid_argument("Resident array exceeds Metal buffer limit");
        }
        /*
         * The shared mapping is the allocation itself, never a host shadow.
         * The captured strong reference releases the buffer at last ownership.
         */
        id<MTLBuffer> buffer = [device newBufferWithLength:count * sizeof(float)
                                                   options:MTLResourceStorageModeShared];
        if (!buffer || !buffer.contents) {
            throw std::runtime_error("Cannot allocate resident Metal buffer");
        }
        elements = {static_cast<float*>(buffer.contents), count};
        return std::shared_ptr<void>((__bridge void*)buffer, [buffer](void*) { (void)buffer; });
    }
}

}

/**
 * @brief Initialize the selected Metal adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    Detail::ResidentContext context;
    return Open(ordinal, context);
}

/**
 * @brief Open one device and install its persistent array allocator.
 * @param ordinal Adapter index.
 * @param context Array context initialized for this computer.
 * @return Executor using the same native device for all buffers.
 * @throws std::invalid_argument For an invalid adapter index.
 * @throws std::runtime_error On initialization failure.
 */
Detail::Submit Open(std::uint32_t ordinal, Detail::ResidentContext& context) {
    if (ordinal >= Adapters().count) {
        throw std::invalid_argument("Invalid Metal ordinal");
    }

    /*
     * ARC retains the device and its thread-safe command queue in the executor.
     */
    id<MTLDevice> device = Adapters()[ordinal];
    auto          queue  = [device newCommandQueue];
    if (!queue) {
        throw std::runtime_error("Cannot initialize Metal command queue");
    }
    context.allocate_ = [ordinal](std::size_t count, std::span<float>& elements) {
        return Allocate(ordinal, count, elements);
    };
    auto cache = std::make_shared<Detail::ProgramCache<id<MTLComputePipelineState>>>();
    return [device, queue, cache](
               std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
        if (!Detail::HasWork(batch, "Metal")) {
            return;
        }

        @autoreleasepool {
            /*
             * Tracked buffers survive the entire command buffer. Sequential
             * encoders provide producer-to-consumer ordering without host waits.
             */
            const Detail::TransferPlan plan(batch, device.maxBufferLength);
            const auto&                storage = plan.storage_;
            std::vector<id<MTLBuffer>> arrays;
            Detail::ResidentContext*   resident        = nullptr;
            bool                       needsHostResult = false;
            std::size_t                direct          = 0;
            for (const auto& slot : storage) {
                const auto length = slot.bytes_.size();
                /*
                 * Rebind the very same Metal allocation. No contents from
                 * the CPU mapping are copied into a temporary device array.
                 */
                if (slot.memory_) {
                    auto*         owner    = slot.memory_->owner_.get();
                    id<MTLBuffer> existing = (__bridge id<MTLBuffer>)slot.memory_->resource_.get();
                    if ((resident && owner != resident) || existing.device != device ||
                        existing.contents != slot.bytes_.data() || length != existing.length) {
                        throw std::invalid_argument("Invalid resident Metal binding");
                    }
                    resident = owner;
                    arrays.push_back(existing);
                    ++direct;
                    continue;
                }
                needsHostResult |= slot.writable_;
                auto buffer =
                    slot.upload_ ? [device newBufferWithBytes:slot.bytes_.data()
                                                       length:length
                                                      options:MTLResourceStorageModeShared]
                                 : [device newBufferWithLength:length
                                                       options:slot.writable_
                                                                   ? MTLResourceStorageModeShared
                                                                   : MTLResourceStorageModePrivate];
                if (!buffer) {
                    throw std::runtime_error("Metal buffer allocation failed");
                }
                arrays.push_back(buffer);
            }
            auto                                     command = [queue commandBuffer];
            std::vector<id<MTLComputePipelineState>> programs;
            for (std::size_t step = 0; step < batch.size(); ++step) {
                const auto& kernel   = batch[step].kernel_;
                const auto& dispatch = batch[step].dispatch_;
                const auto  pipeline =
                    cache->Get(kernel, dispatch, [&](const Kernel& programKernel) {
                        const auto         text    = Generate(programKernel);
                        NSError*           error   = nil;
                        MTLCompileOptions* options = [[MTLCompileOptions alloc] init];
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 150000 || __IPHONE_OS_VERSION_MAX_ALLOWED >= 180000
                        if (@available(macOS 15.0, iOS 18.0, *)) {
                            options.mathMode = MTLMathModeSafe;
                            options.mathFloatingPointFunctions =
                                MTLMathFloatingPointFunctionsPrecise;
                        } else
#endif
                        {
                        /*
                         * The legacy API is required on older systems only.
                         */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                            options.fastMathEnabled = NO;
#pragma clang diagnostic pop
                        }
                        auto library = [device
                            newLibraryWithSource:[NSString stringWithUTF8String:text.c_str()]
                                         options:options
                                           error:&error];
                        if (!library) {
                            throw std::runtime_error(
                                error ? error.localizedDescription.UTF8String
                                      : "Metal source compilation failed");
                        }
                        auto function = [library newFunctionWithName:@"compute_main"];
                        auto pipeline = [device newComputePipelineStateWithFunction:function
                                                                              error:&error];
                        if (!pipeline) {
                            throw std::runtime_error(
                                error ? error.localizedDescription.UTF8String
                                      : "Metal pipeline creation failed");
                        }

                        return pipeline;
                    });

                programs.push_back(pipeline);
            }
            for (std::uint32_t iteration = 0; iteration < repeats; ++iteration) {
                for (std::size_t step = 0; step < batch.size(); ++step) {
                    const auto& kernel   = batch[step].kernel_;
                    const auto& dispatch = batch[step].dispatch_;
                    const auto  pipeline = programs[step];
                    auto        encoder  = [command computeCommandEncoder];
                    if (!encoder || kernel.Buffers().size() + kernel.AtomicSlots() >= 31 ||
                        pipeline.maxTotalThreadsPerThreadgroup < kernel.BlockSize()) {
                        throw std::runtime_error("Metal encoder or binding limits unavailable");
                    }
                    [encoder setComputePipelineState:pipeline];

                    const auto& slots = plan.bindings_[step];
                    for (std::size_t i = 0; i < slots.size(); ++i) {
                        [encoder setBuffer:arrays[slots[i].index_] offset:0 atIndex:i];
                    }
                    const auto groups = kernel.BlockCount(dispatch.count_);
                    [encoder dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
                            threadsPerThreadgroup:MTLSizeMake(kernel.BlockSize(), 1, 1)];
                    [encoder endEncoding];
                }
            }
            /*
             * Command buffers retain all referenced Metal resources. Keep
             * completion checks in queue order so an earlier failure cannot
             * be lost behind a later successful launch. Register the check
             * before commit, while allocation failure can still abort safely.
             */
            const auto finish = [command](bool wait) {
                @autoreleasepool {
                    if (wait) {
                        [command waitUntilCompleted];
                    }
                    const auto status = command.status;
                    if (status == MTLCommandBufferStatusError) {
                        throw std::runtime_error(
                            command.error ? command.error.localizedDescription.UTF8String
                                          : "Metal dispatch failed");
                    }
                    return status == MTLCommandBufferStatusCompleted;
                }
            };
            if (resident && !needsHostResult) {
                resident->pending_.emplace_back(finish);
                [command commit];
                ++resident->traffic_.submissions_;
                resident->traffic_.device_bindings_ += direct;
                return;
            }
            [command commit];
            if (resident) {
                ++resident->traffic_.submissions_;
                resident->traffic_.device_bindings_ += direct;
            }
            if (!finish(true)) {
                throw std::runtime_error("Metal dispatch did not complete");
            }
            for (std::size_t i = 0; i < storage.size(); ++i) {
                if (storage[i].writable_ && !storage[i].memory_) {
                    const auto bytes = storage[i].bytes_.size();
                    std::memcpy(storage[i].bytes_.data(), arrays[i].contents, bytes);
                }
            }
        }
    };
}

/**
 * @brief Compile MSL, dispatch on the selected Metal device and copy writable arrays back.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @param ordinal Zero-based Metal device index.
 * @throws std::invalid_argument For incompatible arguments.
 * @throws std::runtime_error On Metal resource, compilation or execution failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal) {
    const Detail::Invocation launch{kernel, dispatch};
    Create(ordinal)({&launch, 1}, 1);
}

}  // namespace XOS::Parallix::Metal
