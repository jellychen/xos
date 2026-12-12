/**
 * @file corpus.cc
 * @brief Compares GLSL inputs with independent Khronos libraries in an optional test process.
 */

#include "../../components/glsl/compiler/compiler.h"
#include "../../components/glsl/compiler/program/codegen/cxx/cxx.h"
#include "../../components/glsl/compiler/program/codegen/emitter/glsl/glsl-emitter.h"
#include "../../components/glsl/compiler/program/codegen/emitter/hlsl/hlsl-emitter.h"
#include "../../components/glsl/compiler/program/codegen/emitter/msl/msl-emitter.h"
#include "../../components/glsl/compiler/program/codegen/emitter/spir-v/spirv-emitter.h"
#include "../../components/glsl/compiler/program/codegen/javascript/javascript.h"

#include <SPIRV/GlslangToSpv.h>
#include <SPIRV/spirv.hpp11>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <spirv-tools/libspirv.hpp>

#include <algorithm>
#include <array>
#include <span>
#include <unordered_map>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Glsl::Test {

/**
 * @brief Checks parsing and single-stage linking independently from our frontend.
 * @param source Borrowed shader bytes.
 * @param options Matching stage, fallback version and client rules.
 * @param error First independent diagnostic on failure.
 * @param words Optional independent SPIR-V output for a Vulkan comparison.
 * @return True for a complete shader under the selected environment.
 */
static bool Reference(
    const std::string&          source,
    const GLSL::CompileOptions& options,
    std::string&                error,
    std::vector<unsigned>*      words = nullptr) {
    const auto       stage = static_cast<EShLanguage>(options.stage_);
    glslang::TShader shader(stage);
    const auto*      bytes = source.data();
    const int        size  = static_cast<int>(source.size());
    shader.setStringsWithLengths(&bytes, &size, 1);
    auto flags = EShMsgDefault;
    if (options.target_ == GLSL_TARGET_VULKAN_1_2) {
        shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
        shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_2);
        const auto version = !words                   ? glslang::EShTargetSpv_1_5
                             : stage >= EShLangRayGen ? glslang::EShTargetSpv_1_4
                                                      : glslang::EShTargetSpv_1_0;
        shader.setEnvTarget(glslang::EShTargetSpv, version);
        flags = EShMessages(EShMsgVulkanRules | EShMsgSpvRules);
    }
    if (!shader.parse(
            GetDefaultResources(),
            options.default_version_,
            options.essl_ ? EEsProfile : ENoProfile,
            false,
            false,
            flags)) {
        error = shader.getInfoLog();
        return false;
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(flags)) {
        error = program.getInfoLog();
        return false;
    }
    if (words) {
        glslang::SpvOptions settings;
        settings.stripDebugInfo = true;
        glslang::GlslangToSpv(*program.getIntermediate(stage), *words, &settings);
    }
    return true;
}

/**
 * @brief Limits diagnostic length and prevents file contents from creating report records.
 * @param message Compiler text to store in one field.
 * @return Sanitized diagnostic prefix.
 */
static std::string Field(std::string_view message) {
    std::string result(message.substr(0, 180));
    for (auto& c : result) {
        if (static_cast<unsigned char>(c) < 32) {
            c = ' ';
        }
    }
    return result;
}

/**
 * @brief Collects direct variable slots and their ID-independent interface types.
 * @param words Validated Vulkan module with direct decorations.
 * @param layouts Sorted decorated type trees for slots and push constants.
 * @return Sorted execution models, literal group sizes and directly decorated variable slots.
 */
