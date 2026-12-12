/**
 * @file vulkan-main.cc
 * @brief Compiles one GLSL translation unit into a Vulkan SPIR-V file.
 */

#include "compiler.h"
#include "preprocesser/preprocess-cxxwrap.h"
#include "program/codegen/emitter/spir-v/spirv-emitter.h"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Stage = GLSL::IrShaderStage;

/**
 * @brief Short names in frontend stage order, also used for filename suffixes.
 */
constexpr std::string_view kStages[] = {
    "vert",
    "tesc",
    "tese",
    "geom",
    "frag",
    "comp",
    "rgen",
    "rint",
    "rahit",
    "rchit",
    "rmiss",
    "rcall",
    "task",
    "mesh"};
static_assert(std::size(kStages) == static_cast<unsigned>(Stage::EShLangCount));

/**
 * @brief Compiles a single complete shader before opening the output file.
 * @param argc Number of command-line arguments.
 * @param argv Executable name followed by compilation flags and source filename.
 * @return Zero on success, one for compiler or I/O failure, two for unsupported options.
 */
int Compile(int argc, char** argv) {
    std::string_view     input, output, suffix;
    GLSL::CompileOptions options;
    options.target_          = GLSL_TARGET_VULKAN_1_0;
    options.default_version_ = 110;
    using Emitter            = XOS::Glsl::SpirvEmitter;
    auto           version   = Emitter::Version::AUTOMATIC;
    GLSL::Compiler compiler;
    bool           optimize = false;
    bool           vulkan   = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "-V") {
            vulkan = true;
        } else if (option.starts_with("-D") && option.size() > 2) {
            const auto definition = option.substr(2);
            const auto separator  = definition.find('=');
            if (!separator || definition.find_first_of("\r\n") != std::string_view::npos) {
                return 2;
            }
            if (separator == std::string_view::npos) {
                compiler.GetPreprocessor().AddDefine(definition);
            } else {
                compiler.GetPreprocessor().AddDefine(
                    definition.substr(0, separator), definition.substr(separator + 1));
            }
        } else if (option == "-g0") {
            /*
             * Debug records are already omitted by the binary emitter.
             */
            continue;
        } else if (option == "-Os") {
            optimize = true;
        } else if (option == "-S" && i + 1 < argc && suffix.empty()) {
            suffix = argv[++i];
        } else if (option == "-o" && i + 1 < argc && output.empty()) {
            output = argv[++i];
        } else if (option == "--target-env" && i + 1 < argc) {
            const std::string_view target = argv[++i];
            if (target == "spirv1.4") {
                version = Emitter::Version::SPIRV_1_4;
            } else if (target == "vulkan1.0") {
                options.target_ = GLSL_TARGET_VULKAN_1_0;
            } else if (target == "vulkan1.1") {
                options.target_ = GLSL_TARGET_VULKAN_1_1;
            } else if (target == "vulkan1.2") {
                options.target_ = GLSL_TARGET_VULKAN_1_2;
            } else if (target == "vulkan1.3") {
                options.target_ = GLSL_TARGET_VULKAN_1_3;
            } else {
                return 2;
            }
        } else if (!option.starts_with('-') && input.empty()) {
            input = option;
        } else {
            return 2;
        }
    }
    if (!vulkan || input.empty() || output.empty() || input == output) {
        return 2;
    }
    if (suffix.empty() && input.rfind('.') != std::string_view::npos) {
        suffix = input.substr(input.rfind('.') + 1);
    }
    options.stage_ = Stage::EShLangCount;
    for (unsigned i = 0; i < std::size(kStages); ++i) {
        if (suffix == kStages[i]) {
            options.stage_ = static_cast<Stage>(i);
            break;
        }
    }
    if (options.stage_ == Stage::EShLangCount ||
        (version == Emitter::Version::SPIRV_1_4 && options.target_ < GLSL_TARGET_VULKAN_1_1) ||
        (options.stage_ >= Stage::EShLangRayGen && options.target_ < GLSL_TARGET_VULKAN_1_2 &&
         version == Emitter::Version::AUTOMATIC)) {
        return 2;
    }

    if (options.target_ == GLSL_TARGET_VULKAN_1_1 && version == Emitter::Version::AUTOMATIC) {
        version = Emitter::Version::SPIRV_1_3;
    }

    /*
     * Refuse paths that alias the input through a hard link, symlink or relative name.
     */
    const std::filesystem::path destination(output);
    if (std::filesystem::exists(destination) && std::filesystem::equivalent(input, destination)) {
        return 2;
    }
    std::ifstream stream(std::filesystem::path(input), std::ios::binary);
    if (!stream) {
        std::cerr << "Cannot open " << input << '\n';
        return 1;
    }
    const std::string source{std::istreambuf_iterator<char>(stream), {}};
    if (stream.bad()) {
        std::cerr << "Cannot read " << input << '\n';
        return 1;
    }
    options.source_name_ = input;
    if (optimize) {
        compiler.UseDefaultOptimization();
    }
    const auto program = compiler.Compile(source, options);
    if (!program) {
        std::cerr << input << " " << compiler.GetDiagnostics() << '\n';
        return 1;
    }
    std::vector<std::uint32_t> words;
    GLSL::Codegen::Diagnostic  diagnostic;
    if (!Emitter::Generate(program, words, &diagnostic, version)) {
        std::cerr << input << ':' << diagnostic.line_ << ':' << diagnostic.column_ << " "
                  << diagnostic.message_ << '\n';
        return 1;
    }
    std::ofstream binary(destination, std::ios::binary);
    binary.write(
        reinterpret_cast<const char*>(words.data()),
        std::streamsize(words.size() * sizeof(words.front())));
    binary.close();
    if (!binary) {
        std::cerr << "Cannot write " << output << '\n';
        return 1;
    }
    return 0;
}

}

/**
 * @brief Reports unsupported flags and unexpected file-system or allocation failures.
 * @param argc Command-line argument count.
 * @param argv Argument vector passed to the shader compiler.
 * @return Process status from the compiler or one on exception.
 */
int main(int argc, char** argv) {
    try {
        const int status = Compile(argc, argv);
        if (status == 2) {
            std::cerr << "Usage: glsl-vk -V [-g0] [-Os] [-Dname[=value]] [--target-env "
                         "vulkan1.0..vulkan1.3] [--target-env spirv1.4] "
                         "[-S stage] input -o output.spv\n";
        }
        return status;
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
