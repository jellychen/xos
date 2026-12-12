/**
 * @file sp-builtin-memory.cc
 * @brief Resolves synchronization, image access and atomic built-in signatures.
 */

#include "sp-state.h"
#include "sp-sampler-shape.h"
#include <algorithm>
#include <iterator>

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;

/**
 * @brief Selects the part of a memory built-in signature determined by its first parameter.
 */
enum class MemoryFamily {
    BARRIER,
    WORKGROUP_BARRIER,
    SCOPED_BARRIER,
    COUNTER,
    ATOMIC,
    IMAGE_SIZE,
    IMAGE_SAMPLES,
    IMAGE_READ,
    IMAGE_WRITE,
    IMAGE_ATOMIC,
    SPARSE_IMAGE,
    RESIDENCY,
    SUBPASS,
};

/**
 * @brief Declares the operands and result family for one memory built-in.
 */
struct MemoryBuiltin {
    /**
     * @brief Exact shader spelling.
     */
    std::string_view name_;

    /**
     * @brief Operator emitted for a matching signature.
     */
    O op_;

    /**
     * @brief Shape and type rules to apply.
     */
    MemoryFamily family_;

    /**
     * @brief Data operands following the resource, coordinates and optional sample number.
     */
    unsigned values_ = 0;
};

using M = MemoryFamily;

/**
 * @brief Sorted set of standard synchronization, atomic and image operations.
 */
