/**
 * @file program-test.cc
 * @brief Exercises the program view and explicit shader validation.
 */

#include "program.h"
#include "program-semantic-checker.h"
#include "../ast/ir-array-sizes.h"
#include "../ast/ir-nodes.h"
#include "../compiler.h"
#include <array>
#include <iostream>
#include <string>
#include <string_view>

namespace {

/**
 * @brief Exercises a single borrowed view over grouped declarations and overloads.
 * @return True when names, types, source spans and lookups are consistent with the AST.
 */
bool TestProgram() {
    using namespace GLSL;
    using K = Declaration::Kind;
    Compiler   compiler;
    const auto program = compiler.Compile(R"(#version 450
struct Light { vec3 color; float strength; };
uniform Light first, lights[4];
layout(std140, binding=2) uniform Material { vec4 value; } material;
uniform Unnamed { float visible; };
float sampleLight(float);
float sampleLight(float x) { float local = x; return local; }
int sampleLight(int x) { return x; }
void main() {}
)");
    if (!program) {
        return false;
    }

    const std::array<std::string_view, 9> names{
        "Light",
        "first",
        "lights",
        "Material",
        "Unnamed",
        "sampleLight",
        "sampleLight",
        "sampleLight",
        "main",
    };
    const std::array<K, 9> kinds{
        K::STRUCTURE,
        K::VARIABLE,
        K::VARIABLE,
        K::INTERFACE_BLOCK,
        K::INTERFACE_BLOCK,
        K::PROTOTYPE,
        K::FUNCTION,
        K::FUNCTION,
        K::FUNCTION,
    };
    std::size_t index = 0;
    for (const auto declaration : program) {
        if (index == names.size() || declaration.GetName() != names[index] ||
            declaration.GetKind() != kinds[index] || declaration.GetType() == nullptr) {
            return false;
        }
        ++index;
    }
    if (index != names.size()) {
        return false;
    }

    const auto* lights   = program.FindGlobal("lights");
    const auto* material = program.FindGlobal("material");
    const auto  block    = program.FindDeclaration(K::INTERFACE_BLOCK, "Material");
    const auto  shade    = program.FindFunction("sampleLight");
    const auto  proto    = program.FindDeclaration(K::PROTOTYPE, "sampleLight");
    const auto  missing  = program.FindFunction("missing");
    return lights != nullptr && lights->type_.array_sizes_ != nullptr &&
           lights->type_.array_sizes_->sizes_.front().size_ == 4 && material != nullptr &&
           block.GetSymbol() == material && block.GetType()->qualifier_.layout_binding_ == 2 &&
           proto.GetBody() == nullptr && proto.GetParameters() != nullptr &&
           shade.GetBody() != nullptr && shade.GetParameters() != nullptr &&
           shade.GetType()->basic_type_ == IrBasicType::EbtFloat &&
           program.GetText(*shade.GetNode()).find("sampleLight") != std::string_view::npos &&
           !missing && program.FindGlobal("local") == nullptr && program.FindGlobal("") == nullptr;
}

/**
 * @brief Checks the independent IR and preprocessing stage conventions on a legacy profile.
 * @return True for a valid fragment stage, a rejected tessellation stage and a safe invalid enum.
 */
bool TestStageMapping() {
    using namespace GLSL;
    constexpr std::string_view shader = "#version 110\nvoid main(){}\n";
    Compiler                   compiler;
    CompileOptions             options;
    options.stage_ = IrShaderStage::EShLangFragment;
    if (!compiler.Compile(shader, options)) {
        return false;
    }

    options.stage_ = IrShaderStage::EShLangTessControl;
    if (compiler.Compile(shader, options) ||
        compiler.GetStatus() != Compiler::Status::PREPROCESSING_FAILED) {
        return false;
    }

    options.stage_ = IrShaderStage::EShLangCount;
    return !compiler.Compile(shader, options) &&
           compiler.GetStatus() == Compiler::Status::INVALID_OPTIONS;
}

/**
 * @brief Checks that a compilation reports the version and ES profile used by its parser.
 * @return True when directives override fallbacks and a failed compile exposes no version.
 */
bool TestLanguageVersion() {
    using namespace GLSL;
    Compiler   compiler;
    const auto matches =
        [&](std::string_view source, const CompileOptions& options, int version, bool essl) {
            const auto program = compiler.Compile(source, options);
            return program && program.GetVersion() == version && program.IsEssl() == essl;
        };

    CompileOptions desktop;
    desktop.default_version_ = 330;
    CompileOptions embedded;
    embedded.essl_ = true;
    if (!matches("#version 450\nvoid main(){}", embedded, 450, false) ||
        !matches("#version 450 compatibility\nvoid main(){}", {}, 450, false) ||
        !matches("#version 320 es\nvoid main(){}", desktop, 320, true) ||
        !matches("#version 100\nvoid main(){}", desktop, 100, true) ||
        !matches("void main(){}", desktop, 330, false) ||
        !matches("void main(){}", embedded, 100, true) ||
        !matches("void main(){}", {}, 110, false)) {
        return false;
    }

    const auto failed = compiler.Compile("#error invalid shader\n", embedded);
    return !failed && failed.GetVersion() == 0 && !failed.IsEssl();
}

/**
 * @brief Compiles the same loop under both scope rules on one reusable instance.
 * @return True when only the Khronos rule diagnoses the body-local identifier in the test.
 */
bool TestDoWhileScope() {
    using namespace GLSL;
    constexpr std::string_view shader =
        "#version 120\nvoid main() { do int counter = 0; while (counter < 1); }\n";
    Compiler compiler;
    for (const bool standard : {false, true, false}) {
        CompileOptions options;
        options.standard_do_while_scope_ = standard;
        const auto program = compiler.Compile(shader, options);
        if (!program) {
            return false;
        }
        const auto diagnostic = program.CheckSemantics();
        if (standard != diagnostic.has_value() ||
            (diagnostic && diagnostic->code_ != ProgramDiagnostic::Code::UNKNOWN_SYMBOL)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Checks semantic diagnostics for parser-accepted inputs and source remapping.
 * @return True when each failure identifies its rule and source location.
 */
bool TestSemanticDiagnostics() {
    using namespace GLSL;
    using Code = ProgramDiagnostic::Code;
    Compiler       compiler;
    CompileOptions options;
    options.source_name_  = "semantic.frag";
    constexpr auto prefix = "#version 450\n";

    const auto require_error =
        [&](std::string_view body, Code expected, int line, std::string_view message) {
            const auto program = compiler.Compile(std::string(prefix) + std::string(body), options);
            if (!program) {
                std::cerr << "Validation fixture did not parse: " << compiler.GetDiagnostics()
                          << '\n';
                return false;
            }
            const auto diagnostic = program.CheckSemantics();
            if (diagnostic && diagnostic->code_ == expected && diagnostic->line_ == line &&
                diagnostic->file_ == options.source_name_ && diagnostic->column_ > 0 &&
                diagnostic->span_.length_ > 0 &&
                diagnostic->message_.find(message) != std::string::npos) {
                return true;
            }
            std::cerr << "Unexpected semantic result for " << body << '\n';
            if (diagnostic) {
                std::cerr << diagnostic->file_ << ':' << diagnostic->line_ << ':'
                          << diagnostic->column_ << ' ' << diagnostic->message_ << '\n';
            }
            return false;
        };

    if (!require_error(
            "void main() { float x = vec2(0.0); }\n", Code::TYPE_MISMATCH, 2, "Initializer") ||
        !require_error(
            "void main() { float x; x = vec2(0.0); }\n", Code::TYPE_MISMATCH, 2, "Assignment") ||
        !require_error("float color() { return vec2(1.0); }\n", Code::TYPE_MISMATCH, 2, "Return") ||
        !require_error("void main() { if (42) {} }\n", Code::TYPE_MISMATCH, 2, "Condition") ||
        !require_error(
            "uniform float x;\nvoid main() { x = 2.0; }\n",
            Code::NOT_WRITABLE,
            3,
            "Assignment target") ||
        !require_error(
            "void main() { vec4 v; v.xx = vec2(1.0); }\n",
            Code::NOT_WRITABLE,
            2,
            "Assignment target") ||
        !require_error(
            "void shade() {}\nvoid main() { float x = shade(); }\n",
            Code::TYPE_MISMATCH,
            3,
            "Initializer") ||
        !require_error(
            "void main() { float x = nonExisting; }\n", Code::UNKNOWN_SYMBOL, 2, "nonExisting") ||
        !require_error(
            "void mainImage(out vec4 fragColor, in vec2 fragCoord) {\n"
            "    vec2 uv = fragCoord.xy / iResolution.xy;\n"
            "}\n",
            Code::UNKNOWN_SYMBOL,
            3,
            "iResolution") ||
        !require_error(
            "void main() { nonExisting(); }\n", Code::UNRESOLVED_CALL, 2, "nonExisting") ||
        !require_error(
            "float shade(float);\nint shade(float x) { return 1; }\n",
            Code::CONFLICTING_FUNCTION_DECLARATION,
            3,
            "shade") ||
        !require_error(
            "void main() {}\nvoid main() {}\n", Code::DUPLICATE_FUNCTION_DEFINITION, 3, "main")) {
        return false;
    }

    const auto remapped = compiler.Compile(
        R"(#version 450
#line 70 3
void main() { missing(); }
)",
        options);
    const auto diagnostic = remapped.CheckSemantics();
    const auto valid      = compiler.Compile(
        R"(#version 450
struct Light { vec3 color; };
float shade(float);
vec3 shade(vec3 x) { return normalize(x); }
float shade(float x) { x += 0.5; return x; }
void main() {
    Light light = Light(shade(vec3(1.0)));
    float x = shade(1);
    if (x > 0.0) { light.color.xy = vec2(x); }
}
)",
        options);
    return diagnostic && diagnostic->line_ == 70 && diagnostic->source_index_ == 3 &&
           diagnostic->message_.find("missing") != std::string::npos && valid &&
           !valid.CheckSemantics() && !ProgramSemanticChecker::CheckSemantics(valid);
}

/**
 * @brief Checks call graph traversal, including prototype binding and unused declarations.
 * @return True when successful links and each call failure are distinguished.
 */
bool TestFunctionLink() {
    using namespace GLSL;
    using Code = ProgramDiagnostic::Code;
    Compiler compiler;

    const auto good = compiler.Compile(R"(#version 450
float shade(float);
float unused();
float deadCode() { return unused(); }
void main(void) { float value = shade(1.0); }
float shade(float x) { return x; }
)");
    if (!good || Program::CheckLink({good})) {
        return false;
    }

    const auto missing = compiler.Compile(R"(#version 450
float shade(float);
float wrapper() { return shade(2.0); }
void main() { float value = wrapper(); }
float shade(int x) { return float(x); }
)");
    const auto failure = Program::CheckLink({missing});
    if (!missing || missing.CheckSemantics() || !failure ||
        failure->code_ != Code::MISSING_FUNCTION_DEFINITION || failure->line_ != 3 ||
        failure->message_.find("shade") == std::string::npos) {
        return false;
    }

    const auto recursive = compiler.Compile(R"(#version 450
float second(float);
float first(float x) { return second(x); }
float second(float x) { return first(x); }
void main() { float value = first(1.0); }
)");
    const auto recursion = Program::CheckLink({recursive});
    if (!recursive || !recursion || recursion->code_ != Code::RECURSIVE_CALL) {
        return false;
    }

    compiler.UseDefaultOptimization();
    const auto direct = compiler.Compile(R"(#version 450
int countdown(int n) {
    if (n == 0) { return 0; }
    return countdown(n - 1);
}
void main() { gl_Position = vec4(float(countdown(2))); }
)");
    const auto direct_error = Program::CheckLink({direct});
    if (!direct || !direct_error || direct_error->code_ != Code::RECURSIVE_CALL ||
        direct_error->line_ != 4) {
        return false;
    }

    const auto library = compiler.Compile("#version 450\nfloat shade(float x) { return x; }\n");
    const auto entry   = Program::CheckLink({library});
    return library && !library.CheckSemantics() && entry &&
           entry->code_ == Code::INVALID_ENTRY_POINT;
}

/**
 * @brief Exercises name and location matching across independently allocated stages.
 * @return True for compatible interfaces and diagnostics on the consumer for broken links.
 */
bool TestStageLink() {
    using namespace GLSL;
    using Code = ProgramDiagnostic::Code;
    Compiler       vertex_compiler;
    Compiler       fragment_compiler;
    CompileOptions vertex_options;
    CompileOptions fragment_options;
    vertex_options.stage_         = IrShaderStage::EShLangVertex;
    vertex_options.source_name_   = "link.vert";
    fragment_options.stage_       = IrShaderStage::EShLangFragment;
    fragment_options.source_name_ = "link.frag";

    const auto vertex = vertex_compiler.Compile(
        R"(#version 450
layout(location=0) out vec3 colorFromVertex;
out LinkBlock { vec4 color; } vertexData;
void main() {
    colorFromVertex = vec3(1.0);
    vertexData.color = vec4(0.5);
    gl_Position = vec4(1.0);
}
)",
        vertex_options);
    const auto fragment = fragment_compiler.Compile(
        R"(#version 450
layout(location=0) in vec3 colorForFragment;
in LinkBlock { vec4 color; } fragmentData;
in vec4 unusedInput;
vec4 unused() { return unusedInput; }
out vec4 color;
void main() { color = vec4(colorForFragment, 1.0) * fragmentData.color; }
)",
        fragment_options);
    if (!vertex || !fragment) {
        return false;
    }
    if (const auto error = Program::CheckLink({fragment, vertex})) {
        std::cerr << error->file_ << ':' << error->line_ << ' ' << error->message_ << '\n';
        return false;
    }

