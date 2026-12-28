/**
 * @file execute.cc
 * @brief Bind the runtime Clang compiler and execute native CPU loops.
 */

#include "execute.h"

#include "../../core/host-gaussian.h"
#include "../../core/program-cache.h"
#include "../../core/transfer-plan.h"
#include "compile.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <thread>

#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <dispatch/dispatch.h>
#endif

namespace XOS::Parallix::CppJitLlvm {

namespace {

/**
 * @brief Resolve a fixed compiler path without invoking a shell during discovery.
 * @return Absolute executable path, or an empty string when unavailable.
 */
std::string Compiler() {
    const auto executable = [](const char* path) {
        struct stat info{};
        return path[0] == '/' && stat(path, &info) == 0 && S_ISREG(info.st_mode) &&
               access(path, X_OK) == 0;
    };
    const auto* configured = std::getenv("PARALLIX_CLANGXX");
    if (configured && *configured) {
        return executable(configured) ? configured : "";
    }
    for (const auto* candidate :
         {"/usr/bin/clang++",
          "/usr/local/bin/clang++",
          "/opt/homebrew/opt/llvm/bin/clang++",
          "/usr/local/swift/usr/bin/clang++"}) {
        if (executable(candidate)) {
            return candidate;
        }
    }
    return {};
}

/**
 * @brief Retain compiled code and runtime bindings throughout one replay.
 */
struct Launch {
    /**
     * @brief Native loop retained across cache eviction.
     */
    std::shared_ptr<Entry> entry_;

    /**
     * @brief Packed scalar, shape and table words shared by workers.
     */
    std::vector<unsigned int> arguments_;

    /**
     * @brief Physical array bases in declaration order.
     */
    std::vector<void*> arrays_;

    /**
     * @brief Independent lanes or complete groups assigned across workers.
     */
    std::uint32_t count_;

    /**
     * @brief Number of nonempty contiguous ranges.
     */
    std::size_t workers_;
};

/**
 * @brief Execute one disjoint interval of a validated program.
 * @param context Pointer to a retained Launch valid through completion.
 * @param worker Zero-based interval index.
 */
void RunRange(void* context, std::size_t worker) noexcept {
    const auto& launch = *static_cast<const Launch*>(context);
    const auto  count  = static_cast<std::uint64_t>(launch.count_);
    const auto  first  = count * worker / launch.workers_;
    const auto  last   = count * (worker + 1) / launch.workers_;
    launch.entry_.get()(
        static_cast<unsigned int>(first),
        static_cast<unsigned int>(last),
        launch.arrays_.data(),
        launch.arguments_.data(),
        &Detail::HostInverseError,
        &Detail::HostInverseError64);
}

/**
 * @brief Execute an optimized lane loop, joining before the next dependent task.
 * @param launch Fresh bindings and an independently retained executable.
 * @throws std::system_error For worker creation failure.
 */
void Execute(Launch& launch) {
    if (launch.workers_ == 1) {
        RunRange(&launch, 0);
        return;
    }

    /*
     * Reuse the system worker pool on Apple platforms. Every parallel call
     * completes before the caller may replace bindings or unload the module.
     */
#if defined(__APPLE__)
    const auto queue = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
    dispatch_apply_f(launch.workers_, queue, &launch, RunRange);
#elif defined(__cpp_lib_jthread)
    std::vector<std::jthread> threads;
    for (std::size_t i = 1; i < launch.workers_; ++i) {
        threads.emplace_back(RunRange, &launch, i);
    }
    RunRange(&launch, 0);
#else
    for (std::size_t i = 0; i < launch.workers_; ++i) {
        RunRange(&launch, i);
    }
#endif
}

}

/**
 * @brief Discover the host target when a Clang executable is present.
 * @return One host entry or an empty list. Compilation errors are reported at launch.
 */
std::vector<std::string> DeviceNames() {
    if (Compiler().empty()) {
        return {};
    }
    return {"Host CPU (Clang/LLVM)"};
}

/**
 * @brief Create a synchronous native executor with a device-local module cache.
 * @param ordinal Zero for the host processor.
 * @return A callable owning its compiler selection and sharing compiled modules.
 * @throws std::invalid_argument If the device or compiler is unavailable.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    const auto compiler = Compiler();
    if (ordinal || compiler.empty()) {
        throw std::invalid_argument(
            "cpp-jit-llvm unavailable. Set PARALLIX_CLANGXX to an absolute clang++ path.");
    }
    auto cache = std::make_shared<Detail::ProgramCache<std::shared_ptr<Entry>>>();
    return [compiler, cache](std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
        if (!Detail::HasWork(batch, "cpp-jit-llvm", MathMode::WARP_CPU)) {
            return;
        }

        /*
         * Prepare every kernel before the first write. Even long iterations
         * reuse the argument blocks and keep compiler work off the hot path.
         */
        std::vector<Launch> launches;
        const auto          cores = std::max(1u, std::thread::hardware_concurrency());
        for (const auto& item : batch) {
            const auto& kernel   = item.kernel_;
            const auto& dispatch = item.dispatch_;
            auto&       launch   = launches.emplace_back();
            launch.entry_        = cache->Get(kernel, dispatch, [&](const Kernel& lowered) {
                return Compile(lowered, compiler);
            });
            launch.arguments_    = PackArguments(dispatch);
            for (const auto& range :
                 Detail::BindStorage(kernel, dispatch, std::numeric_limits<std::size_t>::max())) {
                launch.arrays_.push_back(range.bytes_.data());
            }

            /*
             * Short vectorizable loops need larger chunks than long branchy
             * kernels to amortize the cost of scheduling parallel work.
             */
            const auto grain = kernel.Nodes().size() > 64 ? 1024u : 32768u;
            launch.count_    = Detail::HostWorkItems(kernel, dispatch.count_);
            launch.workers_  = std::min(cores, 1u + (dispatch.count_ - 1) / grain);
        }
        for (std::uint32_t iteration = 0; iteration < repeats; ++iteration) {
            for (auto& launch : launches) {
                Execute(launch);
            }
        }
    };
}

}  // namespace XOS::Parallix::CppJitLlvm
