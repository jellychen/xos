/**
 * @file sp-texture-extension-builtins.cc
 * @brief Resolves NV texture footprints and AMD fragment-mask sampling.
 */

#include "sp-state.h"

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;
using D = IrSamplerDim;

/**
 * @brief Checks the lane count of a plain numeric or Boolean operand.
 * @param type Operand after resolving its declaration.
 * @param lanes Required width, including one for scalar operands.
 * @return Whether the value has the expected shape.
 */
bool HasLanes(const IrType& type, unsigned lanes) noexcept {
    return type.vector_size_ == lanes && !type.vector1_ && type.matrix_cols_ == 0 &&
           type.array_sizes_ == nullptr && type.type_parameters_ == nullptr;
}

}

/**
 * @brief Types extended texture operations and records a footprint's output parameter.
 * @param call Source call with the sampled resource followed by coordinates and controls.
 * @param resource First argument carrying the sampler or attachment type.
 * @param extensions Numeric conversions and texture extensions active at the call.
 * @return Whether the resource and operands match a supported overload.
 */
bool ParserState::ResolveExtendedTextureBuiltin(
    IrAggregate&     call,
    const IrNode&    resource,
    ParserExtensions extensions) {
    const auto& type = static_cast<const IrTyped&>(*resource.GetTarget()).type_;
    if (type.array_sizes_ != nullptr) {
        return false;
    }
    const auto&      sampler = type.sampler_;
    const auto*      next    = resource.GetSibling();
    std::array<B, 9> components;
    components[0]        = B::EbtSampler;
    unsigned   count     = 1;
    bool       converted = false;
    const auto consume   = [&](B basic, unsigned lanes) {
        if (next == nullptr || count == components.size()) {
            return false;
        }
        const auto& operand = static_cast<const IrTyped&>(*next->GetTarget()).type_;
        if (!HasLanes(operand, lanes) ||
            (operand.basic_type_ != basic &&
             !CanPromoteNumeric(operand.basic_type_, basic, extensions))) {
            return false;
        }
        converted |= operand.basic_type_ != basic;
        components[count++] = basic;
        next                = next->GetSibling();
        return true;
    };

    const std::string_view name = call.name_;
    if (!essl_ && language_version_ >= 450 && (extensions & AMD_SHADER_FRAGMENT_MASK) != 0 &&
        (name == "fragmentMaskFetchAMD" || name == "fragmentFetchAMD")) {
        const bool subpass = sampler.dim_ == D::EsdSubpass && target_ >= GLSL_TARGET_VULKAN_1_0 &&
                             stage_ == IrShaderStage::EShLangFragment;
        const bool multisample = sampler.dim_ == D::Esd2D && sampler.combined_;
        const bool mask        = name == "fragmentMaskFetchAMD";
        if (!sampler.ms_ || (!subpass && !multisample) ||
            (sampler.type_ != B::EbtFloat && sampler.type_ != B::EbtInt &&
             sampler.type_ != B::EbtUint) ||
            (multisample && !consume(B::EbtInt, sampler.arrayed_ ? 3 : 2)) ||
            (!mask && !consume(B::EbtUint, 1)) || next != nullptr) {
            return false;
        }
        call.op_                = mask ? O::EOpFragmentMaskFetch : O::EOpFragmentFetch;
        call.type_.basic_type_  = mask ? B::EbtUint : sampler.type_;
        call.type_.vector_size_ = mask ? 1 : 4;
    } else {
        if ((extensions & NV_SHADER_TEXTURE_FOOTPRINT) == 0 ||
            language_version_ < (essl_ ? 320 : 450) || !sampler.combined_ || sampler.ms_ ||
            sampler.arrayed_ || sampler.shadow_ || sampler.type_ != B::EbtFloat ||
            (sampler.dim_ != D::Esd2D && sampler.dim_ != D::Esd3D)) {
            return false;
        }
        const bool base       = name == "textureFootprintNV";
        const bool clamp      = name == "textureFootprintClampNV";
        const bool lod        = name == "textureFootprintLodNV";
        const bool grad       = name == "textureFootprintGradNV";
        const bool grad_clamp = name == "textureFootprintGradClampNV";
        if (!base && !clamp && !lod && !grad && !grad_clamp) {
            return false;
        }
        const unsigned width = sampler.dim_ == D::Esd2D ? 2 : 3;
        if (!consume(B::EbtFloat, width) ||
            ((grad || grad_clamp) &&
             (width != 2 || !consume(B::EbtFloat, 2) || !consume(B::EbtFloat, 2))) ||
            ((clamp || lod || grad_clamp) && !consume(B::EbtFloat, 1)) || !consume(B::EbtInt, 1) ||
            !consume(B::EbtBool, 1) || next == nullptr) {
            return false;
        }
        const auto&            output = static_cast<const IrTyped&>(*next->GetTarget()).type_;
        const std::string_view footprint =
            width == 2 ? "gl_TextureFootprint2DNV" : "gl_TextureFootprint3DNV";
        if (output.basic_type_ != B::EbtStruct || output.array_sizes_ != nullptr ||
            output.type_name_ == nullptr || *output.type_name_ != footprint) {
            return false;
        }
        const auto output_index = count;
        components[count++]     = B::EbtStruct;
        next                    = next->GetSibling();
        if (next != nullptr && ((!base && !clamp) || !consume(B::EbtFloat, 1) || next != nullptr)) {
            return false;
        }
        call.op_                      = base    ? O::EOpImageSampleFootprintNV
                                        : clamp ? O::EOpImageSampleFootprintClampNV
                                        : lod   ? O::EOpImageSampleFootprintLodNV
                                        : grad  ? O::EOpImageSampleFootprintGradNV
                                                : O::EOpImageSampleFootprintGradClampNV;
        call.type_.basic_type_        = B::EbtBool;
        call.builtin_output_argument_ = output_index;
    }
    if (converted) {
        ConvertCallArguments(call, components.data(), count, extensions);
    }
    return true;
}

}