static auto Interface(
    const std::vector<unsigned>&        words,
    std::vector<std::vector<unsigned>>& layouts) {
    using Slot  = std::array<unsigned, 5>;
    using Shape = std::vector<unsigned>;
    using Op    = spv::Op;
    using D     = spv::Decoration;
    std::unordered_map<unsigned, std::array<unsigned, 3>>              feedback;
    std::unordered_map<unsigned, Slot>                                 variables;
    std::unordered_map<unsigned, std::span<const unsigned>>            types;
    std::unordered_map<unsigned, unsigned>                             lengths;
    std::unordered_map<unsigned, std::vector<std::array<unsigned, 3>>> decorations;
    std::unordered_map<unsigned, unsigned>                             specialization;
    std::vector<Slot>                                                  slots;
    std::unordered_map<unsigned, std::vector<Slot>>                    memberSlots;
    bool                                                               complete = true;
    /*
     * Bound recursive expansion for shared and recursive type graphs. Never
     * compare unresolved array lengths or unsupported types as equal.
     */
    auto describe = [&](auto& self, Shape& shape, unsigned id, unsigned depth) -> bool {
        const auto type = types.find(id);
        if (type == types.end() || depth > 64 || shape.size() > 65536) {
            return false;
        }
        const auto instruction = type->second;
        const auto op          = static_cast<Op>(instruction[0] & 0xffff);
        const auto args        = instruction.subspan(2);
        shape.push_back(unsigned(op));
        auto& fields = decorations[id];
        std::sort(fields.begin(), fields.end());
        shape.push_back(unsigned(fields.size()));
        for (auto field : fields) {
            shape.insert(shape.end(), field.begin(), field.end());
        }
        shape.push_back(unsigned(args.size()));
        switch (op) {
        case Op::OpTypeBool:
        case Op::OpTypeInt:
        case Op::OpTypeFloat:
        case Op::OpTypeAccelerationStructureKHR:
        case Op::OpTypeSampler:                  shape.insert(shape.end(), args.begin(), args.end()); return true;
        case Op::OpTypeStruct:
            for (auto member : args) {
                if (!self(self, shape, member, depth + 1)) {
                    return false;
                }
            }
            return true;
        case Op::OpTypePointer:
            shape.push_back(args[0]);
            return self(self, shape, args[1], depth + 1);
        case Op::OpTypeArray:
            if (!lengths.contains(args[1])) {
                return false;
            }
            shape.push_back(lengths.at(args[1]));
            return self(self, shape, args[0], depth + 1);
        case Op::OpTypeVector:
        case Op::OpTypeMatrix:
        case Op::OpTypeImage:
        case Op::OpTypeSampledImage:
        case Op::OpTypeRuntimeArray:
            shape.insert(shape.end(), args.begin() + 1, args.end());
            return self(self, shape, args[0], depth + 1);
        default: return false;
        }
    };
    for (std::size_t i = 5; i < words.size(); i += words[i] >> 16) {
        const auto     op   = static_cast<Op>(words[i] & 0xffff);
        const unsigned size = words[i] >> 16;
        const auto*    args = words.data() + i + 1;
        if (op == Op::OpEntryPoint) {
            slots.push_back({0, args[0]});
        } else if (op == Op::OpExecutionMode && args[1] == unsigned(spv::ExecutionMode::Xfb)) {
            slots.push_back({6});
        } else if (
            op == Op::OpExecutionMode && args[1] == unsigned(spv::ExecutionMode::LocalSize)) {
            slots.push_back({1, args[2], args[3], args[4]});
        } else if (
            (op >= Op::OpTypeBool && op <= Op::OpTypePointer) ||
            op == Op::OpTypeAccelerationStructureKHR) {
            types.emplace(args[0], std::span(words.data() + i, size));
        } else if (op == Op::OpConstant && size == 4) {
            lengths.emplace(args[1], args[2]);
        } else if (
            op == Op::OpSpecConstant || op == Op::OpSpecConstantTrue ||
            op == Op::OpSpecConstantFalse) {
            if (auto entry = specialization.find(args[1]); entry != specialization.end()) {
                slots.push_back({7, entry->second});
                auto& shape = layouts.emplace_back(Shape{7, entry->second, unsigned(op)});
                shape.insert(shape.end(), args + 2, args + size - 1);
                complete = complete && describe(describe, shape, args[0], 0);
            }
        } else if (op == Op::OpMemberDecorate) {
            const auto decoration = static_cast<D>(args[2]);
            if (decoration == D::Location) {
                memberSlots[args[0]].push_back({5, 0, args[3], args[1], 0});
            }
            if (decoration == D::Location || decoration == D::Component || decoration == D::Index ||
                decoration == D::Flat || decoration == D::NoPerspective ||
                decoration == D::Centroid || decoration == D::Invariant || decoration == D::Patch ||
                decoration == D::Sample || decoration == D::PerPrimitiveEXT ||
                decoration == D::Offset || decoration == D::MatrixStride ||
                decoration == D::RowMajor || decoration == D::ColMajor) {
                decorations[args[0]].push_back({args[1], args[2], size > 4 ? args[3] : 0});
            }
        } else if (op == Op::OpDecorate) {
            switch (static_cast<D>(args[1])) {
            case D::SpecId:    specialization[args[0]] = args[2]; break;
            case D::XfbBuffer: feedback[args[0]][0] = args[2]; break;
            case D::XfbStride: feedback[args[0]][1] = args[2]; break;
            case D::Offset:    feedback[args[0]][2] = args[2] + 1; break;
            case D::Location:
                variables[args[0]][0] = 2;
                variables[args[0]][2] = args[2];
                break;
            case D::Component:     variables[args[0]][3] = args[2]; break;
            case D::Index:         variables[args[0]][4] = args[2]; break;
            case D::DescriptorSet: variables[args[0]][1] = args[2]; break;
            case D::Binding:
                variables[args[0]][0] = 3;
                variables[args[0]][2] = args[2];
                break;
            case D::ArrayStride:
            case D::Block:
            case D::BufferBlock:
                decorations[args[0]].push_back({0, args[1], size > 3 ? args[2] : 0});
                break;
            default: break;
            }
        } else if (op == Op::OpGroupDecorate || op == Op::OpGroupMemberDecorate) {
            complete = false;
        } else if (op == Op::OpVariable) {
            auto field         = variables[args[1]];
            bool capturedBlock = false;
            if (args[2] == unsigned(spv::StorageClass::PushConstant)) {
                field[0] = 4;
            }
            if ((!field[0] || feedback.contains(args[1])) &&
                (args[2] == unsigned(spv::StorageClass::Input) ||
                 args[2] == unsigned(spv::StorageClass::Output))) {
                const auto pointer = types.find(args[0]);
                if (pointer != types.end()) {
                    auto target = pointer->second[3];
                    for (unsigned depth = 0; depth < 64; ++depth) {
                        const auto item = types.find(target);
                        if (item == types.end() ||
                            Op(item->second[0] & 0xffff) != Op::OpTypeArray) {
                            break;
                        }
                        target = item->second[2];
                    }
                    if (const auto it = decorations.find(target); it != decorations.end()) {
                        capturedBlock =
                            std::any_of(it->second.begin(), it->second.end(), [](const auto& item) {
                                return item[1] == unsigned(D::Offset);
                            });
                    }
                    if (const auto members = memberSlots.find(target);
                        members != memberSlots.end() && !field[0]) {
                        field = {5, args[2]};
                        for (auto slot : members->second) {
                            slot[1] = args[2];
                            slots.push_back(slot);
                        }
                    }
                }
            }
            if (field[0]) {
                if (field[0] == 2) {
                    field[1] = args[2];
                }
                slots.push_back(field);
                auto& shape = layouts.emplace_back(field.begin(), field.end());
                complete    = complete && describe(describe, shape, args[0], 0);
                // An output without Offset is not captured, even when it inherits
                // XfbBuffer and XfbStride from another output on the same stream.
                if (const auto it = feedback.find(args[1]);
                    it != feedback.end() && (it->second[2] || capturedBlock)) {
                    shape.insert(shape.end(), it->second.begin(), it->second.end());
                }
            }
        }
    }
    if (!complete) {
        layouts.assign(1, Shape{});
    }
    std::sort(slots.begin(), slots.end());
    std::sort(layouts.begin(), layouts.end());
    return slots;
}

