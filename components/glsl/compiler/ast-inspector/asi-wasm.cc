/**
 * @file asi-wasm.cc
 * @brief Exposes the compiler, Program validation and AST serializer to a Web Worker.
 */

#include "asi-data.h"
#include "compiler.h"
#include "preprocess-cxxwrap.h"
#include <array>
#include <exception>
#include <memory>
#include <sstream>
#include <string>

namespace {

std::array<std::unique_ptr<GLSL::Compiler>, 2> compilers;
std::array<GLSL::Program, 2>                   programs;
std::string                                    ast_json;
std::string                                    diagnostics;
std::string                                    semantic_error;
std::string                                    link_error;

GLSL::Compiler& AstiBrowserCompiler(unsigned slot) {
    auto& compiler = compilers[slot];
    if (!compiler) {
        compiler = std::make_unique<GLSL::Compiler>();
        compiler->GetPreprocessor().SetIncludeEnabled(false);
    }
    return *compiler;
}

const char* AstiSourceName(GLSL::IrShaderStage stage) {
    using Stage = GLSL::IrShaderStage;
    switch (stage) {
    case Stage::EShLangVertex:   return "playground.vert";
    case Stage::EShLangFragment: return "playground.frag";
    case Stage::EShLangCompute:  return "playground.comp";
    default:                     return "playground.glsl";
    }
}

std::string AstiFormatDiagnostic(const GLSL::ProgramDiagnostic& diagnostic) {
    std::string text = diagnostic.file_;
    if (diagnostic.line_ > 0) {
        if (!text.empty()) {
            text += ':';
        }
        text += std::to_string(diagnostic.line_);
        if (diagnostic.column_ > 0) {
            text += ':' + std::to_string(diagnostic.column_);
        }
    }
    if (!text.empty()) {
        text += ": ";
    }
    text += diagnostic.message_;
    return text;
}

}  // namespace

extern "C" {

/**
 * @brief Compiles one stage and retains its Program for the current validation batch.
 * @param source Borrowed UTF-8 bytes in WebAssembly memory.
 * @param length Byte count.
 * @param stage Shader stage ordinal.
 * @param slot Compiler instance for this stage, either zero or one.
 * @return One when an AST exists, including when Program semantic validation fails.
 */
int asi_compile(const char* source, unsigned length, unsigned stage, unsigned slot) {
    ast_json.clear();
    diagnostics.clear();
    semantic_error.clear();
    if (slot >= programs.size() ||
        stage >= static_cast<unsigned>(GLSL::IrShaderStage::EShLangCount)) {
        diagnostics = "Unknown shader stage or compiler slot.";
        return 0;
    }
    programs[slot] = {};
    try {
        GLSL::CompileOptions options;
        options.stage_           = static_cast<GLSL::IrShaderStage>(stage);
        options.source_name_     = AstiSourceName(options.stage_);
        options.default_version_ = 450;
        auto&      compiler      = AstiBrowserCompiler(slot);
        const auto program       = compiler.Compile(std::string_view(source, length), options);
        diagnostics.assign(compiler.GetDiagnostics());
        if (!program) {
            if (diagnostics.empty()) {
                diagnostics = "The compiler did not produce an AST.";
            }
            return 0;
        }
        if (const auto diagnostic = program.CheckSemantics()) {
            semantic_error = AstiFormatDiagnostic(*diagnostic);
        }
        std::ostringstream stream;
        GLSL::WriteAstInspectorData(
            stream, program.GetRoot(), compiler.GetPreprocessedSource(), options.source_name_);
        ast_json       = std::move(stream).str();
        programs[slot] = program;
        return 1;
    } catch (const std::exception& error) {
        diagnostics = error.what();
    } catch (...) {
        diagnostics = "The compiler could not complete this request.";
    }
    return 0;
}

/**
 * @brief Runs Program linkage on the stage slots populated by this batch.
 * @param count One for an independent shader or two for a graphics pair.
 * @return UTF-8 diagnostic or an empty string when the checked link rules pass.
 */
const char* asi_check_link(unsigned count) {
    link_error.clear();
    try {
        if (count == 0 || count > programs.size()) {
            link_error = "Invalid stage count for Program link checking.";
        } else if (const auto diagnostic = GLSL::Program::CheckLink(programs.data(), count)) {
            link_error = AstiFormatDiagnostic(*diagnostic);
        }
    } catch (const std::exception& error) {
        link_error = error.what();
    } catch (...) {
        link_error = "The Program link checker could not complete this request.";
    }
    return link_error.c_str();
}

/** @return UTF-8 JSON valid until the next stage compile call. */
const char* asi_ast() {
    return ast_json.c_str();
}

/** @return UTF-8 parser or preprocessor diagnostics valid until the next stage compile call. */
const char* asi_diagnostics() {
    return diagnostics.c_str();
}

/** @return UTF-8 Program semantic diagnostic valid until the next stage compile call. */
const char* asi_semantic_error() {
    return semantic_error.c_str();
}

}  // extern "C"
