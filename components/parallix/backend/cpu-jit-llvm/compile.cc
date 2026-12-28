/**
 * @file compile.cc
 * @brief Compile and load optimized host code on demand.
 */

#include "compile.h"

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <dlfcn.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <crt_externs.h>
#endif

namespace XOS::Parallix::CppJitLlvm {

namespace {

/**
 * @brief Own a private working directory until the shared module has been loaded.
 */
class Workspace final {
public:

    /**
     * @brief Create a unique directory with owner-only permissions.
     * @throws std::system_error If temporary storage is unavailable.
     */
    Workspace() {
        auto pattern = (std::filesystem::temp_directory_path() / "parallix-llvm-XXXXXX").string();
        if (!mkdtemp(pattern.data())) {
            throw std::system_error(errno, std::generic_category(), "LLVM temporary directory");
        }
        path_ = std::move(pattern);
    }

    /**
     * @brief Remove generated files even when the compiler or loader fails.
     */
    ~Workspace() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    /**
     * @brief Absolute private directory containing only this compilation.
     */
    std::filesystem::path path_;
};

/**
 * @brief Invoke Clang without a shell and wait for the isolated compilation.
 * @param compiler Absolute clang++ executable path.
 * @param input Generated translation unit.
 * @param output Destination shared object.
 * @throws std::system_error For process creation or wait failures.
 * @throws std::runtime_error When compilation fails.
 */
void Optimize(const std::string& compiler, const std::string& input, const std::string& output) {
    /*
     * Keep IEEE comparisons, explicit rounding and signed zero semantics.
     * Native instruction selection and vectorization are local to this host.
     */
    std::vector<std::string> options{
        compiler,
        "-std=c++20",
        "-O3",
        "-fPIC",
        "-fno-math-errno",
        "-ffp-contract=off",
        "-fvisibility=hidden",
        "-fno-exceptions",
        "-fno-rtti",
        "-nostdinc++",
        "-nostdlib++",
#if defined(__aarch64__) || defined(__arm64__)
        "-mcpu=native",
#elif defined(__x86_64__) || defined(__i386__)
        "-march=native",
#endif
#if defined(__APPLE__)
        "-dynamiclib",
#else
        "-shared",
#endif
        input,
        "-o",
        output,
        "-lm"};
    std::vector<char*> args;
    for (auto& option : options) {
        args.push_back(option.data());
    }
    args.push_back(nullptr);
    pid_t pid{};
#if defined(__APPLE__)
    auto environment = *_NSGetEnviron();
#else
    auto environment = environ;
#endif
    const auto error =
        posix_spawn(&pid, compiler.c_str(), nullptr, nullptr, args.data(), environment);
    if (error) {
        throw std::system_error(error, std::generic_category(), "Cannot start clang++");
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            throw std::system_error(errno, std::generic_category(), "Waiting for clang++");
        }
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status)) {
        throw std::runtime_error("cpp-jit-llvm compilation failed. See Clang diagnostics.");
    }
}

}

/**
 * @brief Compile a graph once for the current host using the LLVM optimizer.
 * @param kernel Kernel with physical array addressing.
 * @param compiler Absolute clang++ path fixed when the executor was created.
 * @return Callable entry retaining its module until the last reference is released.
 * @throws std::runtime_error For compilation, temporary storage or loading failure.
 */
std::shared_ptr<Entry> Compile(const Kernel& kernel, const std::string& compiler) {
    const auto      source = Generate(kernel);
    const Workspace workspace;
    const auto      input  = workspace.path_ / "kernel.cc";
    const auto      output = workspace.path_ / "kernel.so";
    std::ofstream   stream;
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream.open(input);
    stream << source;
    stream.close();
    Optimize(compiler, input.string(), output.string());

    /*
     * Resolve against this module only. POSIX keeps its mappings alive after
     * unlink, so the cache holds executable code without temporary files.
     */
    void* handle = dlopen(output.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        throw std::runtime_error(std::string("Cannot load LLVM kernel: ") + dlerror());
    }
    std::shared_ptr<void> owner(handle, [](void* module) { dlclose(module); });
    auto*                 entry = reinterpret_cast<Entry*>(dlsym(handle, "compute_main"));
    if (!entry) {
        throw std::runtime_error("LLVM kernel has no compute_main entry");
    }
    return std::shared_ptr<Entry>(owner, entry);
}

}  // namespace XOS::Parallix::CppJitLlvm
