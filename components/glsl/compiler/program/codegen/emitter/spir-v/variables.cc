/**
 * @file variables.cc
 * @brief Lowers Vulkan interfaces, descriptor blocks and function storage.
 */

#include "variables.h"
#include "mesh.h"
#include "../../../../ast/ir-block-layout.h"
#include "../../literals.h"

#include <algorithm>

namespace XOS::Glsl::Detail {

/**
 * @brief Declares storage in the section required by its lifetime.
 * @param module Translation state.
 * @param symbol Bound symbol.
 * @param type Pointee type ID.
 * @param storage Storage class.
 * @return Variable pointer ID.
 */
Word Variable(Module& module, const IrSymbol& symbol, Word type, Word storage) {
    /*
     * Local pointers must precede executable instructions even for nested declarations.
     */
    const Word pointer = Declare(module, kOpTypePointer, {storage, type});
    const Word id      = module.next_++;
    auto&      section = storage == kStorageFunction ? module.locals_ : module.globals_;
    Emit(section, kOpVariable, {pointer, id, storage});
    module.variables_[symbol.id_] = {id, storage};
    if (storage == kStorageInput || storage == kStorageOutput ||
        (module.version_ >= kSpirv14 && storage != kStorageFunction)) {
        module.interfaces_.push_back(id);
    }
    return id;
}

/**
 * @brief Maps parser identities to the shared KHR and NV ray interface.
 * @param semantic Built-in selected by stage-aware name resolution.
 * @return SPIR-V built-in number, or zero for other inputs.
 */
static Word RayInput(GLSL::IrBuiltInVariable semantic) noexcept {
    using V = GLSL::IrBuiltInVariable;
    switch (semantic) {
    case V::EbvLaunchId:            return kBuiltInLaunchIdKHR;
    case V::EbvLaunchSize:          return kBuiltInLaunchSizeKHR;
    case V::EbvWorldRayOrigin:      return kBuiltInWorldRayOriginKHR;
    case V::EbvWorldRayDirection:   return kBuiltInWorldRayDirectionKHR;
    case V::EbvObjectRayDirection:  return kBuiltInObjectRayDirectionKHR;
    case V::EbvObjectRayOrigin:     return kBuiltInObjectRayOriginKHR;
    case V::EbvInstanceId:          return kBuiltInInstanceId;
    case V::EbvPrimitiveId:         return kBuiltInPrimitiveId;
    case V::EbvInstanceCustomIndex: return kBuiltInInstanceCustomIndexKHR;
    case V::EbvRayTmin:             return kBuiltInRayTminKHR;
    case V::EbvRayTmax:             return kBuiltInRayTmaxKHR;
    case V::EbvHitKind:             return kBuiltInHitKindKHR;
    case V::EbvObjectToWorld:       return kBuiltInObjectToWorldKHR;
    case V::EbvWorldToObject:       return kBuiltInWorldToObjectKHR;
    case V::EbvObjectToWorld3x4:    return kBuiltInObjectToWorldKHR;
    case V::EbvWorldToObject3x4:    return kBuiltInWorldToObjectKHR;
    case V::EbvIncomingRayFlags:    return kBuiltInIncomingRayFlagsKHR;
    case V::EbvPositionFetch:       return kBuiltInHitTriangleVertexPositionsKHR;
    case V::EbvCullMask:            return kBuiltInCullMaskKHR;
    case V::EbvCurrentRayTimeNV:    return kBuiltInCurrentRayTimeNV;
    case V::EbvGeometryIndex:       return kBuiltInRayGeometryIndexKHR;
    default:                        return 0;
    }
}

/**
 * @brief Returns whether a source matrix reads the transposed ray transform.
 * @param type Input type from the parser.
 * @return True only for alternate three-column transform spellings.
 */
bool TransposedInput(const IrType& type) noexcept {
    using V             = GLSL::IrBuiltInVariable;
    const auto semantic = type.qualifier_.built_in_;
    return type.matrix_cols_ == 3 &&
           (semantic == V::EbvObjectToWorld3x4 || semantic == V::EbvWorldToObject3x4);
}

/**
 * @brief Interns each ray input once, including the shared HitT and RayTmax value.
 * @param module Translation state.
 * @param symbol Bound stage input.
 * @param builtin Canonical SPIR-V built-in.
 * @return Address of the physical input.
 */
static Address RayAddress(Module& module, const IrSymbol& symbol, Word builtin) {
    for (const auto& [key, pointer] : module.ray_inputs_) {
        if (key == builtin) {
            module.variables_[symbol.id_] = {pointer, kStorageInput};
            return {pointer, kStorageInput};
        }
    }
    if (builtin == kBuiltInCurrentRayTimeNV) {
        module.ray_motion_ = true;
    } else if (symbol.name_.ends_with(Text::kNvSuffix)) {
        module.ray_nv_ = true;
    }
    module.ray_cull_ |= builtin == kBuiltInCullMaskKHR;
    module.ray_position_ |= builtin == kBuiltInHitTriangleVertexPositionsKHR;
    IrType physical = symbol.type_;
    if (TransposedInput(physical)) {
        std::swap(physical.matrix_cols_, physical.matrix_rows_);
    }
    const Word pointer = Variable(module, symbol, TypeId(module, physical, symbol), kStorageInput);
    Emit(module.annotations_, kOpDecorate, {pointer, kDecorationBuiltIn, builtin});
    if (physical.qualifier_.volatil_) {
        Emit(module.annotations_, kOpDecorate, {pointer, kDecorationVolatile});
    }
    module.ray_inputs_.emplace_back(builtin, pointer);
    return {pointer, kStorageInput};
}

/**
 * @brief Looks up a variable or materializes a referenced built-in.
 * @param module Translation state.
 * @param symbol Resolved symbol.
 * @return Pointer and storage class.
 * @throws Codegen::Diagnostic For unsupported or unbound symbols.
 */
Address Lookup(Module& module, const IrSymbol& symbol) {
    if (auto it = module.variables_.find(symbol.id_); it != module.variables_.end()) {
        return {it->second.first, it->second.second};
    }

    /*
     * The parser creates implicit built-ins only when an expression refers to them.
     */
    if (symbol.mangled_name_ == IrSymbol::kCopyTemporary) {
        return {
            Variable(module, symbol, TypeId(module, symbol.type_, symbol), kStorageFunction),
            kStorageFunction};
    }
    if (symbol.name_ == Text::kGlFragColor &&
        module.program_.GetStage() == Stage::EShLangFragment &&
        symbol.type_.qualifier_.storage_ == Storage::EvqFragColor) {
        /*
         * The legacy single-color interface maps to the first color attachment.
         */
        const auto id =
            Variable(module, symbol, TypeId(module, symbol.type_, symbol), kStorageOutput);
        Emit(module.annotations_, kOpDecorate, {id, kDecorationLocation, 0});
        return {id, kStorageOutput};
    }
    if (module.program_.GetStage() == Stage::EShLangMesh && IsMeshBlock(symbol.name_)) {
        return {MeshBlock(module, symbol), kStorageOutput};
    }
    if (symbol.name_ == Text::kGlIn || symbol.name_ == Text::kGlOut ||
        symbol.name_ == Text::kGlMeshVerticesEXT) {
        /*
         * The first member is Position. Omit inactive extension fields so the
         * block needs no extra capabilities for clip distances or point size.
         */
        const auto* shape = symbol.type_.array_sizes_;
        if (!shape || shape->sizes_.empty() || !shape->sizes_[0].size_) {
            Reject(symbol, Message::kPerVertexSize);
        }
        const Word block = module.next_++;
        Emit(
            module.definitions_,
            kOpTypeStruct,
            {block, Numeric(module, Basic::EbtFloat, 4, symbol)});
        Emit(module.annotations_, kOpDecorate, {block, kDecorationBlock});
        Emit(
            module.annotations_,
            kOpMemberDecorate,
            {block, 0, kDecorationBuiltIn, kBuiltInPosition});
        const Word count   = Literal(module, Basic::EbtUint, shape->sizes_[0].size_, symbol);
        const Word array   = Declare(module, kOpTypeArray, {block, count});
        const Word storage = symbol.name_ == Text::kGlIn ? kStorageInput : kStorageOutput;
        return {Variable(module, symbol, array, storage), storage};
    }
    const auto stage = module.program_.GetStage();
    if (stage >= Stage::EShLangRayGen && stage <= Stage::EShLangCallable) {
        if (const Word builtin = RayInput(symbol.type_.qualifier_.built_in_)) {
            return RayAddress(module, symbol, builtin);
        }
    }
    static constexpr std::pair<std::string_view, Word> kBuiltins[] = {
        {                  Text::kGlDrawIDARB,                   kBuiltInDrawIndex},
        {                     Text::kGlDrawID,                   kBuiltInDrawIndex},
        {                  Text::kGlViewIndex,                   kBuiltInViewIndex},
        {         Text::kGlPrimitiveIndicesNV,          kBuiltInPrimitiveIndicesNV},
        {           Text::kGlPrimitiveCountNV,            kBuiltInPrimitiveCountNV},
        {                Text::kGlPrimitiveID,                 kBuiltInPrimitiveId},
        {              Text::kGlPrimitiveIDIn,                 kBuiltInPrimitiveId},
        {                   Text::kGlSampleID,                    kBuiltInSampleId},
        {             Text::kGlSamplePosition,              kBuiltInSamplePosition},
        {                 Text::kGlSampleMask,                  kBuiltInSampleMask},
        {               Text::kGlSampleMaskIn,                  kBuiltInSampleMask},
        {           Text::kGlHelperInvocation,            kBuiltInHelperInvocation},
        {               Text::kGlSubgroupSize,                kBuiltInSubgroupSize},
        {       Text::kGlSubgroupInvocationID,   kBuiltInSubgroupLocalInvocationId},

        {   Text::kGlPrimitivePointIndicesEXT,    kBuiltInPrimitivePointIndicesEXT},
        {    Text::kGlPrimitiveLineIndicesEXT,     kBuiltInPrimitiveLineIndicesEXT},
        {Text::kGlPrimitiveTriangleIndicesEXT, kBuiltInPrimitiveTriangleIndicesEXT},
        {                Text::kGlLaunchIDEXT,                 kBuiltInLaunchIdKHR},
        {              Text::kGlLaunchSizeEXT,               kBuiltInLaunchSizeKHR},
        {          Text::kGlWorldRayOriginEXT,           kBuiltInWorldRayOriginKHR},
        {       Text::kGlWorldRayDirectionEXT,        kBuiltInWorldRayDirectionKHR},
        {                 Text::kGlRayTminEXT,                  kBuiltInRayTminKHR},
        {                 Text::kGlRayTmaxEXT,                  kBuiltInRayTmaxKHR},
        {                    Text::kGlHitTEXT,                  kBuiltInRayTmaxKHR},
        {                 Text::kGlHitKindEXT,                  kBuiltInHitKindKHR},
        {                  Text::kGlTessCoord,                   kBuiltInTessCoord},
        {               Text::kGlInvocationID,                kBuiltInInvocationId},
        {             Text::kGlTessLevelOuter,              kBuiltInTessLevelOuter},
        {             Text::kGlTessLevelInner,              kBuiltInTessLevelInner},
        {                   Text::kGlPosition,                    kBuiltInPosition},
        {                  Text::kGlPointSize,                   kBuiltInPointSize},
        {                Text::kGlVertexIndex,                 kBuiltInVertexIndex},
        {              Text::kGlInstanceIndex,               kBuiltInInstanceIndex},
        {                  Text::kGlFragCoord,                   kBuiltInFragCoord},
        {                Text::kGlFrontFacing,                 kBuiltInFrontFacing},
        {                 Text::kGlPointCoord,                  kBuiltInPointCoord},
        {                  Text::kGlFragDepth,                   kBuiltInFragDepth},
        {         Text::kGlGlobalInvocationID,          kBuiltInGlobalInvocationId},
        {          Text::kGlLocalInvocationID,           kBuiltInLocalInvocationId},
        {                Text::kGlWorkGroupID,                 kBuiltInWorkgroupId},
        {              Text::kGlNumWorkGroups,               kBuiltInNumWorkgroups},
        {       Text::kGlLocalInvocationIndex,        kBuiltInLocalInvocationIndex}
    };
    for (const auto& [name, builtin] : kBuiltins) {
        if (symbol.name_ == name) {
            /*
             * Position, point size and depth flow out of the entry point.
             */
            const bool output = symbol.type_.qualifier_.storage_ == Storage::EvqVaryingOut ||
                                builtin == kBuiltInPosition || builtin == kBuiltInPointSize ||
                                builtin == kBuiltInFragDepth;
            const bool level =
                builtin == kBuiltInTessLevelOuter || builtin == kBuiltInTessLevelInner;
            const Word storage =
                output || (level && module.program_.GetStage() == Stage::EShLangTessControl)
                    ? kStorageOutput
                    : kStorageInput;
            Word value = 0;
            if (builtin == kBuiltInSampleMask && symbol.type_.array_sizes_ &&
                symbol.type_.array_sizes_->sizes_.size() == 1 &&
                !symbol.type_.array_sizes_->sizes_[0].size_) {
                /*
                 * The implicit sample mask holds one word for the default sample limit.
                 */
                value = Declare(
                    module,
                    kOpTypeArray,
                    {Numeric(module, Basic::EbtInt, 1, symbol),
                     Literal(module, Basic::EbtUint, 1, symbol)});
            } else {
                value = TypeId(module, symbol.type_, symbol);
            }
            const Word id = Variable(module, symbol, value, storage);
            Emit(module.annotations_, kOpDecorate, {id, kDecorationBuiltIn, builtin});
            if (builtin == kBuiltInDrawIndex || builtin == kBuiltInViewIndex) {
                if (stage != Stage::EShLangMesh && stage != Stage::EShLangTask) {
                    Reject(symbol, Message::kInterfaceQualifier);
                }
                module.draw_index_ |= builtin == kBuiltInDrawIndex;
                module.view_index_ |= builtin == kBuiltInViewIndex;
            }
            if (builtin == kBuiltInSampleId || builtin == kBuiltInSamplePosition) {
                module.capabilities_ |= 1ull << kCapabilitySampleRateShading;
            }
            if (builtin == kBuiltInSubgroupSize || builtin == kBuiltInSubgroupLocalInvocationId) {
                if (module.version_ < kSpirv13) {
                    Reject(symbol, Message::kSubgroupVersion);
                }
                module.capabilities_ |= 1ull << kCapabilityGroupNonUniform;
            }
            if (stage == Stage::EShLangFragment && builtin == kBuiltInPrimitiveId) {
                module.capabilities_ |= 1ull << kCapabilityGeometry;
            }
            if (stage == Stage::EShLangFragment &&
                (builtin == kBuiltInSampleId || builtin == kBuiltInPrimitiveId)) {
                Emit(module.annotations_, kOpDecorate, {id, kDecorationFlat});
            }
            if (level) {
                Emit(module.annotations_, kOpDecorate, {id, kDecorationPatch});
            }
            if (builtin == kBuiltInFragDepth) {
                Emit(module.modes_, kOpExecutionMode, {module.main_, kModeDepthReplacing});
            }
            return {id, storage};
        }
    }
    Reject(symbol, Message::kUnboundVariable + symbol.name_ + Text::kQuote);
}

/**
 * @brief Builds decorated structure members without mutating shared AST field types.
 * @param module Current translation.
 * @param symbol Root block supplying packing, storage and diagnostics.
 * @param type Block or nested structure without outer array dimensions.
 * @param orientation Inherited matrix order.
 * @param remaining Bounded layout traversal budget.
 * @return Physical structure type ID, distinct from any plain value type.
 */
static Word PhysicalStruct(
    Module&         module,
    const IrSymbol& symbol,
    const IrType&   type,
    IrLayoutMatrix  orientation,
    unsigned&       remaining) {
    using Layout        = GLSL::IrBlockLayout;
    const auto& root    = symbol.type_.qualifier_;
    const auto  packing = root.layout_packing_;
    const bool  outer   = type.basic_type_ == Basic::EbtBlock;
    const bool  buffer  = root.storage_ == Storage::EvqBuffer;
    const Word  id      = module.next_++;
    Words       members{module.arena_};
    members.reserve(type.structure_->size());
    std::uint64_t offset = 0;
    std::uint64_t extent = 0;
    for (const auto& field : *type.structure_) {
        const Word index = Word(members.size());
        if (!field.type_ || field.type_->basic_type_ == Basic::EbtBool ||
            field.type_->qualifier_.coherent_ || field.type_->qualifier_.volatil_) {
            Reject(symbol, Message::kBlockOffset);
        }
        const auto& member = *field.type_;
        const auto& layout = member.qualifier_;
        const auto  order =
            layout.layout_matrix_ == IrLayoutMatrix::ElmNone ? orientation : layout.layout_matrix_;
        /*
         * Top-level offsets include explicit layout qualifiers. Shared nested
         * types instead inherit each enclosing block's packing independently.
         */
        const auto size = Layout::Measure(member, packing, order, remaining);
        if (!size.alignment_ || (outer && layout.layout_offset_ < 0)) {
            Reject(symbol, Message::kBlockOffset);
        }
        offset =
            outer ? std::uint64_t(layout.layout_offset_) : Layout::Align(offset, size.alignment_);
        /*
         * Declaration order can differ from byte order. Only an out-of-order
         * field needs a scan of earlier, already resolved byte intervals.
         */
        if (outer && offset < extent) {
            for (Word prior = 0; prior < index; ++prior) {
                const auto& other = *(*type.structure_)[prior].type_;
                const auto  begin = std::uint64_t(other.qualifier_.layout_offset_);
                const auto  span  = Layout::Measure(other, packing, orientation, remaining);
                if (!span.alignment_ ||
                    (offset < begin + span.bytes_ && begin < offset + size.bytes_)) {
                    Reject(symbol, Message::kBlockOffset);
                }
            }
        }
        extent = std::max(extent, offset + size.bytes_);
        Emit(module.annotations_, kOpMemberDecorate, {id, index, kDecorationOffset, Word(offset)});
        offset += size.bytes_;
        if (BitWidth(member.basic_type_) == 8) {
            const Word cap = buffer                       ? kCapabilityStorageBuffer8
                             : root.layout_push_constant_ ? kCapabilityPushConstant8
                                                          : kCapabilityUniformBuffer8;
            module.storage8_ |= 1u << (cap - kCapabilityStorageBuffer8);
        }
        if (BitWidth(member.basic_type_) == 16) {
            const Word cap = buffer                       ? kCapabilityStorageBuffer16
                             : root.layout_push_constant_ ? kCapabilityPushConstant16
                                                          : kCapabilityUniformBuffer16;
            module.storage16_ |= 1u << (cap - kCapabilityStorageBuffer16);
        }
        auto element         = member;
        element.array_sizes_ = nullptr;
        const auto base =
            member.array_sizes_ ? Layout::Measure(element, packing, order, remaining) : size;
        if (!base.alignment_) {
            Reject(symbol, Message::kBlockOffset);
        }
        if (element.matrix_cols_) {
            const bool row   = order == IrLayoutMatrix::ElmRowMajor;
            const Word major = row ? element.matrix_rows_ : element.matrix_cols_;
            Emit(
                module.annotations_,
                kOpMemberDecorate,
                {id, index, row ? kDecorationRowMajor : kDecorationColMajor});
            Emit(
                module.annotations_,
                kOpMemberDecorate,
                {id, index, kDecorationMatrixStride, Word(base.bytes_ / major)});
        }
        Word child = element.structure_ ? PhysicalStruct(module, symbol, element, order, remaining)
                                        : TypeId(module, element, symbol);
        if (member.array_sizes_) {
            const auto& dims   = member.array_sizes_->sizes_;
            Word        stride = Word(Layout::Align(base.bytes_, size.alignment_));
            for (auto dim = dims.rbegin(); dim != dims.rend(); ++dim) {
                const Word array = module.next_++;
                if (dim->size_) {
                    const Word count = Literal(module, Basic::EbtUint, dim->size_, symbol);
                    Emit(module.definitions_, kOpTypeArray, {array, child, count});
                } else {
                    if (!outer || !buffer || index + 1 != type.structure_->size() ||
                        &*dim != &dims.front()) {
                        Reject(symbol, Message::kTrailingArray);
                    }
                    Emit(module.definitions_, kOpTypeRuntimeArray, {array, child});
                }
                Emit(module.annotations_, kOpDecorate, {array, kDecorationArrayStride, stride});
                stride *= dim->size_;
                child = array;
            }
        }
        members.push_back(child);
    }
    Append(module.definitions_, kOpTypeStruct, {id}, members);
    return id;
}

/**
 * @brief Builds a named uniform, push constant or storage block.
 * @param module Translation state.
 * @param symbol Block instance.
 * @return Unique decorated structure ID.
 * @throws Codegen::Diagnostic For unresolved or unsupported layouts.
 */
static Word Block(Module& module, const IrSymbol& symbol) {
    /*
     * Use a distinct structure for each block because offsets belong to the type.
     */
    const auto& type      = symbol.type_;
    const auto& qualifier = type.qualifier_;
    const bool  buffer    = qualifier.storage_ == Storage::EvqBuffer;
    if (!type.structure_ || type.array_sizes_ ||
        (!buffer && qualifier.storage_ != Storage::EvqUniform) ||
        qualifier.layout_packing_ == IrLayoutPacking::ElpScalar) {
        Reject(symbol, Message::kBufferLayout);
    }
    unsigned   remaining = 65536;
    const Word id = PhysicalStruct(module, symbol, type, qualifier.layout_matrix_, remaining);
    Emit(
        module.annotations_,
        kOpDecorate,
        {id, buffer && module.version_ < kSpirv13 ? kDecorationBufferBlock : kDecorationBlock});
    return id;
}

/**
 * @brief Detects capture contracts that require transform feedback decorations.
 * @param qualifier Variable or field layout before emission.
 * @return True when a capture buffer, stride or offset was specified.
 */
static bool TransformFeedback(const IrQualifier& qualifier) noexcept {
    constexpr IrQualifier none{};
    return qualifier.layout_xfb_buffer_ != none.layout_xfb_buffer_ ||
           qualifier.layout_xfb_stride_ != none.layout_xfb_stride_ ||
           qualifier.layout_xfb_offset_ != none.layout_xfb_offset_;
}

/**
 * @brief Records tightly packed 32-bit captures without applying buffer block padding.
 * @param module Translation state.
 * @param symbol Output declaration.
 * @param id Output pointer ID.
 * @param block Structure ID for interface blocks, zero for simple variables.
 */
static void Capture(Module& module, const IrSymbol& symbol, Word id, Word block) {
    const auto&           type = symbol.type_;
    const auto&           q    = type.qualifier_;
    constexpr IrQualifier none{};
    const auto            stage = module.program_.GetStage();
    const Word buffer = q.layout_xfb_buffer_ == none.layout_xfb_buffer_ ? 0 : q.layout_xfb_buffer_;
    if ((stage != Stage::EShLangVertex && stage != Stage::EShLangGeometry &&
         stage != Stage::EShLangTessEvaluation) ||
        buffer >= 4 || (block && type.array_sizes_) ||
        q.layout_xfb_offset_ == none.layout_xfb_offset_) {
        Reject(symbol, Message::kTransformFeedback);
    }
    Word       offset = q.layout_xfb_offset_;
    const auto record = [&](const IrType& field) {
        // Bound the packed size before multiplying array extents.
        constexpr Word limit = 0x4000;
        if ((field.basic_type_ != Basic::EbtFloat && field.basic_type_ != Basic::EbtInt &&
             field.basic_type_ != Basic::EbtUint) ||
            offset % 4 || offset >= limit) {
            Reject(symbol, Message::kTransformFeedback);
        }
        Word bytes =
            4 * (field.matrix_cols_ ? field.matrix_cols_ * field.matrix_rows_ : field.vector_size_);
        if (field.array_sizes_) {
            for (const auto& dim : field.array_sizes_->sizes_) {
                if (!dim.size_ || bytes > limit / dim.size_) {
                    Reject(symbol, Message::kTransformFeedback);
                }
                bytes *= dim.size_;
            }
        }
        if (!bytes || bytes > limit - offset) {
            Reject(symbol, Message::kTransformFeedback);
        }
        for (const auto& range : module.feedback_) {
            if (buffer == range.buffer_ && offset < range.end_ && range.begin_ < offset + bytes) {
                Reject(symbol, Message::kTransformFeedback);
            }
        }
        module.feedback_.push_back({id, buffer, offset, offset + bytes, q.layout_xfb_stride_});
        offset += bytes;
    };
    if (!block) {
        Emit(module.annotations_, kOpDecorate, {id, kDecorationOffset, offset});
        record(type);
        return;
    }
    Word member = 0;
    for (const auto& field : *type.structure_) {
        const auto& fq = field.type_->qualifier_;
        if (fq.layout_xfb_buffer_ != none.layout_xfb_buffer_ ||
            fq.layout_xfb_stride_ != none.layout_xfb_stride_) {
            Reject(symbol, Message::kTransformFeedback);
        }
        if (fq.layout_xfb_offset_ != none.layout_xfb_offset_) {
            offset = fq.layout_xfb_offset_;
        }
        Emit(module.annotations_, kOpMemberDecorate, {block, member++, kDecorationOffset, offset});
        record(*field.type_);
    }
}

/**
 * @brief Finishes transform feedback strides after resolving all output variables.
 * @param module Translation state with assigned entry point ID.
 */
void FinishFeedback(Module& module) {
    Word extent[4]{};
    Word stride[4]{};
    for (const auto& range : module.feedback_) {
        auto& size            = stride[range.buffer_];
        extent[range.buffer_] = std::max(extent[range.buffer_], range.end_);
        if (range.stride_ != IrQualifier{}.layout_xfb_stride_) {
            if (!range.stride_ || range.stride_ % 4 || (size && range.stride_ != size)) {
                Reject(*module.program_.GetRoot(), Message::kTransformFeedback);
            }
            size = range.stride_;
        }
    }
    module.capabilities_ |= std::uint64_t{1} << kCapabilityTransformFeedback;
    Emit(module.modes_, kOpExecutionMode, {module.main_, kModeXfb});
    Word previous = 0;
    for (const auto& range : module.feedback_) {
        if (range.variable_ == previous) {
            continue;
        }
        previous           = range.variable_;
        const Word size    = stride[range.buffer_];
        const Word minimum = extent[range.buffer_];
        if (size && size < minimum) {
            Reject(*module.program_.GetRoot(), Message::kTransformFeedback);
        }
        Emit(module.annotations_, kOpDecorate, {previous, kDecorationXfbBuffer, range.buffer_});
        Emit(
            module.annotations_,
            kOpDecorate,
            {previous, kDecorationXfbStride, size ? size : minimum});
    }
}

/**
 * @brief Declares a user-defined interstage block with block or field locations.
 * @param module Current translation.
 * @param symbol Block instance and resolved member types.
 */
static void StageBlock(Module& module, const IrSymbol& symbol) {
    const auto& type = symbol.type_;
    const auto& q    = type.qualifier_;
    if (!type.structure_ || type.structure_->empty() || q.layout_passthrough_ ||
        (q.per_view_nv_ ||
         (q.per_primitive_nv_ && module.program_.GetStage() != Stage::EShLangMesh)) ||
        q.layout_component_ != IrQualifier{}.layout_component_ ||
        q.layout_index_ != IrQualifier{}.layout_index_) {
        Reject(symbol, Message::kInterfaceQualifier);
    }
    const Word block  = module.next_++;
    const bool fields = q.layout_location_ == IrQualifier{}.layout_location_;
    Words      types{module.arena_};
    types.reserve(type.structure_->size());
    for (const auto& field : *type.structure_) {
        const Word member = Word(types.size());
        if (!field.type_ || field.type_->basic_type_ == Basic::EbtBool) {
            Reject(symbol, Message::kFieldType);
        }
        const auto& fq = field.type_->qualifier_;
        if (TransformFeedback(fq) && !TransformFeedback(q)) {
            Reject(symbol, Message::kTransformFeedback);
        }
        if (fq.built_in_ != GLSL::IrBuiltInVariable::EbvNone || fq.patch_ || fq.sample_ ||
            fq.per_view_nv_ ||
            (fq.per_primitive_nv_ && module.program_.GetStage() != Stage::EShLangMesh) ||
            fq.layout_index_ != IrQualifier{}.layout_index_) {
            Reject(symbol, Message::kInterfaceQualifier);
        }
        if (BitWidth(field.type_->basic_type_) == 16) {
            module.storage16_ |= 1u << (kCapabilityInputOutput16 - kCapabilityStorageBuffer16);
        }
        if (fields) {
            if (fq.layout_location_ == IrQualifier{}.layout_location_) {
                Reject(symbol, Message::kStageVariable);
            }
            Emit(
                module.annotations_,
                kOpMemberDecorate,
                {block, member, kDecorationLocation, fq.layout_location_});
        }
        if (fq.layout_component_ != IrQualifier{}.layout_component_) {
            Emit(
                module.annotations_,
                kOpMemberDecorate,
                {block, member, kDecorationComponent, fq.layout_component_});
        }
        const auto decorate = [&](bool active, Word mode) {
            if (active) {
                Emit(module.annotations_, kOpMemberDecorate, {block, member, mode});
            }
        };
        decorate(q.per_primitive_nv_ || fq.per_primitive_nv_, kDecorationPerPrimitiveEXT);
        decorate(q.flat_ || fq.flat_, kDecorationFlat);
        decorate(q.centroid_ || fq.centroid_, kDecorationCentroid);
        decorate(q.nopersp_ || fq.nopersp_, kDecorationNoPerspective);
        decorate(q.invariant_ || fq.invariant_, kDecorationInvariant);
        types.push_back(TypeId(module, *field.type_, symbol));
    }
    Append(module.definitions_, kOpTypeStruct, {block}, types);
    Emit(module.annotations_, kOpDecorate, {block, kDecorationBlock});
    Word value = block;
    if (type.array_sizes_) {
        const auto& sizes = type.array_sizes_->sizes_;
        for (auto dim = sizes.rbegin(); dim != sizes.rend(); ++dim) {
            if (!dim->size_ || (dim->node_ && dim->node_->type_.qualifier_.spec_constant_)) {
                Reject(symbol, Message::kArraySize);
            }
            value = Declare(
                module, kOpTypeArray, {value, Literal(module, Basic::EbtUint, dim->size_, symbol)});
        }
    }
    const Word id = Variable(
        module,
        symbol,
        value,
        q.storage_ == Storage::EvqVaryingIn ? kStorageInput : kStorageOutput);
    if (TransformFeedback(q)) {
        Capture(module, symbol, id, block);
    }
    if (!fields) {
        Emit(module.annotations_, kOpDecorate, {id, kDecorationLocation, q.layout_location_});
    }
}

/**
 * @brief Registers one global before lowering function bodies.
 * @param module Translation state.
 * @param declaration Global or block declaration.
 * @throws Codegen::Diagnostic For missing locations, bindings or unsupported storage.
 */
void Global(Module& module, const Declaration& declaration) {
    /*
     * Named block instances and ordinary globals both carry resolver IDs.
     */
    const auto* symbol = declaration.GetSymbol();
    if (!symbol) {
        Reject(*declaration.GetNode(), Message::kBlockInstance);
    }
    const auto& type = symbol->type_;
    const auto& q    = type.qualifier_;
    if (TransformFeedback(q) && q.storage_ != Storage::EvqVaryingOut) {
        Reject(*symbol, Message::kTransformFeedback);
    }
    if (module.program_.GetStage() == Stage::EShLangMesh &&
        (IsMeshBlock(symbol->name_) || symbol->name_ == Text::kGlPrimitiveIndicesNV ||
         symbol->name_ == Text::kGlPrimitivePointIndicesEXT ||
         symbol->name_ == Text::kGlPrimitiveLineIndicesEXT ||
         symbol->name_ == Text::kGlPrimitiveTriangleIndicesEXT)) {
        Lookup(module, *symbol);
        return;
    }
    if (q.spec_constant_) {
        Specialization(module, *symbol);
        return;
    }
    if (symbol->name_.starts_with(Text::kGlPrefix) || q.coherent_ || q.volatil_ || q.sample_ ||
        q.patch_) {
        Reject(*symbol, Message::kInterfaceQualifier);
    }
    if (type.basic_type_ == Basic::EbtBlock &&
        (q.storage_ == Storage::EvqVaryingIn || q.storage_ == Storage::EvqVaryingOut)) {
        StageBlock(module, *symbol);
        return;
    }
    /*
     * Ray payloads use logical member types, including block declarations.
     * Descriptor packing and offsets apply only to shader record buffers.
     */
    Word rayStorage = 0;
    switch (q.storage_) {
    case Storage::EvqPayload:        rayStorage = kStorageRayPayloadKHR; break;
    case Storage::EvqPayloadIn:      rayStorage = kStorageIncomingRayPayloadKHR; break;
    case Storage::EvqHitAttr:        rayStorage = kStorageHitAttributeKHR; break;
    case Storage::EvqCallableData:   rayStorage = kStorageCallableDataKHR; break;
    case Storage::EvqCallableDataIn: rayStorage = kStorageIncomingCallableDataKHR; break;
    default:                         break;
    }
    if (rayStorage) {
        Word logical = 0;
        if (type.basic_type_ == Basic::EbtBlock) {
            if (!type.structure_ || type.array_sizes_) {
                Reject(*symbol, Message::kFieldType);
            }
            Words fields{module.arena_};
            for (const auto& member : *type.structure_) {
                if (!member.type_) {
                    Reject(*symbol, Message::kFieldType);
                }
                fields.push_back(TypeId(module, *member.type_, *symbol));
            }
            logical = module.next_++;
            Append(module.definitions_, kOpTypeStruct, {logical}, fields);
            Emit(module.annotations_, kOpDecorate, {logical, kDecorationBlock});
        } else {
            logical = TypeId(module, type, *symbol);
        }
        Variable(module, *symbol, logical, rayStorage);
        return;
    }
    if (type.basic_type_ == Basic::EbtBlock || type.basic_type_ == Basic::EbtSampler ||
        type.basic_type_ == Basic::EbtAccStruct) {
        /*
         * SPIR-V 1.0 uses Uniform with BufferBlock for storage buffers.
         */
        const bool opaque  = type.basic_type_ != Basic::EbtBlock;
        const Word storage = q.layout_shader_record_   ? kStorageShaderRecordBufferKHR
                             : opaque                  ? kStorageUniformConstant
                             : q.layout_push_constant_ ? kStoragePushConstant
                             : q.storage_ == Storage::EvqBuffer && module.version_ >= kSpirv13
                                 ? kStorageStorageBuffer
                                 : kStorageUniform;
        const Word id      = Variable(
            module,
            *symbol,
            opaque ? TypeId(module, type, *symbol) : Block(module, *symbol),
            storage);
        if (storage != kStoragePushConstant && storage != kStorageShaderRecordBufferKHR) {
            if (q.layout_binding_ == IrQualifier{}.layout_binding_) {
                Reject(*symbol, Message::kDescriptorBinding);
            }
            Emit(module.annotations_, kOpDecorate, {id, kDecorationBinding, q.layout_binding_});
            Emit(
                module.annotations_,
                kOpDecorate,
                {id,
                 kDecorationDescriptorSet,
                 q.layout_set_ == IrQualifier{}.layout_set_ ? 0 : q.layout_set_});
        }
        if (q.readonly_) {
            Emit(module.annotations_, kOpDecorate, {id, kDecorationNonWritable});
        }
        if (q.writeonly_) {
            Emit(module.annotations_, kOpDecorate, {id, kDecorationNonReadable});
        }
        return;
    }
    const Word value = TypeId(module, type, *symbol);
    if (q.storage_ == Storage::EvqGlobal || q.storage_ == Storage::EvqConst ||
        q.storage_ == Storage::EvqShared) {
        Variable(
            module,
            *symbol,
            value,
            q.storage_ == Storage::EvqShared ? kStorageWorkgroup : kStoragePrivate);
        return;
    }
    if (q.storage_ != Storage::EvqVaryingIn && q.storage_ != Storage::EvqVaryingOut) {
        Reject(*symbol, Message::kStageStorage);
    }
    if (BitWidth(type.basic_type_) == 16) {
        module.storage16_ |= 1u << (kCapabilityInputOutput16 - kCapabilityStorageBuffer16);
    }
    if (q.layout_location_ == IrQualifier{}.layout_location_ ||
        type.basic_type_ == Basic::EbtBool) {
        Reject(*symbol, Message::kStageVariable);
    }

    /*
     * Location and interpolation apply to the variable, independently of its value type.
     */
    if (module.program_.GetStage() == Stage::EShLangVertex &&
        module.program_.GetTarget() < GLSL_TARGET_VULKAN_1_0 &&
        q.storage_ == Storage::EvqVaryingIn && BitWidth(type.basic_type_) == 64 &&
        (type.vector_size_ > 2 || type.matrix_rows_ > 2)) {
        /*
         * A source-profile vertex declaration may reuse the second location
         * of a wide attribute. Vulkan cannot represent this aliasing.
         */
        const Word columns = type.matrix_cols_ ? type.matrix_cols_ : 1;
        for (const auto declaration : module.program_) {
            const auto* other = declaration.GetSymbol();
            if (!other || other == symbol ||
                other->type_.qualifier_.storage_ != Storage::EvqVaryingIn) {
                continue;
            }
            const Word location = other->type_.qualifier_.layout_location_;
            if (location >= q.layout_location_ && location - q.layout_location_ < 2 * columns) {
                Reject(*symbol, Message::kInterfaceQualifier);
            }
        }
    }
    const Word id = Variable(
        module,
        *symbol,
        value,
        q.storage_ == Storage::EvqVaryingIn ? kStorageInput : kStorageOutput);
    if (TransformFeedback(q)) {
        Capture(module, *symbol, id, 0);
    }
    Emit(module.annotations_, kOpDecorate, {id, kDecorationLocation, q.layout_location_});
    if (q.layout_component_ != IrQualifier{}.layout_component_) {
        Emit(module.annotations_, kOpDecorate, {id, kDecorationComponent, q.layout_component_});
    }
    if (q.layout_index_ != IrQualifier{}.layout_index_) {
        Emit(module.annotations_, kOpDecorate, {id, kDecorationIndex, q.layout_index_});
    }
    if (q.per_primitive_nv_) {
        if (module.program_.GetStage() != Stage::EShLangMesh ||
            q.storage_ != Storage::EvqVaryingOut) {
            Reject(*symbol, Message::kInterfaceQualifier);
        }
        Emit(module.annotations_, kOpDecorate, {id, kDecorationPerPrimitiveEXT});
    }
    if (q.flat_) {
        Emit(module.annotations_, kOpDecorate, {id, kDecorationFlat});
    }
    if (q.centroid_) {
        Emit(module.annotations_, kOpDecorate, {id, kDecorationCentroid});
    }
    if (q.nopersp_) {
        Emit(module.annotations_, kOpDecorate, {id, kDecorationNoPerspective});
    }
    if (q.invariant_) {
        Emit(module.annotations_, kOpDecorate, {id, kDecorationInvariant});
    }
}

}