    const auto duplicate = Program::CheckLink({vertex, vertex});
    if (!duplicate || duplicate->code_ != Code::INVALID_STAGE_SET) {
        return false;
    }

    const auto wrong_type = fragment_compiler.Compile(
        R"(#version 450
layout(location=0) in vec2 colorForFragment;
out vec4 color;
void main() { color = vec4(colorForFragment, 0.0, 1.0); }
)",
        fragment_options);
    const auto mismatch = Program::CheckLink({vertex, wrong_type});
    if (!wrong_type || !mismatch || mismatch->code_ != Code::INTERFACE_MISMATCH ||
        mismatch->stage_ != IrShaderStage::EShLangFragment || mismatch->file_ != "link.frag" ||
        mismatch->line_ != 2) {
        return false;
    }

    const auto wrong_input = fragment_compiler.Compile(
        R"(#version 450
in vec4 missing;
out vec4 color;
vec4 shade() { return missing; }
void main() { color = shade(); }
)",
        fragment_options);
    const auto absent = Program::CheckLink({vertex, wrong_input});
    return wrong_input && absent && absent->code_ == Code::MISSING_STAGE_OUTPUT &&
           absent->line_ == 4 && absent->message_.find("missing") != std::string::npos;
}

/**
 * @brief Checks ESSL varyings and the extra vertex dimension at a geometry stage boundary.
 * @return True when valid stages link and incompatible array element types are diagnosed.
 */
