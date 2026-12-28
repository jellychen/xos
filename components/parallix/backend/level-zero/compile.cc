/**
 * @file compile.cc
 * @brief Invoke Intel's offline compiler in memory without intermediate files.
 */

#include "compile.h"

#include "source.h"

#include <cstring>
#include <mutex>
#include <stdexcept>

#if __has_include(<ocloc_api.h>)
#include <ocloc_api.h>
#else
#include <ocloc/ocloc_api.h>
#endif

namespace XOS::Parallix::LevelZero {
namespace {

/**
 * @brief Release all ocloc outputs after copying the requested binary or log.
 */
struct Outputs {
    /**
     * @brief Number of files and parallel arrays returned by oclocInvoke.
     */
    std::uint32_t  count_ = 0;
    std::uint8_t** data_  = nullptr;
    std::uint64_t* sizes_ = nullptr;
    char**         names_ = nullptr;

    /**
     * @brief Return all files to the compiler, including partial outputs on failure.
     */
    ~Outputs() {
        if (data_) {
            oclocFreeOutput(&count_, &data_, &sizes_, &names_);
        }
    }
};

}

/**
 * @brief Request SPIR-V intermediate language for the selected Intel GPU.
 * @param kernel Validated scalar graph.
 * @param target Architecture or hexadecimal PCI device identifier.
 * @return Binary words ready for zeModuleCreate.
 * @throws std::invalid_argument On an invalid target or unsupported graph.
 * @throws std::runtime_error On a failed build or invalid binary.
 */
std::vector<std::uint32_t> Compile(const Kernel& kernel, std::string_view target) {
    if (target.empty() || target.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Invalid ocloc target");
    }
    const auto          source = Generate(kernel);
    const std::string   device(target);
    const auto*         bytes  = reinterpret_cast<const std::uint8_t*>(source.c_str());
    const std::uint64_t size   = source.size() + 1;
    const char*         name   = "parallix.cl";
    const char*         args[] = {
        "ocloc",
        "compile",
        "-q",
        "-spv_only",
        "-device",
        device.c_str(),
        "-file",
        name,
        "-options",
        "-cl-std=CL1.2"};

    /*
     * ocloc is a process-wide compiler entry. Serialize compiler calls
     * independently of device execution and cache lookup.
     */
    static std::mutex compiler;
    std::lock_guard   lock(compiler);
    Outputs           files;
    const auto        status = oclocInvoke(
        std::size(args),
        args,
        1,
        &bytes,
        &size,
        &name,
        0,
        nullptr,
        nullptr,
        nullptr,
        &files.count_,
        &files.data_,
        &files.sizes_,
        &files.names_);
    std::string diagnostic;
    for (std::uint32_t i = 0; i < files.count_; ++i) {
        const std::string_view filename(files.names_[i]);
        const auto             length = files.sizes_[i];
        if (filename == "stdout.log" && length) {
            diagnostic.assign(reinterpret_cast<const char*>(files.data_[i]), length);
        }
        if (status == OCLOC_SUCCESS && filename.ends_with(".spv") && length >= 20 &&
            !(length % 4)) {
            std::vector<std::uint32_t> result(length / 4);
            std::memcpy(result.data(), files.data_[i], length);
            if (result[0] == 0x07230203) {
                return result;
            }
        }
    }
    throw std::runtime_error(
        "ocloc did not produce SPIR-V (" + std::to_string(status) + ") " + diagnostic);
}

}  // namespace XOS::Parallix::LevelZero
