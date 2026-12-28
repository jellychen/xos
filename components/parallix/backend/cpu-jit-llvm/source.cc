/**
 * @file source.cc
 * @brief Emit standalone C++20 for LLVM loop optimization.
 */

#include "source.h"

#include "../../core/ir/recording.h"
#include "../../core/ir/statements.h"

namespace XOS::Parallix::CppJitLlvm {

/**
 * @brief Generate a C++ loop for a half-open range of lanes.
 * @param kernel Validated graph with physical addressing.
 * @return Source for a native compute_main entry.
 * @throws std::invalid_argument For an unsupported graph.
 */
std::string Generate(const Kernel& kernel) {
    CheckSupport(kernel, "cpp-jit-llvm", MathMode::WARP_CPU);

    /*
     * Keep the translation unit independent of C++ headers. Numeric slots
     * and fixed intrinsic spellings are the only tokens derived from nodes.
     */
    if (kernel.HasCollectives()) {
        return Generate(Detail::Recording::LowerGroups(kernel));
    }
    std::string source = R"cpp(
#ifndef __clang__
#error Parallix requires Clang and LLVM
#endif
        extern "C" int    raise(int);
        extern "C" float  sinf(float), cosf(float);
        extern "C" double sin(double), cos(double);
#if defined(__APPLE__)
        /*
         * Both Darwin paired angle calls return sine first and cosine second.
         */
        template <typename T>
        struct Angle {
            T sine_;
            T cosine_;
        };

        static_assert(sizeof(Angle<float>) == 8 && sizeof(Angle<double>) == 16);
        extern "C" __attribute__((const)) Angle<float> __sincosf_stret(float);
        extern "C" __attribute__((const)) Angle<double> __sincos_stret(double);
#endif
        static_assert(sizeof(float) == 4 && sizeof(unsigned int) == 4);

        static inline float bits(unsigned int word) {
            return __builtin_bit_cast(float, word);
        }

        /*
         * Preserve both halves of a binary64 node without type punning
         * through pointer aliases or introducing an intermediate float.
         */
        static inline double unpack64(unsigned int lo, unsigned int hi) {
            const auto raw = (static_cast<unsigned long long>(hi) << 32) | lo;
            return __builtin_bit_cast(double, raw);
        }

        static inline double unit64(double value) {
            return __builtin_fmin(__builtin_fmax(value, -1.0), 1.0);
        }

        extern "C"
            __attribute__((visibility("default"), no_builtin("sinf", "cosf", "sin", "cos"))) void
            compute_main(
                unsigned int begin,
                unsigned int end,
                void* const* arrays,
                const unsigned int* __restrict launch_args,
                float (*inverse_error)(float, bool) noexcept,
                double (*inverse_error64)(double, bool) noexcept) {
    )cpp";

    /*
     * Validated writable ranges are disjoint. Pass all runtime addresses
     * indirectly so the same native module works with new bindings.
     */
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ == Op::INPUT || node.op_ == Op::BUFFER) {
            const auto id = std::to_string(node.data_);
            source += node.op_ == Op::INPUT ? "const float* __restrict " : "float* __restrict ";
            source += "b" + id + " = static_cast<float*>(arrays[" + id + "]);\n";
        }
    }
    for (std::size_t i = 0; i < kernel.AtomicSlots(); ++i) {
        source += "unsigned int* __restrict a" + std::to_string(i) +
                  " = static_cast<unsigned int*>(arrays[" +
                  std::to_string(kernel.Buffers().size() + i) + "]);\n";
    }
    if (kernel.ScratchWords()) {
        /*
         * A workgroup can expand each private array into 64 disjoint ranges.
         * Do not put large blocks on a worker's bounded call stack.
         */
        constexpr std::size_t kStackWords = 16384;
        if (kernel.ScratchWords() > kStackWords) {
            source += "static thread_local ";
        }
        source += "unsigned int scratch[" + std::to_string(kernel.ScratchWords()) + "];\n";
    }
    source += "for(unsigned int lane=begin;lane<end;++lane){\n";
    source += Detail::EmitStatements(
        kernel,
        {Backend::CPP_JIT_LLVM,
         "bits",
         "unsigned int",
         "float",
         "__builtin_fabsf",
         "__builtin_fminf",
         "__builtin_fmaxf",
         false,
         "f"});
    return source + "}\n}\n";
}

}  // namespace XOS::Parallix::CppJitLlvm