constexpr MemoryBuiltin kMemoryBuiltins[] = {
    {                  "atomicAdd",                   O::EOpAtomicAdd,            M::ATOMIC, 1},
    {                  "atomicAnd",                   O::EOpAtomicAnd,            M::ATOMIC, 1},
    {             "atomicCompSwap",              O::EOpAtomicCompSwap,            M::ATOMIC, 2},
    {              "atomicCounter",               O::EOpAtomicCounter,           M::COUNTER, 0},
    {           "atomicCounterAdd",            O::EOpAtomicCounterAdd,           M::COUNTER, 1},
    {        "atomicCounterAddARB",            O::EOpAtomicCounterAdd,           M::COUNTER, 1},
    {           "atomicCounterAnd",            O::EOpAtomicCounterAnd,           M::COUNTER, 1},
    {        "atomicCounterAndARB",            O::EOpAtomicCounterAnd,           M::COUNTER, 1},
    {      "atomicCounterCompSwap",       O::EOpAtomicCounterCompSwap,           M::COUNTER, 2},
    {   "atomicCounterCompSwapARB",       O::EOpAtomicCounterCompSwap,           M::COUNTER, 2},
    {     "atomicCounterDecrement",      O::EOpAtomicCounterDecrement,           M::COUNTER, 0},
    {      "atomicCounterExchange",       O::EOpAtomicCounterExchange,           M::COUNTER, 1},
    {   "atomicCounterExchangeARB",       O::EOpAtomicCounterExchange,           M::COUNTER, 1},
    {     "atomicCounterIncrement",      O::EOpAtomicCounterIncrement,           M::COUNTER, 0},
    {           "atomicCounterMax",            O::EOpAtomicCounterMax,           M::COUNTER, 1},
    {        "atomicCounterMaxARB",            O::EOpAtomicCounterMax,           M::COUNTER, 1},
    {           "atomicCounterMin",            O::EOpAtomicCounterMin,           M::COUNTER, 1},
    {        "atomicCounterMinARB",            O::EOpAtomicCounterMin,           M::COUNTER, 1},
    {            "atomicCounterOr",             O::EOpAtomicCounterOr,           M::COUNTER, 1},
    {         "atomicCounterOrARB",             O::EOpAtomicCounterOr,           M::COUNTER, 1},
    {      "atomicCounterSubtract",       O::EOpAtomicCounterSubtract,           M::COUNTER, 1},
    {   "atomicCounterSubtractARB",       O::EOpAtomicCounterSubtract,           M::COUNTER, 1},
    {           "atomicCounterXor",            O::EOpAtomicCounterXor,           M::COUNTER, 1},
    {        "atomicCounterXorARB",            O::EOpAtomicCounterXor,           M::COUNTER, 1},
    {             "atomicExchange",              O::EOpAtomicExchange,            M::ATOMIC, 1},
    {                 "atomicLoad",                  O::EOpAtomicLoad,            M::ATOMIC, 0},
    {                  "atomicMax",                   O::EOpAtomicMax,            M::ATOMIC, 1},
    {                  "atomicMin",                   O::EOpAtomicMin,            M::ATOMIC, 1},
    {                   "atomicOr",                    O::EOpAtomicOr,            M::ATOMIC, 1},
    {                "atomicStore",                 O::EOpAtomicStore,            M::ATOMIC, 1},
    {                  "atomicXor",                   O::EOpAtomicXor,            M::ATOMIC, 1},
    {                    "barrier",                     O::EOpBarrier, M::WORKGROUP_BARRIER, 0},
    {             "controlBarrier",                     O::EOpBarrier,    M::SCOPED_BARRIER, 4},
    {         "groupMemoryBarrier",          O::EOpGroupMemoryBarrier, M::WORKGROUP_BARRIER, 0},
    {             "imageAtomicAdd",              O::EOpImageAtomicAdd,      M::IMAGE_ATOMIC, 1},
    {             "imageAtomicAnd",              O::EOpImageAtomicAnd,      M::IMAGE_ATOMIC, 1},
    {        "imageAtomicCompSwap",         O::EOpImageAtomicCompSwap,      M::IMAGE_ATOMIC, 2},
    {        "imageAtomicExchange",         O::EOpImageAtomicExchange,      M::IMAGE_ATOMIC, 1},
    {            "imageAtomicLoad",             O::EOpImageAtomicLoad,      M::IMAGE_ATOMIC, 0},
    {             "imageAtomicMax",              O::EOpImageAtomicMax,      M::IMAGE_ATOMIC, 1},
    {             "imageAtomicMin",              O::EOpImageAtomicMin,      M::IMAGE_ATOMIC, 1},
    {              "imageAtomicOr",               O::EOpImageAtomicOr,      M::IMAGE_ATOMIC, 1},
    {           "imageAtomicStore",            O::EOpImageAtomicStore,      M::IMAGE_ATOMIC, 1},
    {             "imageAtomicXor",              O::EOpImageAtomicXor,      M::IMAGE_ATOMIC, 1},
    {                  "imageLoad",                   O::EOpImageLoad,        M::IMAGE_READ, 0},
    {            "imageLoadLodAMD",                O::EOpImageLoadLod,        M::IMAGE_READ, 0},
    {               "imageSamples",           O::EOpImageQuerySamples,     M::IMAGE_SAMPLES, 0},
    {                  "imageSize",              O::EOpImageQuerySize,        M::IMAGE_SIZE, 0},
    {                 "imageStore",                  O::EOpImageStore,       M::IMAGE_WRITE, 1},
    {           "imageStoreLodAMD",               O::EOpImageStoreLod,       M::IMAGE_WRITE, 1},
    {              "memoryBarrier",               O::EOpMemoryBarrier,           M::BARRIER, 0},
    { "memoryBarrierAtomicCounter",  O::EOpMemoryBarrierAtomicCounter,           M::BARRIER, 0},
    {        "memoryBarrierBuffer",         O::EOpMemoryBarrierBuffer,           M::BARRIER, 0},
    {         "memoryBarrierImage",          O::EOpMemoryBarrierImage,           M::BARRIER, 0},
    {        "memoryBarrierShared",         O::EOpMemoryBarrierShared, M::WORKGROUP_BARRIER, 0},
    {         "sparseImageLoadARB",             O::EOpSparseImageLoad,      M::SPARSE_IMAGE, 1},
    {      "sparseImageLoadLodAMD",          O::EOpSparseImageLoadLod,      M::SPARSE_IMAGE, 1},
    {    "sparseTexelsResidentARB",        O::EOpSparseTexelsResident,         M::RESIDENCY, 0},
    {            "subgroupBarrier",             O::EOpSubgroupBarrier,           M::BARRIER, 0},
    {      "subgroupMemoryBarrier",       O::EOpSubgroupMemoryBarrier,           M::BARRIER, 0},
    {"subgroupMemoryBarrierBuffer", O::EOpSubgroupMemoryBarrierBuffer,           M::BARRIER, 0},
    { "subgroupMemoryBarrierImage",  O::EOpSubgroupMemoryBarrierImage,           M::BARRIER, 0},
    {"subgroupMemoryBarrierShared", O::EOpSubgroupMemoryBarrierShared, M::WORKGROUP_BARRIER, 0},
    {                "subpassLoad",                 O::EOpSubpassLoad,           M::SUBPASS, 0},
};