/**
 * @brief Checks one complete input, preserving separate statuses for every backend.
 * @param compiler Reused frontend, reset by Compile.
 * @param validator Independent Vulkan validator.
 * @param options Input environment.
 * @param source Exact bytes of the case.
 * @param compare Enable independent compilation except on isolated reference failures.
 */
static void Run(
    GLSL::Compiler&       compiler,
    spvtools::SpirvTools& validator,
    GLSL::CompileOptions  options,
    const std::string&    source,
    bool                  compare) {
    std::string referenceError;
    const bool  reference = compare && Reference(source, options, referenceError);
    const auto  program   = compiler.Compile(source, options);
    const auto  issue     = GLSL::Program::CheckLink({program});
    const char* status    = issue ? "link" : "ok";
    if (!program) {
        using Status = GLSL::Compiler::Status;
        status       = compiler.GetStatus() == Status::PREPROCESSING_FAILED ? "preprocess"
                       : compiler.GetStatus() == Status::PARSING_FAILED     ? "parse"
                                                                            : "compiler-error";
    }
    std::cout << (compare ? (reference ? "1" : "0") : "-") << '\t' << status << '\t';
    if (!program || issue) {
        std::cout << "-\t-\t-\t-\t-\t-\t-\t-\t-\t"
                  << Field(program ? issue->message_ : compiler.GetDiagnostics()) << "\t\t\t"
                  << Field(referenceError) << '\n';
        return;
    }

    /*
     * Do not execute external shader inputs. Validate the binary and recompile emitted GLSL.
     * The other four source targets record generation coverage only.
     */
    std::string binaryError;
    validator.SetMessageConsumer([&](auto, auto, auto, const char* message) {
        if (binaryError.empty()) {
            binaryError = Field(message);
        }
    });
    std::vector<std::uint32_t> words;
    GLSL::Codegen::Diagnostic  diagnostic;
    if (!SpirvEmitter::GenerateValidated(program, words, &diagnostic)) {
        binaryError = diagnostic.message_;
        std::cout << "unsupported";
    } else {
        std::cout << (validator.Validate(words) ? "valid" : "invalid");
    }
    /*
     * Many source-mode shaders require host bindings or an older language.
     * Only compare modules when both compilers accept the same unmodified
     * source for Vulkan and both binaries independently pass validation.
     */
    const char* comparison = "-";
    const char* slots      = "-";
    const char* layout     = "-";
    if (reference) {
        auto vulkan    = options;
        vulkan.target_ = GLSL_TARGET_VULKAN_1_2;
        std::vector<unsigned> independent;
        std::string           detail;
        validator.SetMessageConsumer({});
        if (!Reference(source, vulkan, detail, &independent)) {
            comparison = "unavailable";
        } else if (!validator.Validate(independent)) {
            comparison = "reference-invalid";
        } else if (words.empty() || !binaryError.empty()) {
            comparison = "local-missing";
        } else {
            std::vector<std::vector<unsigned>> actual, expected;
            slots = Interface(words, actual) == Interface(independent, expected) ? "matched"
                                                                                 : "different";
            if ((!actual.empty() && actual.front().empty()) ||
                (!expected.empty() && expected.front().empty())) {
                layout = "unavailable";
            } else {
                layout = actual != expected ? "different" : actual.empty() ? "empty" : "matched";
            }
            comparison =
                words == independent ? "identical"
                : std::equal(
                      words.begin() + 5, words.end(), independent.begin() + 5, independent.end())
                    ? "header-only"
                    : "different";
        }
    }
    options.target_          = GLSL_TARGET_SOURCE;
    options.essl_            = program.IsEssl();
    options.default_version_ = program.GetVersion();
    const GlslEmitter glsl(
        options.essl_ ? GlslProfile::ES : GlslProfile::DESKTOP, options.default_version_);
    std::string text, sourceError;
    if (!glsl.Generate(program, text, &diagnostic)) {
        sourceError = diagnostic.message_;
        std::cout << "\tunsupported";
    } else {
        std::cout
            << (!compare                                ? "\tunverified"
                : Reference(text, options, sourceError) ? "\tvalid"
                                                        : "\tinvalid");
    }
    std::cout << '\t' << HlslEmitter().Generate(program, text, nullptr) << '\t'
              << MslEmitter().Generate(program, text, nullptr) << '\t'
              << GLSL::CxxCodegen().Generate(program, text, nullptr) << '\t'
              << GLSL::JavaScriptCodegen().Generate(program, text, nullptr) << "\t" << comparison
              << "\t" << slots << "\t" << layout << "\t\t" << Field(binaryError) << '\t'
              << Field(sourceError) << '\t' << Field(referenceError) << '\n';
}

}

