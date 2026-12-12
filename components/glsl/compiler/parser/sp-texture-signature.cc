/**
 * @file sp-texture-signature.cc
 * @brief Resolves texture operations from resource dimensions, argument roles and sampler flags.
 */

#include "sp-state.h"
#include "sp-sampler-shape.h"
#include <algorithm>
#include <iterator>

namespace GLSL {

namespace {

using B = IrBasicType;
using D = IrSamplerDim;
using O = IrOperatorKind;
using S = IrShaderStage;

/**
 * @brief Sampling signature features that change the number, type or order of operands.
 */
enum TextureFlag : unsigned {
    FETCH     = 1u << 0,
    PROJECT   = 1u << 1,
    LEVEL     = 1u << 2,
    GRADIENT  = 1u << 3,
    OFFSET    = 1u << 4,
    OFFSETS   = 1u << 5,
    GATHER    = 1u << 6,
    ARRAY_1D  = 1u << 7,
    ARRAY_2D  = 1u << 8,
    SPARSE    = 1u << 9,
    CLAMP_LOD = 1u << 10,
};

/**
 * @brief Source spelling, lowered operation and operand requirements of one texture function.
 */
struct TextureBuiltin {
    /**
     * @brief Exact shader spelling.
     */
    std::string_view name_;

    /**
     * @brief Operator emitted after matching the texture and its operands.
     */
    O op_;