static_assert([] {
    for (std::size_t i = 1; i < std::size(kMemoryBuiltins); ++i) {
        if (kMemoryBuiltins[i - 1].name_ >= kMemoryBuiltins[i].name_) {
            return false;
        }
    }
    return true;
}());

/**
 * @brief Consumes a matching ordinary scalar or vector operand.
 * @param argument Next operand to check.
 * @param basic Required component type.
 * @param width Required number of components.
 * @return Whether a correctly shaped operand was consumed.
 */
bool Consume(const IrNode*& argument, B basic, unsigned width) noexcept {
    if (argument == nullptr) {
        return false;
    }
    const auto& type = static_cast<const IrTyped&>(*argument).type_;
    if (type.basic_type_ != basic || type.vector_size_ != width || type.array_sizes_ != nullptr ||
        type.matrix_cols_ != 0 || type.vector1_ || type.coopvec_nv_ || type.coopmat_khr_ ||
        type.coopmat_nv_) {
        return false;
    }
    argument = argument->GetSibling();
    return true;
}

/**
 * @brief Verifies a complete list of signed scope, storage and semantics operands.
 * @param argument First remaining operand.
 * @param count Number of scalar int operands required by the signature.
 * @return Whether this suffix has the declared arity and types.
 */
bool MatchScope(const IrNode* argument, unsigned count) noexcept {
    for (unsigned i = 0; i < count; ++i) {
        if (!Consume(argument, B::EbtInt, 1)) {
            return false;
        }
    }
    return argument == nullptr;
}

/**
 * @brief Checks whether an atomic signature requires its explicit memory-semantics parameters.
 * @param op Typed atomic operation.
 * @return Whether the operation has no short, unscoped form.
 */
bool RequiresScope(O op) noexcept {
    return op == O::EOpAtomicLoad || op == O::EOpAtomicStore || op == O::EOpImageAtomicLoad ||
           op == O::EOpImageAtomicStore;
}

/**
 * @brief Matches the typed coordinate prefix of an image data operation.
 * @param image The image's opaque resource descriptor.
 * @param argument First coordinate operand, advanced on a match.
 * @param lod Whether the AMD form also requires an integer mip level.
 * @return Whether coordinates, sample and level match the image type.
 */
bool MatchImageCoordinates(const IrSampler& image, const IrNode*& argument, bool lod) noexcept {
    const auto coordinates =
        SpSpatialWidth(image.dim_) + (image.arrayed_ && image.dim_ != IrSamplerDim::EsdCube);
    return Consume(argument, B::EbtInt, coordinates) &&
           (!image.ms_ || Consume(argument, B::EbtInt, 1)) &&
           (!lod || Consume(argument, B::EbtInt, 1));
}

}

/**
 * @brief Applies a memory built-in signature and materializes converted input operands.
 * @param call Call without a visible user-defined overload.
 * @param argument First argument, or null for a zero-argument call.
 * @param extensions Extensions active at the call.
 * @return Whether the call now carries a memory intrinsic and its result type.
 */
