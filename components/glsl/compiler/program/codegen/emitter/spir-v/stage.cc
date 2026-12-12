/**
 * @file stage.cc
 * @brief Derives entry point models and execution modes from shader stage layouts.
 */

#include "stage.h"
#include "../../literals.h"

namespace XOS::Glsl::Detail {

/**
 * @brief Selects the execution model and required capabilities.
 * @param module Translation state.
 * @param words Output immediately after the header.
 * @return Execution model number.
 * @throws Codegen::Diagnostic If the frontend has no stage.
 */
Word Model(const Module& module, Words& words) {
    /*
     * Stage order matches the frontend. EXT mesh and KHR ray stages require SPIR-V 1.4.
     */
    static constexpr Word kModels[] = {
        kModelVertex,
        kModelTessellationControl,
        kModelTessellationEvaluation,
        kModelGeometry,
        kModelFragment,
        kModelGLCompute,
        kModelRayGenerationKHR,
        kModelIntersectionKHR,
        kModelAnyHitKHR,
        kModelClosestHitKHR,
        kModelMissKHR,
        kModelCallableKHR,
        kModelTaskEXT,
        kModelMeshEXT};
    static_assert(std::size(kModels) == Word(Stage::EShLangCount));
    const auto stage = module.program_.GetStage();
    if (Word(stage) >= std::size(kModels)) {
        Reject(*module.program_.GetRoot(), Message::kStage);
    }
    if (stage == Stage::EShLangGeometry) {
        Emit(words, kOpCapability, {kCapabilityGeometry});
    }
    if (stage == Stage::EShLangTessControl || stage == Stage::EShLangTessEvaluation) {
        Emit(words, kOpCapability, {kCapabilityTessellation});
    }
    if (stage >= Stage::EShLangRayGen) {
        const bool mesh = stage >= Stage::EShLangTask;
        Emit(
            words,
            kOpCapability,
            {mesh ? (module.mesh_nv_ ? kCapabilityMeshShadingNV : kCapabilityMeshShadingEXT)
             : module.ray_nv_ ? kCapabilityRayTracingNV
                              : kCapabilityRayTracingKHR});
        Append(
            words,
            kOpExtension,
            {},
            StringWords(
                module,
                mesh             ? (module.mesh_nv_ ? Text::kMeshNvExtension : Text::kMeshExtension)
                : module.ray_nv_ ? Text::kRayNvExtension
                                 : Text::kRayExtension));
    }
    return module.mesh_nv_ ? kModelMeshNV : kModels[Word(stage)];
}

/**
 * @brief Collects standalone layout qualifiers in source order.
 * @param node Layout subtree.
 * @param layouts Resolved names and optional positive counts.
 * @throws Codegen::Diagnostic For unsupported layout expressions.
 */
static void Collect(const IrNode& node, std::pmr::map<std::string_view, Word>& layouts) {
    /*
     * Only layout aggregates contain execution modes. Storage tokens are siblings.
     */
    const auto* group = node.As<IrAggregate>();
    if (!group) {
        return;
    }
    for (auto* entry = node.GetChild(); entry; entry = entry->GetSibling()) {
        const auto* item = entry->GetTarget();
        if (!item) {
            continue;
        }
        if (group->name_ != Text::kLayout) {
            Collect(*item, layouts);
            continue;
        }
        if (const auto* symbol = item->As<IrSymbol>()) {
            layouts[symbol->name_] = 1;
        } else if (const auto* binary = item->As<IrBinary>()) {
            const auto* name = Child(*binary, Role::LEFT).As<IrSymbol>();
            if (!name) {
                Reject(*item, Message::kMissingLayoutName);
            }
            layouts[name->name_] = Index(Child(*binary, Role::RIGHT));
        } else {
            Reject(*item, Message::kStageLayout);
        }
    }
}

/**
 * @brief Encodes primitive topologies, tessellation and workgroup dimensions.
 * @param module Translation state with a known main ID.
 * @throws Codegen::Diagnostic For missing or unknown stage layouts.
 */
void Modes(Module& module) {
    /*
     * Separate input and output so a geometry shader can use points on both sides.
     */
    std::pmr::map<std::string_view, Word> input{module.arena_}, output{module.arena_};
    const auto&                           root  = *module.program_.GetRoot();
    const auto                            stage = module.program_.GetStage();
    for (auto* entry = root.GetChild(); entry; entry = entry->GetSibling()) {
        const auto* target = entry->GetTarget();
        const auto* group  = target ? target->As<IrAggregate>() : nullptr;
        if (group && group->syntax_ == Syntax::QUALIFIER_DECLARATION) {
            Collect(
                *group,
                group->type_.qualifier_.storage_ == Storage::EvqVaryingOut ? output : input);
        }
    }

    /*
     * Declare only the modes required by the selected execution model.
     */
    auto&      modes          = module.modes_;
    const Word main           = module.main_;
    module.primitive_culling_ = input.erase(Text::kPrimitiveCulling) != 0;
    if (stage == Stage::EShLangFragment) {
        Emit(modes, kOpExecutionMode, {main, kModeOriginUpperLeft});
        if (input.erase(Text::kEarlyFragmentTests)) {
            Emit(modes, kOpExecutionMode, {main, kModeEarlyFragmentTests});
        }
    }
    if (stage == Stage::EShLangCompute || stage == Stage::EShLangMesh ||
        stage == Stage::EShLangTask) {
        /*
         * Unspecified workgroup dimensions default to one.
         */
        Word                       size[3]  = {1, 1, 1};
        constexpr std::string_view kNames[] = {
            Text::kLocalSizeX, Text::kLocalSizeY, Text::kLocalSizeZ};
        for (unsigned i = 0; i < 3; ++i) {
            if (auto count = input.extract(kNames[i])) {
                size[i] = count.mapped();
            }
        }
        Emit(modes, kOpExecutionMode, {main, kModeLocalSize, size[0], size[1], size[2]});
    }
    if (stage == Stage::EShLangGeometry || stage == Stage::EShLangTessEvaluation) {
        /*
         * Geometry inputs and evaluation domains both name primitive shapes.
         */
        static constexpr std::pair<std::string_view, Word> kInputs[] = {
            {            Text::kPoints,             kModeInputPoints},
            {             Text::kLines,              kModeInputLines},
            {    Text::kLinesAdjacency,     kModeInputLinesAdjacency},
            {         Text::kTriangles,               kModeTriangles},
            {Text::kTrianglesAdjacency, kModeInputTrianglesAdjacency},
            {             Text::kQuads,                   kModeQuads},
            {          Text::kIsolines,                kModeIsolines}
        };
        bool found = false;
        for (const auto& [name, mode] : kInputs) {
            if (input.erase(name)) {
                const bool geometry = stage == Stage::EShLangGeometry;
                const bool shared   = mode == kModeTriangles;
                const bool domain   = mode == kModeQuads || mode == kModeIsolines;
                if (found || (!shared && geometry == domain)) {
                    Reject(root, Message::kConflictingPrimitive);
                }
                Emit(modes, kOpExecutionMode, {main, mode});
                found = true;
            }
        }
        if (!found) {
            Reject(root, Message::kInputPrimitive);
        }
        if (stage == Stage::EShLangGeometry) {
            const auto count = input.extract(Text::kInvocations);
            Emit(modes, kOpExecutionMode, {main, kModeInvocations, count ? count.mapped() : 1});
        } else {
            /*
             * Evaluation defaults to counter-clockwise winding and equal spacing.
             */
            const Word spacing =
                input.erase(Text::kFractionalEvenSpacing)  ? kModeSpacingFractionalEven
                : input.erase(Text::kFractionalOddSpacing) ? kModeSpacingFractionalOdd
                                                           : kModeSpacingEqual;
            input.erase(Text::kEqualSpacing);
            Emit(modes, kOpExecutionMode, {main, spacing});
            Emit(
                modes,
                kOpExecutionMode,
                {main, input.erase(Text::kCw) ? kModeVertexOrderCw : kModeVertexOrderCcw});
            input.erase(Text::kCcw);
            if (input.erase(Text::kPointMode)) {
                Emit(modes, kOpExecutionMode, {main, kModePointMode});
            }
        }
    }
    if (stage == Stage::EShLangGeometry || stage == Stage::EShLangMesh ||
        stage == Stage::EShLangTessControl) {
        const auto vertices = output.extract(
            stage == Stage::EShLangTessControl ? Text::kVertices : Text::kMaxVertices);
        if (!vertices || !vertices.mapped()) {
            Reject(root, Message::kVertexCount);
        }
        Emit(modes, kOpExecutionMode, {main, kModeOutputVertices, vertices.mapped()});
        if (stage != Stage::EShLangTessControl) {
            const bool mesh = stage == Stage::EShLangMesh;
            if (output.erase(Text::kPoints)) {
                Emit(modes, kOpExecutionMode, {main, kModeOutputPoints});
            } else if (output.erase(mesh ? Text::kLines : Text::kLineStrip)) {
                Emit(
                    modes,
                    kOpExecutionMode,
                    {main, mesh ? kModeOutputLinesEXT : kModeOutputLineStrip});
            } else if (output.erase(mesh ? Text::kTriangles : Text::kTriangleStrip)) {
                Emit(
                    modes,
                    kOpExecutionMode,
                    {main, mesh ? kModeOutputTrianglesEXT : kModeOutputTriangleStrip});
            } else {
                Reject(root, Message::kOutputPrimitive);
            }
            if (mesh) {
                const auto count = output.extract(Text::kMaxPrimitives);
                if (!count || !count.mapped()) {
                    Reject(root, Message::kPrimitiveCount);
                }
                Emit(modes, kOpExecutionMode, {main, kModeOutputPrimitivesEXT, count.mapped()});
            }
        }
    }
    if (!input.empty() || !output.empty()) {
        Reject(root, Message::kExecutionLayout);
    }
}

}