/**
 * @brief Compares two length-prefixed binaries from the project shader generators.
 * @return Zero for equivalent decorated layouts, one for a mismatch, two for invalid data.
 */
static int CompareInterfaces() {
    spvtools::SpirvTools  validator(SPV_ENV_VULKAN_1_2);
    std::vector<unsigned> modules[2];
    for (auto& words : modules) {
        unsigned size;
        if (!std::cin.read(reinterpret_cast<char*>(&size), sizeof(size)) ||
            size > 16 * 1024 * 1024 || size % 4) {
            return 2;
        }
        words.resize(size / 4);
        if (!std::cin.read(reinterpret_cast<char*>(words.data()), size) ||
            !validator.Validate(words)) {
            return 2;
        }
    }
    using XOS::Glsl::Test::Interface;
    std::vector<std::vector<unsigned>> left, right;
    if (Interface(modules[0], left) != Interface(modules[1], right)) {
        std::cerr << "Different execution models, local sizes or resource slots\n";
        return 1;
    }
    if (left != right || (!left.empty() && left.front().empty())) {
        std::cerr << "Different or unresolved resource types, layouts or specialization defaults\n";
        return 1;
    }
    return 0;
}

/**
 * @brief Reads length-prefixed cases so embedded zeroes and malformed lines survive unchanged.
 * @param argc Number of arguments.
 * @param argv Optional reference isolation switch.
 * @return Zero on clean EOF, nonzero for a truncated input stream.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--compare-interfaces") {
        return CompareInterfaces();
    }
    const bool compare = argc == 1;
    if (!compare && (argc != 2 || std::string_view(argv[1]) != "--without-reference")) {
        return 2;
    }
    if (!glslang::InitializeProcess()) {
        return 1;
    }
    GLSL::Compiler       compiler;
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_2);
    std::string          source;
    unsigned             stage, version, es, vulkan;
    std::size_t          length;
    while (std::cin >> stage >> version >> es >> vulkan >> length) {
        if (std::cin.get() != '\n' ||
            stage >= static_cast<unsigned>(GLSL::IrShaderStage::EShLangCount) ||
            length > 0x7fffffff) {
            return 2;
        }
        source.resize(length);
        if (!std::cin.read(source.data(), length)) {
            return 2;
        }
        GLSL::CompileOptions options;
        options.stage_           = static_cast<GLSL::IrShaderStage>(stage);
        options.default_version_ = version;
        options.essl_            = es;
        options.target_          = vulkan ? GLSL_TARGET_VULKAN_1_2 : GLSL_TARGET_SOURCE;
        XOS::Glsl::Test::Run(compiler, validator, options, source, compare);
    }
    glslang::FinalizeProcess();
    return std::cin.eof() ? 0 : 2;
}
