/**
 * @file spirv-emitter.cc
 * @brief Validates a borrowed program and publishes only complete SPIR-V modules.
 */

#include "spirv-emitter.h"
#include "../../literals.h"
#include "function.h"
#include "stage.h"
#include "variables.h"
#include "mesh.h"
#include "../../../../ast/ir-value-type.h"

#include <algorithm>

namespace XOS::Glsl {

namespace {

/**
 * @brief Associates a prototype with its matching overload by nominal parameter type.
 * @param module Translation state with known function IDs.
 * @param prototype Forward declaration used by the parser.
 */
void ResolvePrototype(Detail::Module& module, const GLSL::Declaration& prototype) {
    using namespace Detail;
    for (const auto definition : module.program_) {
        if (definition.GetKind() != Declaration::Kind::FUNCTION ||
            definition.GetName() != prototype.GetName()) {
            continue;
        }
        const auto* a = prototype.GetParameters();
        const auto* b = definition.GetParameters();
        auto*       x = a ? a->GetChild() : nullptr;
        auto*       y = b ? b->GetChild() : nullptr;
        while (x && y && x->GetTarget() && y->GetTarget() &&
               GLSL::IrSameValueType(Type(*x->GetTarget()), Type(*y->GetTarget()))) {
            x = x->GetSibling();
            y = y->GetSibling();
        }
        if (!x && !y) {
            module.callees_.emplace(prototype.GetNode(), module.callees_.at(definition.GetNode()));
            return;
        }
    }
}

}

/**
 * @brief Emits SPIR-V from a typed GLSL AST, independent of source text.
 * @param program Borrowed until this call returns. Keep its compiler or bundle alive.
 * @param words Caller-owned output, replaced on success and preserved on failure.
 * @param diagnostic Optional owned failure detail, cleared on success.
 * @param version Target instruction version and interface rules.
 * @return True for a complete module, false for an invalid or unsupported program.
 * @throws std::bad_alloc If storage cannot be acquired.
 */
bool SpirvEmitter::Generate(
    const GLSL::Program&        program,
    std::vector<std::uint32_t>& words,
    GLSL::Codegen::Diagnostic*  diagnostic,
    Version                     version) {
    if (const auto error = GLSL::Program::CheckLink(&program, 1)) {
        if (diagnostic) {
            *diagnostic = {
                error->message_,
                error->file_,
                error->source_index_,
                error->line_,
                error->column_,
                error->span_};
        }
        return false;
    }
    return GenerateValidated(program, words, diagnostic, version);
}

/**
 * @brief Emits a previously checked AST without repeating semantic analysis.
 * @pre Single-stage CheckLink succeeded and the AST has not changed.
 * @param program Borrowed until this call returns. Keep its compiler or bundle alive.
 * @param words Caller-owned output, replaced on success and preserved on failure.
 * @param diagnostic Optional owned failure detail, cleared on success.
 * @param version Target instruction version and interface rules.
 * @return True for a complete module, false for an invalid or unsupported program.
 * @throws std::bad_alloc If storage cannot be acquired.
 */
bool SpirvEmitter::GenerateValidated(
    const GLSL::Program&        program,
    std::vector<std::uint32_t>& words,
    GLSL::Codegen::Diagnostic*  diagnostic,
    Version                     version) {
    using namespace Detail;
    try {
        if (!program) {
            throw Codegen::Diagnostic{Message::kProgram, {}, 0, 0, 0, {}};
        }

        /*
         * Small shaders stay in a per-call slab. Large modules spill into larger
         * monotonic chunks, all released together on success or failure.
         */
        alignas(std::max_align_t) std::byte scratch[16384];
        std::pmr::monotonic_buffer_resource arena(scratch, sizeof(scratch));

        /*
         * Allocate all function IDs first so calls can reference later definitions.
         */
        Module     module{program, &arena};
        const bool advanced = program.GetStage() >= Stage::EShLangRayGen;
        module.version_     = version == Version::SPIRV_1_3               ? kSpirv13
                              : version == Version::SPIRV_1_4 || advanced ? kSpirv14
                                                                          : kSpirv10;
        if ((advanced && module.version_ < kSpirv14) ||
            (module.version_ > kSpirv10 && program.GetTarget() == GLSL_TARGET_VULKAN_1_0)) {
            Reject(*program.GetRoot(), Message::kSpirvVersion);
        }

        /*
         * Repeated compilation often reuses the same output container.
         * Bound the sizing hint so a preceding large shader cannot inflate
         * a small translation without limit.
         */
        const auto hint = std::min<std::size_t>(words.size(), 4096);
        module.definitions_.reserve(std::max<std::size_t>(64, hint / 5));
        module.body_.reserve(std::max<std::size_t>(128, hint - hint / 5));
        if (program.GetStage() == Stage::EShLangMesh) {
            InspectMesh(module, *program.GetRoot(), 0);
        }
        bool hasPrototypes = false;
        for (const auto declaration : program) {
            if (declaration.GetKind() == Declaration::Kind::FUNCTION) {
                const Word id = module.next_++;
                module.callees_.emplace(declaration.GetNode(), id);
                if (declaration.GetName() == Text::kMain) {
                    module.main_ = id;
                }
            } else if (declaration.GetKind() == Declaration::Kind::PROTOTYPE) {
                hasPrototypes = true;
            } else if (
                declaration.GetKind() == Declaration::Kind::VARIABLE ||
                declaration.GetKind() == Declaration::Kind::INTERFACE_BLOCK) {
                Global(module, declaration);
            }
        }
        if (!module.main_) {
            Reject(*program.GetRoot(), Message::kEntryPoint);
        }
        if (hasPrototypes) {
            for (const auto declaration : program) {
                if (declaration.GetKind() == Declaration::Kind::PROTOTYPE) {
                    ResolvePrototype(module, declaration);
                }
            }
        }
        Modes(module);
        if (!module.feedback_.empty()) {
            FinishFeedback(module);
        }
        for (const auto declaration : program) {
            if (declaration.GetKind() == Declaration::Kind::FUNCTION) {
                Function(module, declaration);
            }
        }
        if (module.ray_nv_) {
            /*
             * NV instructions address payloads by decorated location.
             * KHR instructions take a pointer and omit the decoration.
             */
            for (const auto declaration : program) {
                const auto* symbol = declaration.GetSymbol();
                if (!symbol) {
                    continue;
                }
                const auto& q = symbol->type_.qualifier_;
                if ((q.storage_ == Storage::EvqPayload || q.storage_ == Storage::EvqPayloadIn ||
                     q.storage_ == Storage::EvqCallableData ||
                     q.storage_ == Storage::EvqCallableDataIn) &&
                    q.layout_location_ != IrQualifier{}.layout_location_) {
                    Emit(
                        module.annotations_,
                        kOpDecorate,
                        {Lookup(module, *symbol).id_, kDecorationLocation, q.layout_location_});
                }
            }
        }
        Assemble(module, words);
        if (diagnostic) {
            *diagnostic = {};
        }
        return true;
    } catch (GLSL::Codegen::Diagnostic& error) {
        if (diagnostic) {
            if (error.file_.empty()) {
                error.file_ = program.GetSourceName();
            }
            *diagnostic = std::move(error);
        }
        return false;
    }
}

}
