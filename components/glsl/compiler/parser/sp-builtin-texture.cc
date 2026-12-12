/**
 * @file sp-builtin-texture.cc
 * @brief Resolves legacy texture spellings to their typed sampling operators.
 */

#include "sp-state.h"
#include "sp-sampler-shape.h"
#include <algorithm>
#include <iterator>

namespace GLSL {

namespace {

using D = IrSamplerDim;
using O = IrOperatorKind;

/**
 * @brief Describes a legacy floating-point texture overload.
 */
struct LegacySample {
    /**
     * @brief Source spelling used for ordered lookup.
     */
    std::string_view name_;

    /**
     * @brief Lowered texture operator.
     */
    O op_;

    /**
     * @brief Required texture dimension.
     */
    D dimension_;

    /**
     * @brief A bit set for each supported coordinate width.
     */
    unsigned coordinates_;

    /**
     * @brief Whether the sampler has a depth reference component.
     */
    bool shadow_ = false;

    /**
     * @brief Whether a coordinate selects an array layer.
     */
    bool arrayed_ = false;
};

/**
 * @brief Legacy GLSL sampling operations and their coordinate overloads.
 */
constexpr LegacySample kSamples[] = {
    {"shadow1D", O::EOpTexture, D::Esd1D, 1u << 3, true},
    {"shadow1DArray", O::EOpTexture, D::Esd1D, 1u << 3, true, true},
    {"shadow1DArrayLod", O::EOpTextureLod, D::Esd1D, 1u << 3, true, true},
    {"shadow1DGradARB", O::EOpTextureGrad, D::Esd1D, 1u << 3, true},
    {"shadow1DLod", O::EOpTextureLod, D::Esd1D, 1u << 3, true},
    {"shadow1DProj", O::EOpTextureProj, D::Esd1D, 1u << 4, true},
    {"shadow1DProjGradARB", O::EOpTextureProjGrad, D::Esd1D, 1u << 4, true},
    {"shadow1DProjLod", O::EOpTextureProjLod, D::Esd1D, 1u << 4, true},
    {"shadow2D", O::EOpTexture, D::Esd2D, 1u << 3, true},
    {"shadow2DArray", O::EOpTexture, D::Esd2D, 1u << 4, true, true},
    {"shadow2DGradARB", O::EOpTextureGrad, D::Esd2D, 1u << 3, true},
    {"shadow2DLod", O::EOpTextureLod, D::Esd2D, 1u << 3, true},
    {"shadow2DProj", O::EOpTextureProj, D::Esd2D, 1u << 4, true},
    {"shadow2DProjGradARB", O::EOpTextureProjGrad, D::Esd2D, 1u << 4, true},
    {"shadow2DProjLod", O::EOpTextureProjLod, D::Esd2D, 1u << 4, true},
    {"shadow2DRect", O::EOpTexture, D::EsdRect, 1u << 3, true},
    {"shadow2DRectGradARB", O::EOpTextureGrad, D::EsdRect, 1u << 3, true},
    {"shadow2DRectProj", O::EOpTextureProj, D::EsdRect, 1u << 4, true},
    {"shadow2DRectProjGradARB", O::EOpTextureProjGrad, D::EsdRect, 1u << 4, true},
    {"texture1D", O::EOpTexture, D::Esd1D, 1u << 1},
    {"texture1DArrayLod", O::EOpTextureLod, D::Esd1D, 1u << 2, false, true},
    {"texture1DGradARB", O::EOpTextureGrad, D::Esd1D, 1u << 1},
    {"texture1DLod", O::EOpTextureLod, D::Esd1D, 1u << 1},
    {"texture1DProj", O::EOpTextureProj, D::Esd1D, (1u << 2) | (1u << 4)},
    {"texture1DProjGradARB", O::EOpTextureProjGrad, D::Esd1D, (1u << 2) | (1u << 4)},
    {"texture1DProjLod", O::EOpTextureProjLod, D::Esd1D, (1u << 2) | (1u << 4)},
    {"texture2D", O::EOpTexture, D::Esd2D, 1u << 2},
    {"texture2DArrayLod", O::EOpTextureLod, D::Esd2D, 1u << 3, false, true},
    {"texture2DGradARB", O::EOpTextureGrad, D::Esd2D, 1u << 2},
    {"texture2DGradEXT", O::EOpTextureGrad, D::Esd2D, 1u << 2},
    {"texture2DLod", O::EOpTextureLod, D::Esd2D, 1u << 2},
    {"texture2DLodEXT", O::EOpTextureLod, D::Esd2D, 1u << 2},
    {"texture2DProj", O::EOpTextureProj, D::Esd2D, (1u << 3) | (1u << 4)},
    {"texture2DProjGradARB", O::EOpTextureProjGrad, D::Esd2D, (1u << 3) | (1u << 4)},
    {"texture2DProjGradEXT", O::EOpTextureProjGrad, D::Esd2D, (1u << 3) | (1u << 4)},
    {"texture2DProjLod", O::EOpTextureProjLod, D::Esd2D, (1u << 3) | (1u << 4)},
    {"texture2DProjLodEXT", O::EOpTextureProjLod, D::Esd2D, (1u << 3) | (1u << 4)},
    {"texture2DRect", O::EOpTexture, D::EsdRect, 1u << 2},
    {"texture2DRectGradARB", O::EOpTextureGrad, D::EsdRect, 1u << 2},
    {"texture2DRectProj", O::EOpTextureProj, D::EsdRect, (1u << 3) | (1u << 4)},
    {"texture2DRectProjGradARB", O::EOpTextureProjGrad, D::EsdRect, (1u << 3) | (1u << 4)},
    {"texture3D", O::EOpTexture, D::Esd3D, 1u << 3},
    {"texture3DGradARB", O::EOpTextureGrad, D::Esd3D, 1u << 3},
    {"texture3DLod", O::EOpTextureLod, D::Esd3D, 1u << 3},
    {"texture3DProj", O::EOpTextureProj, D::Esd3D, 1u << 4},
    {"texture3DProjGradARB", O::EOpTextureProjGrad, D::Esd3D, 1u << 4},
    {"texture3DProjLod", O::EOpTextureProjLod, D::Esd3D, 1u << 4},
    {"textureCube", O::EOpTexture, D::EsdCube, 1u << 3},
    {"textureCubeGradARB", O::EOpTextureGrad, D::EsdCube, 1u << 3},
    {"textureCubeGradEXT", O::EOpTextureGrad, D::EsdCube, 1u << 3},
    {"textureCubeLod", O::EOpTextureLod, D::EsdCube, 1u << 3},
    {"textureCubeLodEXT", O::EOpTextureLod, D::EsdCube, 1u << 3},
};

static_assert([] {
    for (std::size_t i = 1; i < std::size(kSamples); ++i) {
        if (kSamples[i - 1].name_ >= kSamples[i].name_) {
            return false;
        }
    }
    return true;
}());

/**
 * @brief Checks a float coordinate or LOD argument against accepted component counts.
 * @param argument Supplied argument.
 * @param widths Bit set for each permitted width.
 * @return Whether the argument has an exact accepted floating-point shape.
 */
bool Coordinates(const IrNode& argument, unsigned widths) noexcept {
    const auto& type = static_cast<const IrTyped&>(*argument.GetTarget()).type_;
    return type.basic_type_ == IrBasicType::EbtFloat && type.vector_size_ < 5 &&
           (widths & (1u << type.vector_size_)) != 0 && type.array_sizes_ == nullptr &&
           type.matrix_cols_ == 0 && !type.vector1_ && !type.coopvec_nv_;
}

}

/**
 * @brief Binds a call to a legacy texture operation when the sampler and coordinates match.
 * @param call Unresolved call.
 * @param argument First supplied argument.
 * @param arrays_only Whether only names provided by GL_EXT_texture_array are visible.
 */
void ParserState::ResolveLegacyTexture(IrAggregate& call, const IrNode& argument, bool arrays_only)
    const noexcept {
    using B                  = IrBasicType;
    const auto& sampler_type = static_cast<const IrTyped&>(*argument.GetTarget()).type_;
    const auto* coordinates  = argument.GetSibling();
    if (sampler_type.basic_type_ != B::EbtSampler || sampler_type.array_sizes_ != nullptr ||
        coordinates == nullptr) {
        return;
    }
    const auto* sample = std::lower_bound(
        std::begin(kSamples),
        std::end(kSamples),
        std::string_view(call.name_),
        [](const LegacySample& entry, std::string_view name) { return entry.name_ < name; });
    if (sample == std::end(kSamples) || sample->name_ != call.name_ ||
        (arrays_only && !sample->arrayed_)) {
        return;
    }
    const auto& sampler = sampler_type.sampler_;
    if (sampler.dim_ != sample->dimension_ || sampler.type_ != B::EbtFloat || !sampler.combined_ ||
        sampler.ms_ || sampler.shadow_ != sample->shadow_ || sampler.arrayed_ != sample->arrayed_ ||
        !Coordinates(*coordinates, sample->coordinates_)) {
        return;
    }

    const auto* third    = coordinates->GetSibling();
    const bool  lod      = sample->op_ == O::EOpTextureLod || sample->op_ == O::EOpTextureProjLod;
    const bool  gradient = sample->op_ == O::EOpTextureGrad || sample->op_ == O::EOpTextureProjGrad;
    if (gradient) {
        const auto* fourth = third == nullptr ? nullptr : third->GetSibling();
        const auto  widths = 1u << SpSpatialWidth(sampler.dim_);
        if (fourth == nullptr || fourth->GetSibling() != nullptr || !Coordinates(*third, widths) ||
            !Coordinates(*fourth, widths)) {
            return;
        }
    } else if (
        third == nullptr
            ? lod
            : third->GetSibling() != nullptr || !Coordinates(*third, 1u << 1) ||
                  (!lod && !sample->arrayed_ && stage_ != IrShaderStage::EShLangFragment)) {
        return;
    }
    call.op_                = sample->op_;
    call.type_.basic_type_  = B::EbtFloat;
    call.type_.vector_size_ = 4;
}

}