bool ParserState::ResolveMemoryBuiltin(
    IrAggregate&     call,
    const IrNode*    argument,
    ParserExtensions extensions) {
    const auto* entry = std::lower_bound(
        std::begin(kMemoryBuiltins),
        std::end(kMemoryBuiltins),
        std::string_view(call.name_),
        [](const MemoryBuiltin& builtin, std::string_view name) { return builtin.name_ < name; });
    if (entry == std::end(kMemoryBuiltins) || entry->name_ != call.name_) {
        return false;
    }

    using S = IrShaderStage;
    using D = IrSamplerDim;
    IrType result;
    if (argument == nullptr) {
        const bool workgroup =
            stage_ == S::EShLangCompute || stage_ == S::EShLangTask || stage_ == S::EShLangMesh;
        if (entry->family_ != M::BARRIER &&
            (entry->family_ != M::WORKGROUP_BARRIER ||
             (!workgroup && !(entry->op_ == O::EOpBarrier && stage_ == S::EShLangTessControl)))) {
            return false;
        }
    } else if (entry->family_ == M::SCOPED_BARRIER || entry->op_ == O::EOpMemoryBarrier) {
        if (!MatchScope(argument, entry->family_ == M::SCOPED_BARRIER ? 4 : 3)) {
            return false;
        }
    } else if (entry->family_ == M::RESIDENCY) {
        if (essl_ || language_version_ < 450 || !MatchScope(argument, 1)) {
            return false;
        }
        result.basic_type_ = B::EbtBool;
    } else if (entry->family_ == M::SUBPASS) {
        const auto& type   = static_cast<const IrTyped&>(*argument).type_;
        const auto* sample = argument->GetSibling();
        if (stage_ != S::EShLangFragment || type.basic_type_ != B::EbtSampler ||
            type.array_sizes_ != nullptr || type.sampler_.dim_ != D::EsdSubpass ||
            (type.sampler_.ms_ && !Consume(sample, B::EbtInt, 1)) || sample != nullptr) {
            return false;
        }
        result.basic_type_  = type.sampler_.type_;
        result.vector_size_ = type.sampler_.vector_size_;
    } else {
        const auto& first = static_cast<const IrTyped&>(*argument).type_;
        if (first.array_sizes_ != nullptr) {
            return false;
        }
        const auto*  parameter  = argument->GetSibling();
        auto         value_type = B::EbtVoid;
        unsigned     width      = 1;
        const bool   scoped     = entry->family_ == M::ATOMIC || entry->family_ == M::IMAGE_ATOMIC;
        const bool   sparse     = entry->family_ == M::SPARSE_IMAGE;
        std::uint8_t output     = 0;
        if (entry->family_ == M::ATOMIC || entry->family_ == M::COUNTER) {
            const bool counter = entry->family_ == M::COUNTER;
            const auto basic   = first.basic_type_;
            width              = first.vector_size_;
            const bool half_vector =
                (extensions & NV_SHADER_ATOMIC_FP16_VECTOR) != 0 && basic == B::EbtFloat16 &&
                (width == 2 || width == 4) &&
                (entry->op_ == O::EOpAtomicAdd || entry->op_ == O::EOpAtomicMin ||
                 entry->op_ == O::EOpAtomicMax || entry->op_ == O::EOpAtomicExchange);
            if (first.vector1_ || first.matrix_cols_ != 0 || (width != 1 && !half_vector) ||
                (counter ? basic != B::EbtAtomicUint
                         : basic != B::EbtInt && basic != B::EbtUint && basic != B::EbtInt64 &&
                               basic != B::EbtUint64 && basic != B::EbtFloat &&
                               basic != B::EbtDouble && basic != B::EbtFloat16)) {
                return false;
            }
            value_type = counter ? B::EbtUint : basic;
            if (entry->op_ != O::EOpAtomicStore) {
                result.basic_type_  = value_type;
                result.vector_size_ = width;
            }
        } else {
            const auto& image = first.sampler_;
            if (entry->family_ == M::BARRIER || entry->family_ == M::WORKGROUP_BARRIER ||
                first.basic_type_ != B::EbtSampler || !image.image_ ||
                SpSpatialWidth(image.dim_) == 0 || image.struct_return_index_ != 15) {
                return false;
            }
            if (entry->family_ == M::IMAGE_SIZE || entry->family_ == M::IMAGE_SAMPLES) {
                if (parameter != nullptr || (entry->family_ == M::IMAGE_SAMPLES && !image.ms_)) {
                    return false;
                }
                call.op_                = entry->op_;
                call.type_.basic_type_  = B::EbtInt;
                call.type_.vector_size_ = entry->family_ == M::IMAGE_SIZE ? SpSizeWidth(image) : 1;
                return true;
            }
            const auto op  = entry->op_;
            const bool lod = op == O::EOpImageLoadLod || op == O::EOpImageStoreLod ||
                             op == O::EOpSparseImageLoadLod;
            if ((lod && ((extensions & AMD_SHADER_IMAGE_LOAD_STORE_LOD) == 0 ||
                         image.dim_ == D::EsdRect || image.dim_ == D::EsdBuffer || image.ms_)) ||
                (sparse && (essl_ || language_version_ < 450 || image.dim_ == D::Esd1D ||
                            image.dim_ == D::EsdBuffer ||
                            (!lod && (extensions & ARB_SPARSE_TEXTURE2) == 0))) ||
                !MatchImageCoordinates(image, parameter, lod)) {
                return false;
            }

            value_type = image.type_;
            width      = scoped ? 1 : image.vector_size_;
            if (scoped && image.type_ == B::EbtFloat &&
                (extensions & NV_SHADER_ATOMIC_FP16_VECTOR) != 0 &&
                (op == O::EOpImageAtomicAdd || op == O::EOpImageAtomicMin ||
                 op == O::EOpImageAtomicMax || op == O::EOpImageAtomicExchange)) {
                const auto format = first.qualifier_.layout_format_;
                if (format == IrLayoutFormat::ElfRg16f || format == IrLayoutFormat::ElfRgba16f) {
                    value_type = B::EbtFloat16;
                    width      = format == IrLayoutFormat::ElfRg16f ? 2 : 4;
                }
            }
            if (sparse) {
                output             = 2 + image.ms_ + lod;
                result.basic_type_ = B::EbtInt;
            } else if (entry->family_ != M::IMAGE_WRITE && op != O::EOpImageAtomicStore) {
                result.basic_type_  = value_type;
                result.vector_size_ = width;
            }
        }
        const auto* first_value = parameter;
        bool        converts    = false;
        for (unsigned i = 0; i < entry->values_; ++i) {
            if (Consume(parameter, value_type, width)) {
                continue;
            }
            if (parameter == nullptr) {
                return false;
            }
            const auto actual     = static_cast<const IrTyped&>(*parameter).type_.basic_type_;
            const bool promotable = sparse ? CanPromoteNumeric(value_type, actual, extensions)
                                           : CanPromoteNumeric(actual, value_type, extensions);
            if (!promotable || !Consume(parameter, actual, width)) {
                return false;
            }
            converts |= !sparse;
        }
        if (parameter != nullptr || RequiresScope(entry->op_)) {
            if (!scoped || width != 1 ||
                !MatchScope(
                    parameter,
                    entry->op_ == O::EOpAtomicCompSwap || entry->op_ == O::EOpImageAtomicCompSwap
                        ? 5
                        : 3)) {
                return false;
            }
        }
        if (converts) {
            B types[10];  // Image, coordinates, sample, two data operands and five scope operands.
            unsigned count = 0;
            for (auto* operand = argument; operand != nullptr; operand = operand->GetSibling()) {
                types[count++] = operand == first_value || (entry->values_ == 2 &&
                                                            operand == first_value->GetSibling())
                                     ? value_type
                                     : static_cast<const IrTyped&>(*operand).type_.basic_type_;
            }
            ConvertCallArguments(call, types, count, extensions);
        }
        if (output != 0) {
            call.builtin_output_argument_ = output;
        }
    }

    call.op_   = entry->op_;
    call.type_ = result;
    return true;
}

