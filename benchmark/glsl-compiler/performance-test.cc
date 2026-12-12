/**
 * @file performance-test.cc
 * @brief Measures validated SPIR-V lowering and upstream scratch allocations independently of
 * parsing.
 */

#include "performance-test.h"
#include "../../components/glsl/compiler/compiler.h"
#include "../../components/glsl/compiler/program/codegen/emitter/spir-v/spirv-emitter.h"

#include <chrono>
#include <iostream>
#include <memory_resource>

namespace XOS::Glsl::Test {
namespace {

/**
 * @brief Tracks the single-threaded benchmark's arena fallback and restores the upstream resource
 * on exit.
 */
class ScratchMeter final : public std::pmr::memory_resource {
public:

    /**
     * @brief Installs the counter after the compiler and output buffer have been warmed up.
     */
    ScratchMeter() noexcept : previous_(std::pmr::set_default_resource(this)) {
    }

    /**
     * @brief Restores the original process-wide resource on every exit path.
     */
    ~ScratchMeter() override {
        std::pmr::set_default_resource(previous_);
    }

    /**
     * @brief Checks all measured invocations before integer averaging.
     * @return True when the emitter never fell back to an upstream resource.
     */
    bool Empty() const noexcept {
        return requests_ == 0;
    }

    /**
     * @brief Reports upstream requests and bytes per translation.
     * @param count Number of complete translations.
     */
    void Report(unsigned count) const {
        std::cout << requests_ / count << " upstream PMR allocations, " << bytes_ / count
                  << " bytes per compute AST\n";
    }

private:

    /**
     * @brief Counts only allocations beyond the emitter's stack slab.
     * @param bytes Requested byte count.
     * @param alignment Required alignment in bytes.
     * @return Storage owned by the upstream resource.
     * @throws std::bad_alloc If upstream allocation fails.
     */
    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        ++requests_;
        bytes_ += bytes;
        return previous_->allocate(bytes, alignment);
    }

    /**
     * @brief Returns a previously counted block.
     * @param block Original allocation.
     * @param bytes Original size.
     * @param alignment Original alignment.
     */
    void do_deallocate(void* block, std::size_t bytes, std::size_t alignment) override {
        previous_->deallocate(block, bytes, alignment);
    }

    /**
     * @brief Checks resource identity.
     * @param other Resource to compare.
     * @return True only for this counter.
     */
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return &other == this;
    }

    /**
     * @brief Borrowed original resource and cumulative request and byte counts.
     */
    std::pmr::memory_resource* previous_;
    std::size_t                requests_ = 0;
    std::size_t                bytes_    = 0;
};

}

/**
 * @brief Measures a kernel with repeated operands and many unique constants.
 * @return True when every translation succeeds and preserves the original buffer and final words.
 */
bool MeasureCompute() {
    std::string source =
        "#version 450\nlayout(local_size_x=8) in;\n"
        "layout(std430,binding=1) buffer Block { uint data[]; } buf;\n"
        "void main(){uint i=gl_GlobalInvocationID.x;uint x=buf.data[i];\n";
    for (unsigned i = 0; i < 128; ++i) {
        source += "x=(x*33u)^" + std::to_string(i * 65537u + 17) + "u;\n";
    }
    source += "buf.data[i]=x;}";
    GLSL::Compiler       compiler;
    GLSL::CompileOptions options;
    options.stage_                     = GLSL::IrShaderStage::EShLangCompute;
    options.target_                    = GLSL_TARGET_VULKAN_1_2;
    const auto                 program = compiler.Compile(source, options);
    std::vector<std::uint32_t> words;
    if (!program || !SpirvEmitter::Generate(program, words)) {
        return false;
    }

    /*
     * Keep file I/O, parsing, program checks and the initial output allocation outside the timer.
     */
    const auto         expected    = words;
    const auto*        buffer      = words.data();
    constexpr unsigned kIterations = 2000;
    ScratchMeter       meter;
    const auto         start = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < kIterations; ++i) {
        if (!SpirvEmitter::GenerateValidated(program, words) || buffer != words.data()) {
            return false;
        }
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::cout << std::chrono::duration<double, std::nano>(elapsed).count() / kIterations
              << " ns per validated compute AST\n";
    meter.Report(kIterations);
    return meter.Empty() && expected == words;
}

}
