/**
 * @file host-test.cc
 * @brief Generates executable ES5 and C++ fixtures from the same compiled shader.
 */

#include "../../components/glsl/compiler/compiler.h"
#include "../../components/glsl/compiler/program/codegen/cxx/cxx.h"
#include "../../components/glsl/compiler/program/codegen/javascript/javascript.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

/**
 * @brief Generates source through the public backend interface and verifies diagnostic ownership.
 * @param backend Backend being exercised.
 * @param path Optional output fixture location.
 * @return True on success.
 */
bool Run(const GLSL::Codegen& backend, const std::filesystem::path& path) {
    GLSL::Compiler       compiler;
    GLSL::CompileOptions options;
    options.stage_       = GLSL::IrShaderStage::EShLangFragment;
    options.source_name_ = "generation.frag";

    const auto program = compiler.Compile(
        R"(#version 450
uniform float gain;
layout(location=0) out vec4 color;
struct Pair { vec2 value; float weight; };
float pick(float value);
int pick(int value) { return value + 1; }
float pick(float value) { return value * gain; }
void adjust(inout float value, out float extra) {
    value += 2.0;
    extra = 3.0;
    return;
}
void main() {
    vec2 point = vec2(gl_FragCoord.x, gl_FragCoord.y);
    vec2 original = point;
    point.yx = point.xy;
    Pair pair = Pair(point, 2.0);
    mat2 transform = mat2(2.0, 0.0, 0.0, 3.0);
    vec2 transformed = transform * pair.value;
    float values[2] = float[2](transformed.x, transformed.y);
    int count = 0;
    for (int i = 0; i < 3; ++i) {
        if (i == 1) { continue; }
        count += pick(i);
    }
    switch (count) {
    case 4: count += 2; break;
    default: count = 0;
    }
    if (gain < 0.0) { discard; }
    float sum = dot(vec2(values[0], values[1]), vec2(1.0));
    float extra;
    adjust(sum, extra);
    color = vec4(pick(sum), original.x, float(count), pair.weight + extra);
}
)",
        options);
    if (!program) {
        std::cerr << compiler.GetDiagnostics() << '\n';
        return false;
    }

    GLSL::Codegen::Diagnostic error;
    std::string               source;
    if (!backend.Generate(program, source, &error)) {
        std::cerr << error.file_ << ':' << error.line_ << ' ' << error.message_ << '\n';
        return false;
    }
    if (source.find("switch (") == std::string::npos ||
        source.find("glsl_f") == std::string::npos) {
        return false;
    }
    if (!path.empty()) {
        std::ofstream file(path, std::ios::binary);
        file << source;
        file.close();
        if (!file) {
            return false;
        }
    }

    const auto invalid =
        compiler.Compile("#version 450\nvoid main() { unboundCall(); }\n", options);
    std::string destination = "previous result";
    return invalid && !backend.Generate(invalid, destination, &error) &&
           destination == "previous result" && error.file_ == options.source_name_ &&
           error.line_ == 2 && error.column_ > 0 &&
           error.message_.find("unboundCall") != std::string::npos;
}

}

/**
 * @brief Checks both generators and optionally saves their paired fixtures.
 * @param argc Number of command-line arguments.
 * @param argv Optional output directory argument.
 * @return Zero when both generators produce source and reject the invalid fixture.
 */
int main(int argc, char** argv) {
    if (argc > 2) {
        std::cerr << "Expected at most one output directory\n";
        return 1;
    }
    const GLSL::JavaScriptCodegen javascript;
    const GLSL::CxxCodegen        cxx;
    if (argc == 1) {
        return Run(javascript, {}) && Run(cxx, {}) ? 0 : 1;
    }
    const std::filesystem::path directory(argv[1]);
    std::filesystem::create_directories(directory);
    return Run(javascript, directory / "shader.js") && Run(cxx, directory / "shader.h") ? 0 : 1;
}