/**
 * @brief Lowers a memory scope or semantics identifier to its compile-time integer value.
 * @param token Source token naming the constant.
 * @param name Identifier spelling from the source view.
 * @return Arena-owned integer constant, or null if the spelling is absent in this profile.
 */
IrConstantUnion* ParserState::ResolveMemoryConstant(
    const ParserToken& token,
    std::string_view   name) {
    if (language_version_ < (essl_ ? 310 : 420)) {
        return nullptr;
    }

    constexpr std::pair<std::string_view, unsigned> values[] = {
        {            "gl_ScopeDevice",      1},
        {        "gl_ScopeInvocation",      4},
        {       "gl_ScopeQueueFamily",      5},
        {     "gl_ScopeShaderCallEXT",      6},
        {          "gl_ScopeSubgroup",      3},
        {         "gl_ScopeWorkgroup",      2},
        {       "gl_SemanticsAcquire",    0x2},
        {"gl_SemanticsAcquireRelease",    0x8},
        { "gl_SemanticsMakeAvailable", 0x2000},
        {   "gl_SemanticsMakeVisible", 0x4000},
        {       "gl_SemanticsRelaxed",    0x0},
        {       "gl_SemanticsRelease",    0x4},
        {      "gl_SemanticsVolatile", 0x8000},
        { "gl_StorageSemanticsBuffer",   0x40},
        {  "gl_StorageSemanticsImage",  0x800},
        {   "gl_StorageSemanticsNone",    0x0},
        { "gl_StorageSemanticsOutput", 0x1000},
        { "gl_StorageSemanticsShared",  0x100},
    };
    const auto* entry = std::lower_bound(
        std::begin(values),
        std::end(values),
        name,
        [](const auto& value, std::string_view spelling) { return value.first < spelling; });
    return entry != std::end(values) && entry->first == name ? IndexConstant(token, entry->second)
                                                             : nullptr;
}

}
