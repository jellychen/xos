/**
 * @file source-test.cc
 * @brief Exercises every desktop and embedded directive plus native stage signatures.
 */

#include "source-test.h"
#include "../../components/glsl/compiler/program/codegen/emitter/glsl/glsl-emitter.h"
#include "../../components/glsl/compiler/program/codegen/emitter/hlsl/hlsl-emitter.h"
#include "../../components/glsl/compiler/program/codegen/emitter/msl/msl-emitter.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace XOS::Glsl::Test {

namespace {

/**
 * @brief Translates one fixture and checks its identifying tokens.
 * @param backend Configured source backend.
 * @param program Borrowed typed fixture.
 * @param name Filename for the optional external compiler.
 * @param expected Required profile or stage marker.
 * @return True when the backend produces the expected output.
 */
bool Check(
    const GLSL::Codegen& backend,
    const GLSL::Program& program,
    const std::string&   name,
    std::string_view     expected) {
    std::string               source;
    GLSL::Codegen::Diagnostic error;
    if (!backend.Generate(program, source, &error) || source.find(expected) == std::string::npos ||
        !error.message_.empty()) {
        std::cerr << name << " " << error.message_ << "\n" << source;
        return false;
    }
    if (const auto* directory = std::getenv("GLSL_SPIRV_DUMP")) {
        std::ofstream output(std::filesystem::path(directory) / name);
        output << source;
        output.close();
        return bool(output);
    }
    return true;
}

/**
 * @brief Checks that an invalid target leaves the previous text untouched.
 * @param backend Backend with incompatible target settings.
 * @param program Otherwise valid AST.
 * @return True for transactional failure with a diagnostic.
 */
bool Rejects(const GLSL::Codegen& backend, const GLSL::Program& program) {
    std::string               output = "previous";
    GLSL::Codegen::Diagnostic error;
    return !backend.Generate(program, output, &error) && !error.message_.empty() &&
           output == "previous";
}

}

/**
 * @brief Checks target-specific generated text and optionally exports it for external compilation.
 * @param program Typed fixture stripped of source bytes.
 * @param index Stable fixture number.
 * @return True when all applicable output versions succeed.
 */
bool CheckSource(const GLSL::Program& program, std::size_t index) {
    using Stage = GLSL::IrShaderStage;

    /*
     * Cover helper calls, texture sampling, buffer writes, short circuiting and swizzles.
     */
    if (index >= 1 && index <= 3) {
        /*
         * Tessellation and geometry require newer language versions. Native
         * targets must diagnose these stages rather than emit generic entries.
         */
        const auto stage = index == 1 ? "1.tesc" : index == 2 ? "2.tese" : "3.geom";
        return Check(GlslEmitter(), program, std::string(stage) + ".450", "#version 450") &&
               Check(
                   GlslEmitter(GlslProfile::ES, 320),
                   program,
                   std::string(stage) + ".320",
                   "#version 320 es") &&
               Rejects(GlslEmitter(GlslProfile::ES, 310), program) &&
               Rejects(HlslEmitter(), program) && Rejects(MslEmitter(), program);
    }
    if (index == 28) {
        return Check(GlslEmitter(), program, "28.comp.450", "transform[2]") &&
               Check(GlslEmitter(GlslProfile::ES, 310), program, "28.comp.310", "shift[2]");
    }
    if (index == 24) {
        return Check(
            GlslEmitter(GlslProfile::DESKTOP, 450),
            program,
            "24.comp.450",
            "values[gl_GlobalInvocationID");
    }
    if (index != 23 && index != 0 && index != 4 && index != 5 && index != 14 && index != 17) {
        return true;
    }
    const bool compute = program.GetStage() == Stage::EShLangCompute;
    const bool vertex  = program.GetStage() == Stage::EShLangVertex;
    const auto stem    = std::to_string(index) + (compute ? ".comp" : vertex ? ".vert" : ".frag");
    if (!Check(
            HlslEmitter(),
            program,
            stem + ".hlsl",
            compute  ? "[numthreads(4, 2, 1)]"
            : vertex ? "SV_Position"
                     : "SV_Target0") ||
        !Check(
            MslEmitter(),
            program,
            stem + ".metal",
            compute  ? "thread_position_in_grid"
            : vertex ? "[[position]]"
                     : "[[color(0)]]")) {
        return false;
    }
    if (index == 14 || index == 17) {
        return true;
    }
    if (!Rejects(GlslEmitter(GlslProfile::ES, 450), program) ||
        !Rejects(GlslEmitter(GlslProfile::DESKTOP, 300), program)) {
        return false;
    }

    /*
     * Verify every version and reject compute where no core workgroup syntax exists.
     */
    constexpr unsigned kVersions[] = {
        110, 120, 130, 140, 150, 330, 400, 410, 420, 430, 440, 450, 460, 100, 300, 310, 320};
    for (const auto version : kVersions) {
        const bool        es = version == 100 || (version >= 300 && version <= 320);
        const GlslEmitter backend(es ? GlslProfile::ES : GlslProfile::DESKTOP, version);
        if (compute && version < (es ? 310u : 430u)) {
            if (!Rejects(backend, program)) {
                return false;
            }
            continue;
        }
        const auto directive =
            "#version " + std::to_string(version) + (es && version > 100 ? " es\n" : "\n");
        if (!Check(backend, program, stem + "." + std::to_string(version), directive)) {
            return false;
        }
    }
    return true;
}

}
