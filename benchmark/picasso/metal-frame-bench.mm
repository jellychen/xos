/**
 * @file metal-frame-bench.mm
 * @brief Measures completed Metal frames, bounded GPU throughput and CPU-visible results.
 */

#include "frame-picasso.h"
#include "frame-skia.h"

#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/mtl/GrMtlBackendContext.h"
#include "include/gpu/ganesh/mtl/GrMtlDirectContext.h"

#import <Metal/Metal.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>

namespace {

using namespace XOS::Picasso::Benchmark;

/**
 * @brief Flushes and submits every frame to Metal and optionally waits for completion.
 * @param gpu Ganesh Metal context.
 * @param surface Offscreen render target.
 * @param wait Whether the CPU must wait for all prior GPU work to finish.
 */
void Submit(GrDirectContext& gpu, SkSurface& surface, bool wait) {
    gpu.flush(&surface);
    if (!gpu.submit(wait ? GrSyncCpu::kYes : GrSyncCpu::kNo)) {
        throw std::runtime_error("Metal submission failed");
    }
}

/**
 * @brief Compares four delivery modes and validates every pixel for the entire animation cycle.
 * @param name Scene name.
 * @param scene Renderer-independent workload.
 * @param gpu Metal context using the system device and dedicated command queue.
 * @param surface Single-sample BGRA target.
 */
void Compare(const char* name, Scene scene, GrDirectContext& gpu, const sk_sp<SkSurface>& surface) {
    PicassoFrame               cpu;
    SkiaFrame                  metal(surface);
    std::vector<std::uint32_t> pixels(kFrameWidth * kFrameHeight);
    SkPixmap output(surface->imageInfo(), pixels.data(), kFrameWidth * sizeof(pixels.front()));

    /*
     * Warm shader, texture and path caches and compare GPU output before collecting timings.
     */
    unsigned      maxError   = 0;
    std::uint64_t totalError = 0;
    for (unsigned phase = 0; phase < 16; ++phase) {
        DrawFrame(cpu, scene, phase);
        DrawFrame(metal, scene, phase);
        Submit(gpu, *surface, true);
        if (!surface->readPixels(output, 0, 0)) {
            throw std::runtime_error("Could not read Metal pixels");
        }
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            for (unsigned shift = 0; shift < 32; shift += 8) {
                const auto a          = int((cpu.Pixels()[i] >> shift) & 255u);
                const auto b          = int((pixels[i] >> shift) & 255u);
                const auto difference = static_cast<unsigned>(std::abs(a - b));
                maxError              = std::max(maxError, difference);
                totalError += difference;
            }
        }
    }
    /*
     * The bounded batch explicitly submits each frame, with a CPU wait after each third frame.
     * Rotate the four modes to distribute clock-frequency drift. All modes finish each batch.
     */
    constexpr unsigned                          kFrames  = 48;
    constexpr unsigned                          kBatches = 9;
    std::array<std::array<double, kBatches>, 4> samples{};
    using Clock = std::chrono::steady_clock;
    for (unsigned batch = 0; batch < kBatches; ++batch) {
        for (unsigned turn = 0; turn < samples.size(); ++turn) {
            const unsigned mode  = (batch + turn) % samples.size();
            const auto     start = Clock::now();
            for (unsigned phase = 0; phase < kFrames; ++phase) {
                if (mode == 0) {
                    DrawFrame(cpu, scene, phase);
                } else {
                    DrawFrame(metal, scene, phase);
                    Submit(gpu, *surface, mode != 2 || (phase + 1) % 3 == 0);
                    if (mode == 3 && !surface->readPixels(output, 0, 0)) {
                        throw std::runtime_error("Metal pixel readback failed");
                    }
                }
            }
            samples[mode][batch] =
                std::chrono::duration<double, std::micro>(Clock::now() - start).count() / kFrames;
        }
    }
    for (auto& times : samples) {
        std::ranges::sort(times);
    }
    constexpr auto kMid      = kBatches / 2;
    const double   meanError = double(totalError) / (16 * 4 * pixels.size());
    std::cout << name << " | Picasso " << samples[0][kMid] << " | Metal sync " << samples[1][kMid]
              << " | Metal 3 frames " << samples[2][kMid] << " | Metal sync+read "
              << samples[3][kMid] << " | max delta " << maxError << " | mean " << meanError << '\n';
}
}

/**
 * @brief Runs three identical offscreen UI workloads on the local Metal device.
 * @return Zero for a completed benchmark and nonzero for an unavailable device or failed readback.
 */
int main() {
    @autoreleasepool {
        try {
            id<MTLDevice>       device = MTLCreateSystemDefaultDevice();
            id<MTLCommandQueue> queue  = [device newCommandQueue];
            if (!device || !queue) {
                throw std::runtime_error("Metal device or command queue unavailable");
            }
            GrMtlBackendContext backend;
            backend.fDevice.retain((__bridge const void*)device);
            backend.fQueue.retain((__bridge const void*)queue);
            auto gpu = GrDirectContexts::MakeMetal(backend);
            if (!gpu) {
                throw std::runtime_error("Could not create Ganesh Metal context");
            }
            const auto info = SkImageInfo::Make(
                kFrameWidth, kFrameHeight, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
            const auto surface = SkSurfaces::RenderTarget(gpu.get(), skgpu::Budgeted::kNo, info);
            if (!surface) {
                throw std::runtime_error("Could not allocate single-sample BGRA Metal target");
            }
            std::cout << device.name.UTF8String << " | Ganesh Metal BGRA8 1280x720 | us/frame\n"
                      << std::fixed << std::setprecision(3);
            Compare("Dashboard", Scene::DASHBOARD, *gpu, surface);
            Compare("Vector view", Scene::VECTOR_VIEW, *gpu, surface);
            Compare("Image grid", Scene::IMAGE_GRID, *gpu, surface);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}
