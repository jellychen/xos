/**
 * @file pp-test.cc
 * @brief Command-line driver for the standalone GLSL preprocessor.
 */

#include <fstream>
#include <climits>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
#include "preprocess-cxxwrap.h"

/**
 * @brief Reads shader input, applies CLI options and writes preprocessed source and diagnostics.
 *
 * @param argc Number of command-line arguments, including the executable name.
 * @param argv Borrowed array of argc NUL-terminated command-line arguments.
 * @return 0 when all requested work succeeds; nonzero for invalid arguments or a failed operation.
 */
int main(int argc, char** argv) {
    GLSL::Preprocessor       processor;
    std::vector<std::string> filenames;
    bool                     sourceNameSet = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--es") {
            processor.SetGles();
        } else if (arg == "--default-version" && i + 1 < argc) {
            const char* text    = argv[++i];
            char*       end     = nullptr;
            const long  version = std::strtol(text, &end, 10);
            if (!*text || *end || version < 0 || version > INT_MAX) {
                std::cerr << "Invalid default version: " << text << '\n';
                return 2;
            }
            processor.SetDefaultVersion(static_cast<int>(version));
        } else if (arg == "--preprocess-only") {
            processor.SetPreprocessOnly();
        } else if (arg == "--glslang-compatible") {
            processor.SetGlslangCompatibility();
        } else if (arg == "--stage" && i + 1 < argc) {
            const std::string_view     stage(argv[++i]);
            constexpr std::string_view stages[] = {
                "vert",
                "frag",
                "geom",
                "tesc",
                "tese",
                "comp",
                "rgen",
                "rint",
                "rahit",
                "rchit",
                "rmiss",
                "rcall",
                "mesh",
                "task"};
            bool found = false;
            for (int index = 0; index < 14; ++index) {
                if (stage == stages[index]) {
                    processor.SetShaderStage(static_cast<GLSL::ShaderStage>(index));
                    found = true;
                    break;
                }
            }

            if (!found) {
                std::cerr << "Invalid shader stage: " << stage << '\n';
                return 2;
            }
        } else if (arg == "--mesa") {
            processor.SetMesaCompatibility();
        } else if (arg == "--disable-line-continuations") {
            processor.SetDisableLineContinuations();
        } else if (arg == "--reject-macro-defined") {
            processor.SetRejectMacroDefined();
        } else if (arg == "--allow-comment-continuations") {
            processor.SetAllowCommentContinuations();
        } else if (arg == "--extension" && i + 1 < argc) {
            processor.AddExtension(argv[++i]);
        } else if ((arg == "--define" || arg == "--locked-define") && i + 1 < argc) {
            const std::string_view definition(argv[++i]);
            const auto             equal = definition.find('=');
            processor.AddDefine(
                definition.substr(0, equal),
                equal == std::string_view::npos ? std::string_view("1")
                                                : definition.substr(equal + 1),
                arg == "--define");
        } else if (arg == "--disable-includes") {
            processor.SetIncludeEnabled(false);
        } else if (arg == "--include-directory" && i + 1 < argc) {
            processor.AddIncludeDirectory(argv[++i]);
        } else if (arg == "--source-name" && i + 1 < argc) {
            processor.SetSourceName(argv[++i]);
            sourceNameSet = true;
        } else if (arg == "--max-include-depth" && i + 1 < argc) {
            const char*         text  = argv[++i];
            char*               end   = nullptr;
            const unsigned long depth = std::strtoul(text, &end, 10);
            if (!*text || *end || *text == '-' || depth > 1024) {
                std::cerr << "Invalid include depth: " << text << '\n';
                return 2;
            }
            processor.SetMaxIncludeDepth(depth);
        } else if (arg == "--help") {
            std::cout << "Usage: glsl-pp [--es] [--default-version NUMBER] [--extension GL_NAME] "
                         "[--preprocess-only] [--mesa] [--glslang-compatible] [--stage STAGE] "
                         "[--disable-line-continuations] [--allow-comment-continuations] "
                         "[--reject-macro-defined] [--define NAME[=VALUE]] "
                         "[--locked-define NAME[=VALUE]] [--disable-includes] "
                         "[--include-directory DIR] [--source-name FILE] [--max-include-depth N] "
                         "[file|-]...\n";
            return 0;
        } else if (arg == "-" || arg.empty() || arg[0] != '-') {
            filenames.push_back(arg);
        } else {
            std::cerr << "Unexpected argument: " << arg << '\n';
            return 2;
        }
    }

    if (filenames.empty()) {
        filenames.push_back("-");
    }

    if (!sourceNameSet && filenames.front() != "-") {
        processor.SetSourceName(filenames.front());
    }
    std::vector<std::string> sourceParts;
    for (const auto& filename : filenames) {
        std::ifstream file;
        std::istream* input = &std::cin;
        if (filename != "-" && !filename.empty()) {
            file.open(filename, std::ios::binary);
            if (!file) {
                std::cerr << "Cannot open: " << filename << '\n';
                return 2;
            }
            input = &file;
        }
        sourceParts.emplace_back(
            std::istreambuf_iterator<char>(*input), std::istreambuf_iterator<char>());
        if (input->bad()) {
            std::cerr << "Cannot read input\n";
            return 2;
        }
    }
    std::vector<std::string_view> sources;
    sources.reserve(sourceParts.size());
    for (const auto& part : sourceParts) {
        sources.emplace_back(part);
    }

    const bool success = processor.ProcessSources(sources);
    std::cout << processor.GetSource();
    std::cerr << processor.GetDiagnostics();
    return success ? 0 : 1;
}