bool TestProfileInterfaces() {
    using namespace GLSL;
    Compiler       producer;
    Compiler       consumer;
    CompileOptions output;
    CompileOptions input;
    output.stage_        = IrShaderStage::EShLangVertex;
    input.stage_         = IrShaderStage::EShLangFragment;
    output.essl_         = true;
    input.essl_          = true;
    const auto es_vertex = producer.Compile(
        R"(#version 100
varying vec2 texCoord;
void main() { texCoord = vec2(0.0); gl_Position = vec4(0.0); }
)",
        output);
    const auto es_fragment = consumer.Compile(
        R"(#version 100
precision mediump float;
varying vec2 texCoord;
void main() { gl_FragColor = vec4(texCoord, 0.0, 1.0); }
)",
        input);
    if (!es_vertex || !es_fragment || Program::CheckLink({es_vertex, es_fragment})) {
        return false;
    }

    output.essl_      = false;
    input.essl_       = false;
    input.stage_      = IrShaderStage::EShLangGeometry;
    const auto vertex = producer.Compile(
        R"(#version 450
out vec2 texCoord;
void main() { texCoord = vec2(0.0); gl_Position = vec4(0.0); }
)",
        output);
    const auto geometry = consumer.Compile(
        R"(#version 450
layout(points) in;
layout(points, max_vertices=1) out;
in vec2 texCoord[];
void main() { gl_Position = vec4(texCoord[0], 0.0, 1.0); EmitVertex(); }
)",
        input);
    if (!vertex || !geometry || Program::CheckLink({vertex, geometry})) {
        return false;
    }

    const auto bad_geometry = consumer.Compile(
        R"(#version 450
layout(points) in;
layout(points, max_vertices=1) out;
in vec3 texCoord[];
void main() { gl_Position = vec4(texCoord[0], 1.0); EmitVertex(); }
)",
        input);
    const auto mismatch = Program::CheckLink({vertex, bad_geometry});
    return bad_geometry && mismatch &&
           mismatch->code_ == ProgramDiagnostic::Code::INTERFACE_MISMATCH && mismatch->line_ == 4;
}

}

/**
 * @brief Checks the AST view and exits with a test-compatible status.
 */
int main() {
    if (!TestProgram() || !TestStageMapping() || !TestLanguageVersion()) {
        std::cerr << "Program declaration view produced unexpected metadata\n";
        return 1;
    }
    if (!TestDoWhileScope() || !TestSemanticDiagnostics() || !TestFunctionLink() || !TestStageLink() ||
        !TestProfileInterfaces()) {
        std::cerr << "Program validation produced an unexpected result\n";
        return 1;
    }
    std::cout << "Program declaration and validation checks passed\n";
    return 0;
}