    /**
     * @brief Optional operands and coordinate rules.
     */
    unsigned flags_ = 0;
};

/**
 * @brief Sorted signatures for texture sampling and queries over ordinary resource types.
 */
constexpr TextureBuiltin kTextureBuiltins[] = {
    {           "texelFetch",          O::EOpTextureFetch,                       FETCH},
    {     "texelFetchOffset",    O::EOpTextureFetchOffset,              FETCH | OFFSET},
    {              "texture",               O::EOpTexture,                           0},
    {       "texture1DArray",               O::EOpTexture,                    ARRAY_1D},
    {       "texture2DArray",               O::EOpTexture,                    ARRAY_2D},
    {        "textureGather",         O::EOpTextureGather,                      GATHER},
    {  "textureGatherOffset",   O::EOpTextureGatherOffset,             GATHER | OFFSET},
    { "textureGatherOffsets",  O::EOpTextureGatherOffsets,            GATHER | OFFSETS},
    {          "textureGrad",           O::EOpTextureGrad,                    GRADIENT},
    {    "textureGradOffset",     O::EOpTextureGradOffset,           GRADIENT | OFFSET},
    {           "textureLod",            O::EOpTextureLod,                       LEVEL},
    {     "textureLodOffset",      O::EOpTextureLodOffset,              LEVEL | OFFSET},
    {        "textureOffset",         O::EOpTextureOffset,                      OFFSET},
    {          "textureProj",           O::EOpTextureProj,                     PROJECT},
    {      "textureProjGrad",       O::EOpTextureProjGrad,          PROJECT | GRADIENT},
    {"textureProjGradOffset", O::EOpTextureProjGradOffset, PROJECT | GRADIENT | OFFSET},
    {       "textureProjLod",        O::EOpTextureProjLod,             PROJECT | LEVEL},
    { "textureProjLodOffset",  O::EOpTextureProjLodOffset,    PROJECT | LEVEL | OFFSET},
    {    "textureProjOffset",     O::EOpTextureProjOffset,            PROJECT | OFFSET},
    {      "textureQueryLOD",       O::EOpTextureQueryLod,                           0},
    {   "textureQueryLevels",    O::EOpTextureQueryLevels,                           0},
    {      "textureQueryLod",       O::EOpTextureQueryLod,                           0},
    {       "textureSamples",   O::EOpTextureQuerySamples,                           0},
    {          "textureSize",      O::EOpTextureQuerySize,                           0},
};

/**
 * @brief Extension-only sparse sampling, clamping and gather level operations.
 */
constexpr TextureBuiltin kExtendedTextures[] = {
    {             "sparseTexelFetchARB",O::EOpSparseTextureFetch,SPARSE | FETCH                                                                          },
    {       "sparseTexelFetchOffsetARB",   O::EOpSparseTextureFetchOffset,       SPARSE | FETCH | OFFSET},
    {                "sparseTextureARB",              O::EOpSparseTexture,                        SPARSE},
    {           "sparseTextureClampARB",         O::EOpSparseTextureClamp,            SPARSE | CLAMP_LOD},
    {          "sparseTextureGatherARB",        O::EOpSparseTextureGather,               SPARSE | GATHER},
    {       "sparseTextureGatherLodAMD",     O::EOpSparseTextureGatherLod,       SPARSE | GATHER | LEVEL},
    { "sparseTextureGatherLodOffsetAMD",
     O::EOpSparseTextureGatherLodOffset,
     SPARSE | GATHER | LEVEL | OFFSET                                                                   },
    {"sparseTextureGatherLodOffsetsAMD",
     O::EOpSparseTextureGatherLodOffsets,
     SPARSE | GATHER | LEVEL | OFFSETS                                                                  },
    {    "sparseTextureGatherOffsetARB",  O::EOpSparseTextureGatherOffset,      SPARSE | GATHER | OFFSET},
    {   "sparseTextureGatherOffsetsARB", O::EOpSparseTextureGatherOffsets,     SPARSE | GATHER | OFFSETS},
    {            "sparseTextureGradARB",          O::EOpSparseTextureGrad,             SPARSE | GRADIENT},
    {       "sparseTextureGradClampARB",     O::EOpSparseTextureGradClamp, SPARSE | GRADIENT | CLAMP_LOD},
    {      "sparseTextureGradOffsetARB",    O::EOpSparseTextureGradOffset,    SPARSE | GRADIENT | OFFSET},
    { "sparseTextureGradOffsetClampARB",
     O::EOpSparseTextureGradOffsetClamp,
     SPARSE | GRADIENT | OFFSET | CLAMP_LOD                                                             },
    {             "sparseTextureLodARB",           O::EOpSparseTextureLod,                SPARSE | LEVEL},
    {       "sparseTextureLodOffsetARB",     O::EOpSparseTextureLodOffset,       SPARSE | LEVEL | OFFSET},
    {          "sparseTextureOffsetARB",        O::EOpSparseTextureOffset,               SPARSE | OFFSET},
    {     "sparseTextureOffsetClampARB",   O::EOpSparseTextureOffsetClamp,   SPARSE | OFFSET | CLAMP_LOD},
    {                 "textureClampARB",               O::EOpTextureClamp,                     CLAMP_LOD},
    {             "textureGatherLodAMD",           O::EOpTextureGatherLod,                GATHER | LEVEL},
    {       "textureGatherLodOffsetAMD",     O::EOpTextureGatherLodOffset,       GATHER | LEVEL | OFFSET},
    {      "textureGatherLodOffsetsAMD",    O::EOpTextureGatherLodOffsets,      GATHER | LEVEL | OFFSETS},
    {             "textureGradClampARB",           O::EOpTextureGradClamp,          GRADIENT | CLAMP_LOD},
    {       "textureGradOffsetClampARB",     O::EOpTextureGradOffsetClamp, GRADIENT | OFFSET | CLAMP_LOD},
    {           "textureOffsetClampARB",         O::EOpTextureOffsetClamp,            OFFSET | CLAMP_LOD},
};

/**
 * @brief QCOM image processing signatures and their required extension.
 */
constexpr TextureBuiltin kImageProcessing[] = {
    {"textureBlockMatchGatherSADQCOM", O::EOpImageBlockMatchGatherSADQCOM, QCOM_IMAGE_PROCESSING2},
    {"textureBlockMatchGatherSSDQCOM", O::EOpImageBlockMatchGatherSSDQCOM, QCOM_IMAGE_PROCESSING2},
    {      "textureBlockMatchSADQCOM",       O::EOpImageBlockMatchSADQCOM,  QCOM_IMAGE_PROCESSING},
    {      "textureBlockMatchSSDQCOM",       O::EOpImageBlockMatchSSDQCOM,  QCOM_IMAGE_PROCESSING},
    {"textureBlockMatchWindowSADQCOM", O::EOpImageBlockMatchWindowSADQCOM, QCOM_IMAGE_PROCESSING2},
    {"textureBlockMatchWindowSSDQCOM", O::EOpImageBlockMatchWindowSSDQCOM, QCOM_IMAGE_PROCESSING2},
    {          "textureBoxFilterQCOM",           O::EOpImageBoxFilterQCOM,  QCOM_IMAGE_PROCESSING},
    {           "textureWeightedQCOM",      O::EOpImageSampleWeightedQCOM,  QCOM_IMAGE_PROCESSING},
};

/**
 * @brief Checks that a signature table can be searched by exact spelling.
 * @param entries Compile-time table in ascending spelling order.
 * @return Whether the keys are sorted and unique.
 */
template <std::size_t N>
constexpr bool Sorted(const TextureBuiltin (&entries)[N]) noexcept {
    for (std::size_t i = 1; i < N; ++i) {
        if (entries[i - 1].name_ >= entries[i].name_) {
            return false;
        }
    }
    return true;
}

static_assert(Sorted(kTextureBuiltins) && Sorted(kExtendedTextures) && Sorted(kImageProcessing));

/**
 * @brief Looks up a builtin without allocating a string or a candidate list.
 * @param entries Sorted signatures to search.
 * @param spelling Exact shader spelling.
 * @return Signature when present.
 */
template <std::size_t N>
const TextureBuiltin* FindTexture(
    const TextureBuiltin (&entries)[N],
    std::string_view spelling) noexcept {
    const auto* entry = std::lower_bound(
        std::begin(entries),
        std::end(entries),
        spelling,
        [](const TextureBuiltin& builtin, std::string_view name) { return builtin.name_ < name; });
    return entry != std::end(entries) && entry->name_ == spelling ? entry : nullptr;
}

/**
 * @brief Consumes one operand matching the requested scalar, vector or sized offset array.
 * @param argument Next operand to check.
 * @param basic Required component type.
 * @param width Required number of components.
 * @param extent Required single dimension, or zero for a non-array operand.
 * @return Whether an operand of the requested shape was consumed.
 */
bool Consume(const IrNode*& argument, B basic, unsigned width, unsigned extent = 0) noexcept {
    if (argument == nullptr) {
        return false;
    }
    const auto& type  = static_cast<const IrTyped&>(*argument).type_;
    const auto* array = type.array_sizes_;
    if (type.basic_type_ != basic || type.vector_size_ != width || type.vector1_ ||
        type.matrix_cols_ != 0 || type.coopvec_nv_ || type.coopmat_khr_ || type.coopmat_nv_ ||
        (extent == 0 ? array != nullptr
                     : array == nullptr || array->sizes_.size() != 1 ||
                           array->sizes_.front().size_ != extent)) {
        return false;
    }
    argument = argument->GetSibling();
    return true;
}

/**
 * @brief Checks a filter's sampled image operand or its array of weights.
 * @param argument Current resource operand, advanced only when matched.
 * @param weights Whether this operand is a one- or two-dimensional weight array.
 * @return Whether the declared resource type matches the operation.
 */
bool ConsumeProcessingImage(const IrNode*& argument, bool weights = false) noexcept {
    if (argument == nullptr) {
        return false;
    }
    const auto& type    = static_cast<const IrTyped&>(*argument).type_;
    const auto& sampler = type.sampler_;
    if (type.basic_type_ != B::EbtSampler || type.array_sizes_ != nullptr || !sampler.combined_ ||
        sampler.type_ != B::EbtFloat || sampler.ms_ || sampler.shadow_ ||
        sampler.arrayed_ != weights ||
        (sampler.dim_ != D::Esd2D && !(weights && sampler.dim_ == D::Esd1D))) {
        return false;
    }
    argument = argument->GetSibling();
    return true;
}

/**
 * @brief Checks the filter inputs and records its floating-point four-lane result.
 * @param call Operation receiving the resolved QCOM intrinsic.
 * @param argument First sampled image operand.
 * @param extensions Image processing extensions active at the call site.
 * @return Whether the named image processing signature matched.
 */
bool ResolveImageProcessing(
    IrAggregate&     call,
    const IrNode*    argument,
    ParserExtensions extensions) noexcept {
    const auto* entry = FindTexture(kImageProcessing, call.name_);
    if (entry == nullptr || (extensions & entry->flags_) == 0 ||
        !ConsumeProcessingImage(argument)) {
        return false;
    }

    bool matches;
    if (entry->op_ == O::EOpImageSampleWeightedQCOM) {
        matches = Consume(argument, B::EbtFloat, 2) && ConsumeProcessingImage(argument, true);
    } else if (entry->op_ == O::EOpImageBoxFilterQCOM) {
        matches = Consume(argument, B::EbtFloat, 2) && Consume(argument, B::EbtFloat, 2);
    } else {
        matches = Consume(argument, B::EbtUint, 2) && ConsumeProcessingImage(argument) &&
                  Consume(argument, B::EbtUint, 2) && Consume(argument, B::EbtUint, 2);
    }
    if (!matches || argument != nullptr) {
        return false;
    }
    call.op_                = entry->op_;
    call.type_.basic_type_  = B::EbtFloat;
    call.type_.vector_size_ = 4;
    return true;
}

/**
 * @brief Checks gather coordinates, depth reference, offsets and optional component selection.
 * @param sampler Descriptor of the source texture.
 * @param flags Gather family, including offsets, level and sparse output.
 * @param coordinates Component type of coordinates, level and bias.
 * @param argument First operand after the sampler.
 * @param bias_allowed Whether an AMD gather bias is available in this shader stage.
 * @param output Set to the output texel argument for a sparse gather.
 * @return Whether the gather arguments match a supported overload.
 */
bool Gather(
    const IrSampler& sampler,
    unsigned         flags,
    B                coordinates,
    const IrNode*    argument,
    bool             bias_allowed,
    const IrNode*&   output) noexcept {
    const auto dimension = sampler.dim_;
    const bool level     = (flags & LEVEL) != 0;
    if (sampler.ms_ || !sampler.combined_ ||
        (dimension != D::Esd2D && dimension != D::EsdRect && dimension != D::EsdCube) ||
        (dimension == D::EsdCube && (flags & (OFFSET | OFFSETS)) != 0) ||
        !Consume(argument, coordinates, SpSpatialWidth(dimension) + sampler.arrayed_) ||
        (sampler.shadow_ && !Consume(argument, B::EbtFloat, 1)) ||
        (level &&
         (sampler.shadow_ || dimension == D::EsdRect || !Consume(argument, coordinates, 1)))) {
        return false;
    }
    if ((flags & (OFFSET | OFFSETS)) != 0 &&
        !Consume(argument, B::EbtInt, 2, (flags & OFFSETS) != 0 ? 4 : 0)) {
        return false;
    }
    if ((flags & SPARSE) != 0) {
        output = argument;
        if (output == nullptr || !Consume(
                                     argument,
                                     static_cast<const IrTyped&>(*output).type_.basic_type_,
                                     sampler.vector_size_)) {
            return false;
        }
    }
    if (argument == nullptr) {
        return true;
    }
    if (sampler.shadow_ || !Consume(argument, B::EbtInt, 1)) {
        return false;
    }
    return argument == nullptr || (bias_allowed && !level && dimension != D::EsdRect &&
                                   Consume(argument, coordinates, 1) && argument == nullptr);
}

/**
 * @brief Checks the extra operands and coordinate width of a sample or texel fetch.
 * @param sampler Descriptor of the source texture.
 * @param flags Signature details selecting mip levels, projection, gradients and offsets.
 * @param coordinates_type Component type of floating-point coordinates and gradients.
 * @param argument First operand after the sampler.
 * @param bias_allowed Whether this stage exposes the optional bias argument.
 * @param output Set to the output texel argument for a sparse sample or fetch.
 * @return Whether the call matches an ordinary texture sample or fetch.
 */
bool Sample(
    const IrSampler& sampler,
    unsigned         flags,
    B                coordinates_type,
    const IrNode*    argument,
    bool             bias_allowed,
    const IrNode*&   output) noexcept {
    const auto dimension = sampler.dim_;
    const bool cube      = dimension == D::EsdCube;
    const bool buffer    = dimension == D::EsdBuffer;
    const bool rect      = dimension == D::EsdRect;
    const bool fetch     = (flags & FETCH) != 0;
    const bool projected = (flags & PROJECT) != 0;
    const bool gradient  = (flags & GRADIENT) != 0;
    const bool clamp     = (flags & CLAMP_LOD) != 0;
    const bool sparse    = (flags & SPARSE) != 0;
    const auto spatial   = SpSpatialWidth(dimension);
    if ((fetch ? sampler.shadow_ || cube : !sampler.combined_ || sampler.ms_ || buffer) ||
        (projected && (sampler.arrayed_ || cube)) || ((flags & LEVEL) != 0 && rect) ||
        (clamp && !gradient && !bias_allowed) || (sparse && (dimension == D::Esd1D || buffer)) ||
        ((flags & OFFSET) != 0 && (cube || buffer || sampler.ms_)) ||
        ((flags & ARRAY_1D) != 0 && (dimension != D::Esd1D || !sampler.arrayed_)) ||
        ((flags & ARRAY_2D) != 0 && (dimension != D::Esd2D || !sampler.arrayed_))) {
        return false;
    }

    auto coordinates = spatial + sampler.arrayed_;
    if (sampler.shadow_) {
        coordinates = std::max(coordinates, 2u) + 1;
    }
    coordinates += projected;
    bool separate_reference = coordinates > 4;
    if (coordinates_type == B::EbtFloat16 && sampler.shadow_ && !separate_reference) {
        separate_reference = true;
        --coordinates;
    }
    const auto coordinate_type = fetch ? B::EbtInt : coordinates_type;
    if (!Consume(argument, coordinate_type, std::min(coordinates, 4u)) &&
        !(projected && !sampler.shadow_ && Consume(argument, coordinates_type, 4))) {
        return false;
    }
    if ((separate_reference && !Consume(argument, B::EbtFloat, 1)) ||
        (fetch && !buffer && !rect && !Consume(argument, B::EbtInt, 1)) ||
        ((flags & LEVEL) != 0 && !Consume(argument, coordinates_type, 1)) ||
        (gradient && (!Consume(argument, coordinates_type, spatial) ||
                      !Consume(argument, coordinates_type, spatial))) ||
        ((flags & OFFSET) != 0 && !Consume(argument, B::EbtInt, spatial)) ||
        (clamp && !Consume(argument, coordinates_type, 1))) {
        return false;
    }
    if (sparse) {
        output = argument;
        if (output == nullptr || !Consume(
                                     argument,
                                     static_cast<const IrTyped&>(*output).type_.basic_type_,
                                     sampler.shadow_ ? 1 : sampler.vector_size_)) {
            return false;
        }
    }

    return argument == nullptr ||
           (bias_allowed && !fetch && (flags & (LEVEL | GRADIENT)) == 0 && !rect && !buffer &&
            Consume(argument, coordinates_type, 1) && argument == nullptr);
}

}

/**
 * @brief Selects a texture intrinsic and computes its result from the sampled resource type.
 * @param call Call without a user-defined overload.
 * @param resource First argument identifying the texture.
 * @param extensions Extensions active at the call.
 * @return Whether the texture and argument shapes matched the named operation.
 */
bool ParserState::ResolveTextureBuiltin(
    IrAggregate&     call,
    const IrNode&    resource,
    ParserExtensions extensions) const noexcept {
    const auto& type    = static_cast<const IrTyped&>(resource).type_;
    const auto& sampler = type.sampler_;
    const auto  spatial = SpSpatialWidth(sampler.dim_);
    if (type.array_sizes_ != nullptr || sampler.sampler_ || spatial == 0 ||
        sampler.struct_return_index_ != 15) {
        return false;
    }
    const auto* entry = FindTexture(kTextureBuiltins, call.name_);
    if (entry == nullptr) {
        if ((extensions & (QCOM_IMAGE_PROCESSING | QCOM_IMAGE_PROCESSING2)) != 0 &&
            language_version_ >= (essl_ ? 310 : 140) &&
            ResolveImageProcessing(call, &resource, extensions)) {
            return true;
        }
        if (essl_ || language_version_ < 450) {
            return false;
        }
        entry = FindTexture(kExtendedTextures, call.name_);
        if (entry == nullptr) {
            return false;
        }
        const auto flags   = entry->flags_;
        const auto feature = (flags & CLAMP_LOD) != 0 ? ARB_SPARSE_TEXTURE_CLAMP
                             : (flags & (GATHER | LEVEL)) == (GATHER | LEVEL)
                                 ? AMD_TEXTURE_GATHER_BIAS_LOD
                                 : ARB_SPARSE_TEXTURE2;
        if ((extensions & feature) == 0) {
            return false;
        }
    }

    auto*      argument = resource.GetSibling();
    const bool has_mips =
        !sampler.ms_ && sampler.dim_ != D::EsdRect && sampler.dim_ != D::EsdBuffer;
    const bool gather          = (entry->flags_ & GATHER) != 0;
    auto       coordinate_type = B::EbtFloat;
    if (sampler.type_ == B::EbtFloat16 && (extensions & AMD_GPU_SHADER_HALF_FLOAT_FETCH) != 0 &&
        argument != nullptr &&
        static_cast<const IrTyped&>(*argument).type_.basic_type_ == B::EbtFloat16) {
        coordinate_type = B::EbtFloat16;
    }
    IrType result;
    switch (entry->op_) {
    case O::EOpTextureQuerySize:
        if ((has_mips && !Consume(argument, B::EbtInt, 1)) || argument != nullptr) {
            return false;
        }
        result.basic_type_  = B::EbtInt;
        result.vector_size_ = SpSizeWidth(sampler);
        break;
    case O::EOpTextureQueryLevels:
    case O::EOpTextureQuerySamples:
        if (argument != nullptr ||
            (entry->op_ == O::EOpTextureQueryLevels ? !has_mips : !sampler.ms_)) {
            return false;
        }
        result.basic_type_ = B::EbtInt;
        break;
    case O::EOpTextureQueryLod:
        if (!has_mips || !sampler.combined_ || !Consume(argument, coordinate_type, spatial) ||
            argument != nullptr) {
            return false;
        }
        result.basic_type_  = B::EbtFloat;
        result.vector_size_ = 2;
        break;
    default: {
        const bool bias = stage_ == S::EShLangFragment || stage_ == S::EShLangCompute;
        const bool gather_bias =
            stage_ == S::EShLangFragment && (extensions & AMD_TEXTURE_GATHER_BIAS_LOD) != 0;
        const IrNode* output = nullptr;
        const bool    compatible =
            gather ? Gather(sampler, entry->flags_, coordinate_type, argument, gather_bias, output)
                      : Sample(sampler, entry->flags_, coordinate_type, argument, bias, output);
        if (!compatible) {
            return false;
        }
        if (output != nullptr) {
            const auto output_type = static_cast<const IrTyped&>(*output).type_.basic_type_;
            if (sampler.type_ != output_type &&
                !CanPromoteNumeric(sampler.type_, output_type, extensions)) {
                return false;
            }
            std::uint8_t output_index = 0;
            for (const auto* operand = &resource; operand != output;
                 operand = operand->GetSibling()) {
                ++output_index;
            }
            call.builtin_output_argument_ = output_index;
            result.basic_type_ = B::EbtInt;
        } else {
            result.basic_type_  = sampler.type_;
            result.vector_size_ = sampler.shadow_ && !gather ? 1 : sampler.vector_size_;
        }
        break;
    }
    }
    call.op_   = entry->op_;
    call.type_ = result;
    return true;
}

}
