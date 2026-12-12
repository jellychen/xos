/**
 * @file asi-main.cc
 * @brief Compiles a shader and exports a standalone AST inspector.
 */

#include "asi-inspector.h"
#include "compiler.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>

namespace {

/**
 * @brief Infers the shader stage from a conventional filename suffix; defaults to vertex.
 * @param extension Input suffix including its dot.
 * @return Stage passed to the compiler.
 */
GLSL::IrShaderStage AstiStage(std::string_view extension) {
    using Stage                                           = GLSL::IrShaderStage;
    constexpr std::pair<std::string_view, Stage> stages[] = {
        { ".frag",       Stage::EShLangFragment},
        { ".comp",        Stage::EShLangCompute},
        { ".geom",       Stage::EShLangGeometry},
        { ".tesc",    Stage::EShLangTessControl},
        { ".tese", Stage::EShLangTessEvaluation},
        { ".rgen",         Stage::EShLangRayGen},
        { ".rint",      Stage::EShLangIntersect},
        {".rahit",         Stage::EShLangAnyHit},
        {".rchit",     Stage::EShLangClosestHit},
        {".rmiss",           Stage::EShLangMiss},
        {".rcall",       Stage::EShLangCallable},
        { ".mesh",           Stage::EShLangMesh},
        { ".task",           Stage::EShLangTask},
    };
    for (const auto& entry : stages) {
        if (entry.first == extension) {
            return entry.second;
        }
    }
    return Stage::EShLangVertex;
}

}  // namespace

/**
 * @brief Exports one shader passed on the command line.
 * @param argc Argument count.
 * @param argv Program, source path, and HTML path.
 * @return Zero on success or nonzero on usage, compile or write failure.
 */
int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: glsl-asti <shader> <output.html>\n";
        return 2;
    }
    const std::filesystem::path input(argv[1]);
    std::ifstream               stream(input, std::ios::binary);
    if (!stream) {
        std::cerr << "Cannot open shader: " << input << '\n';
        return 1;
    }
    const std::string source{std::istreambuf_iterator<char>(stream), {}};
    if (stream.bad()) {
        std::cerr << "Cannot read shader: " << input << '\n';
        return 1;
    }
    GLSL::Compiler       compiler;
    GLSL::CompileOptions options;
    options.source_name_ = argv[1];
    options.stage_       = AstiStage(input.extension().string());
    const auto program   = compiler.Compile(source, options);
    if (!program) {
        std::cerr << compiler.GetDiagnostics() << '\n';
        return 1;
    }
    const auto error = GLSL::WriteAstInspector(
        argv[2], program.GetRoot(), compiler.GetPreprocessedSource(), input.filename().string());
    if (error) {
        std::cerr << "Cannot write inspector: " << error.message() << '\n';
        return 1;
    }
}
