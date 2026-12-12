/**
 * @file sp-tile-image-builtins.cc
 * @brief Resolves Vulkan fragment reads of color, depth and stencil attachments.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Selects the attachment result type and resolves the optional signed sample index.
 * @param call Parsed call with its arguments in source order.
 * @param argument First source argument, if present.
 * @param extensions Numeric conversion rules in scope at the call site.
 * @return Whether the callee and operands match a tile-image overload.
 */
bool ParserState::ResolveTileImageBuiltin(
    IrAggregate&     call,
    const IrNode*    argument,
    ParserExtensions extensions) {
    using B            = IrBasicType;
    using O            = IrOperatorKind;
    const bool color   = call.name_ == "colorAttachmentReadEXT";
    const bool depth   = call.name_ == "depthAttachmentReadEXT";
    const bool stencil = call.name_ == "stencilAttachmentReadEXT";
    if (!color && !depth && !stencil) {
        return false;
    }

    auto        component = depth ? B::EbtFloat : B::EbtUint;
    const auto* sample    = argument;
    if (color) {
        if (argument == nullptr) {
            return false;
        }
        const auto& attachment = static_cast<const IrTyped&>(*argument->GetTarget()).type_;
        if (attachment.basic_type_ != B::EbtSampler || attachment.array_sizes_ != nullptr ||
            attachment.sampler_.dim_ != IrSamplerDim::EsdAttachmentEXT) {
            return false;
        }
        component = attachment.sampler_.type_;
        sample    = argument->GetSibling();
    }
    if (sample != nullptr) {
        const auto& type = static_cast<const IrTyped&>(*sample->GetTarget()).type_;
        if (sample->GetSibling() != nullptr || type.array_sizes_ != nullptr ||
            type.matrix_cols_ != 0 || type.vector_size_ != 1 || type.vector1_ || type.coopvec_nv_ ||
            type.coopmat_nv_ || type.coopmat_khr_ || type.tensor_rank_arm_ != 0) {
            return false;
        }
        if (type.basic_type_ != B::EbtInt) {
            if (!CanPromoteNumeric(type.basic_type_, B::EbtInt, extensions)) {
                return false;
            }
            const B types[] = {B::EbtSampler, B::EbtInt};
            ConvertCallArguments(call, color ? types : types + 1, color ? 2 : 1, extensions);
        }
    }

    call.op_                = color   ? O::EOpColorAttachmentReadEXT
                              : depth ? O::EOpDepthAttachmentReadEXT
                                      : O::EOpStencilAttachmentReadEXT;
    call.type_.basic_type_  = component;
    call.type_.vector_size_ = color ? 4 : 1;
    if (!color) {
        call.type_.qualifier_.precision_ =
            depth ? IrPrecisionQualifier::EpqHigh : IrPrecisionQualifier::EpqLow;
    }
    return true;
}

}
