/**
 * @file interface.cc
 * @brief Resolves stage inputs, outputs, resources and implicit system variables.
 */

#include "interface.h"
#include "../literals.h"
#include "glsl/declarations.h"
#include "syntax.h"

namespace XOS::Glsl::Detail::Source {

/**
 * @brief Identifies a GLSL interface symbol by storage or built-in name.
 * @param symbol Resolved variable.
 * @return True when the shader supplies this value to the pipeline.
 */
static bool Output(const IrSymbol& symbol) noexcept {
    return symbol.type_.qualifier_.storage_ == Storage::EvqVaryingOut ||
           symbol.name_ == Text::kGlPosition || symbol.name_ == Text::kGlFragDepth ||
           symbol.name_ == Text::kGlFragColor;
}

/**
 * @brief Preserves desktop and ES interface names or selects native record fields.
 * @param writer Current translation.
 * @param symbol Resolved symbol.
 * @throws Codegen::Diagnostic For an unavailable system value.
 */
void WriteName(Writer& writer, const IrSymbol& symbol) {
    auto&       text    = writer.text_;
    const auto  stage   = writer.program_.GetStage();
    const auto  storage = symbol.type_.qualifier_.storage_;
    const auto& name    = symbol.name_;
    if (IsGlsl(writer)) {
        if (symbol.mangled_name_ == IrSymbol::kCopyTemporary) {
            text += Text::kCopyPrefix;
            text.append(writer.copy_padding_, Text::kCopyPadding);
            Number(writer, symbol.id_);
            return;
        }
        if (stage == Stage::EShLangFragment && IsLegacy(writer) &&
            storage == Storage::EvqVaryingOut) {
            text += Text::kGlFragColor;
        } else if (name == Text::kGlFragColor && !IsLegacy(writer) && !writer.compatibility_) {
            text += Text::kFragmentColor;
        } else if (name == Text::kGlVertexIndex || name == Text::kGlInstanceIndex) {
            Fail(symbol, Message::kVertexBaseOffset);
        } else {
            text += name;
        }
        return;
    }

    /*
     * Native system variables and resources belong to the entry signature.
     */
    const bool system = name.starts_with(Text::kGlPrefix);
    const bool output = Output(symbol);
    const bool input  = storage == Storage::EvqVaryingIn;
    if (!writer.entry_ && (system || output || input || storage == Storage::EvqUniform ||
                           storage == Storage::EvqBuffer)) {
        Fail(symbol, Message::kHelperStageAccess);
    }
    if (output) {
        text += Text::kOutputMember;
    } else if (!system && input) {
        text += Text::kInputMember;
    }
    if (system) {
        /*
         * Native vertex and instance IDs arrive as uint. Restore the signed GLSL
         * expression type before promotions or overloaded arithmetic.
         */
        const bool signedId = symbol.type_.basic_type_ == Basic::EbtInt;
        if (signedId) {
            text += Text::kCastInt;
        }
        text += Text::kNativePrefix;
        text += std::string_view(name).substr(3);
        if (signedId) {
            text += Text::kCloseParen;
        }
    } else {
        text += Text::kVariablePrefix;
        Number(writer, symbol.id_);
    }
}

/**
 * @brief Collects system variables once by binding identity, including shared AST occurrences.
 * @param writer Current translation.
 * @param node Subtree to inspect.
 * @param function Enclosing definition for implicit call temporaries.
 * @throws Codegen::Diagnostic When the interface exceeds the supported system value set.
 */
static void Scan(Writer& writer, const IrNode& node, const IrNode* function = nullptr) {
    if (const auto* group = node.As<IrAggregate>();
        group && group->syntax_ == Syntax::FUNCTION_DEFINITION) {
        function = group;
    }
    if (const auto* copy = node.As<IrSymbol>();
        copy && copy->mangled_name_ == IrSymbol::kCopyTemporary) {
        if (!function) {
            Fail(node, Message::kGlobalDeclaration);
        }
        for (const auto& prior : writer.copies_) {
            if (prior.second->id_ == copy->id_) {
                return;
            }
        }
        writer.copies_.emplace_back(function, copy);
        return;
    }
    if (const auto* user = node.As<IrSymbol>();
        user && user->name_.starts_with(Text::kCopyPrefix)) {
        const auto  suffix  = std::string_view(user->name_).substr(sizeof(Text::kCopyPrefix) - 1);
        std::size_t padding = 0;
        while (padding < suffix.size() && suffix[padding] == Text::kCopyPadding) {
            ++padding;
        }
        if (padding >= writer.copy_padding_) {
            writer.copy_padding_ = padding + 1;
        }
    }
    if (const auto* symbol = node.As<IrSymbol>();
        symbol && symbol->id_ && symbol->name_.starts_with(Text::kGlPrefix)) {
        for (unsigned i = 0; i < writer.builtin_count_; ++i) {
            if (writer.builtins_[i]->id_ == symbol->id_) {
                return;
            }
        }
        if (writer.builtin_count_ == writer.builtins_.size()) {
            Fail(node, Message::kSystemValueLimit);
        }
        writer.builtins_[writer.builtin_count_++] = symbol;
    }
    for (auto* entry = node.GetChild(); entry; entry = entry->GetSibling()) {
        if (const auto* child = entry->GetTarget()) {
            Scan(writer, *child, function);
        }
    }
}

/**
 * @brief Maps a system value to a native attribute or semantic.
 * @param writer Current translation.
 * @param symbol Stage builtin.
 * @return Target annotation without delimiters.
 * @throws Codegen::Diagnostic For an unmapped builtin.
 */
static std::string_view Semantic(const Writer& writer, const IrSymbol& symbol) {
    const bool  metal = writer.target_ == Target::MSL;
    const auto& name  = symbol.name_;
    if (name == Text::kGlPosition || name == Text::kGlFragCoord) {
        return metal ? Text::kMetalPosition : Text::kHlslPosition;
    }
    if (name == Text::kGlFragColor) {
        return metal ? Text::kMetalColor : Text::kHlslColor;
    }
    if (name == Text::kGlFragDepth) {
        return metal ? Text::kMetalDepth : Text::kHlslDepth;
    }
    if (name == Text::kGlFrontFacing) {
        return metal ? Text::kMetalFrontFacing : Text::kHlslFrontFacing;
    }
    if (name == Text::kGlVertexIndex || name == Text::kGlVertexID) {
        return metal ? Text::kMetalVertexID : Text::kHlslVertexID;
    }
    if (name == Text::kGlInstanceIndex || name == Text::kGlInstanceID) {
        return metal ? Text::kMetalInstanceID : Text::kHlslInstanceID;
    }
    if (name == Text::kGlGlobalInvocationID) {
        return metal ? Text::kMetalGridPosition : Text::kHlslDispatchID;
    }
    if (name == Text::kGlLocalInvocationID) {
        return metal ? Text::kMetalThreadPosition : Text::kHlslThreadID;
    }
    if (name == Text::kGlWorkGroupID) {
        return metal ? Text::kMetalGroupPosition : Text::kHlslGroupID;
    }
    if (name == Text::kGlLocalInvocationIndex) {
        return metal ? Text::kMetalThreadIndex : Text::kHlslGroupIndex;
    }
    Fail(symbol, Message::kSystemValue + name + Text::kQuote);
}

/**
 * @brief Prints an individual native system input or output.
 * @param writer Current translation.
 * @param symbol Implicit builtin.
 */
static void System(Writer& writer, const IrSymbol& symbol) {
    auto&      text  = writer.text_;
    const bool metal = writer.target_ == Target::MSL;
    if (symbol.type_.basic_type_ == Basic::EbtInt) {
        text += Text::kUint;
    } else {
        WriteType(writer, symbol.type_, symbol);
    }
    text += Text::kNativeParameter;
    text += std::string_view(symbol.name_).substr(3);
    text += metal ? Text::kBeginAttribute : Text::kSemantic;
    text += Semantic(writer, symbol);
    if (metal) {
        text += Text::kEndAttribute;
    }
}

/**
 * @brief Writes a native stage record only when it has active fields.
 * @param writer Current translation.
 * @param output True for returned values, false for stage inputs.
 * @return True if a record was needed.
 */
static bool Record(Writer& writer, bool output) {
    auto&      text   = writer.text_;
    const bool metal  = writer.target_ == Target::MSL;
    const bool vertex = writer.program_.GetStage() == Stage::EShLangVertex;
    const bool color  = output && !vertex;
    bool       active = false;
    for (const auto declaration : writer.program_) {
        const auto* symbol = declaration.GetSymbol();
        if (!symbol) {
            continue;
        }
        const auto& q = symbol->type_.qualifier_;
        if (q.storage_ != (output ? Storage::EvqVaryingOut : Storage::EvqVaryingIn)) {
            continue;
        }
        if (q.layout_location_ == IrQualifier{}.layout_location_ ||
            q.layout_component_ != IrQualifier{}.layout_component_ || q.centroid_ || q.nopersp_ ||
            q.sample_ || symbol->type_.matrix_cols_) {
            Fail(*symbol, Message::kStageLocation);
        }
        if (!active) {
            text += output ? Text::kBeginOutput : Text::kBeginInput;
            active = true;
        }
        text += Text::kIndent;
        if (q.flat_ && !metal) {
            text += Text::kNoInterpolation;
        }
        WriteType(writer, symbol->type_, *symbol);
        text += Text::kVariable;
        Number(writer, symbol->id_);
        if (metal) {
            text += color               ? Text::kMetalColorLocation
                    : vertex && !output ? Text::kMetalAttribute
                                        : Text::kMetalUserLocation;
            Number(writer, q.layout_location_);
            text += q.flat_ ? Text::kFlatAttribute : Text::kEndMetalIndex;
        } else {
            text += color ? Text::kHlslTarget : Text::kHlslTexCoord;
            Number(writer, q.layout_location_);
        }
        text += Text::kEndStatement;
    }
    if (output) {
        /*
         * System inputs are separate parameters. System outputs share the result record.
         */
        for (unsigned i = 0; i < writer.builtin_count_; ++i) {
            const auto& symbol = *writer.builtins_[i];
            if (!Output(symbol)) {
                continue;
            }
            if (!active) {
                text += Text::kBeginOutput;
                active = true;
            }
            text += Text::kIndent;
            System(writer, symbol);
            text += Text::kEndStatement;
        }
    }
    if (active) {
        text += Text::kEndStruct;
    }
    return active;
}

/**
 * @brief Emits a sampler pair or an array-backed storage buffer.
 * @param writer Current translation.
 * @param symbol Resource instance.
 * @throws Codegen::Diagnostic When the binding requires a nonportable layout.
 */
static void NativeResource(Writer& writer, const IrSymbol& symbol) {
    const auto& type  = symbol.type_;
    const auto& q     = type.qualifier_;
    const bool  metal = writer.target_ == Target::MSL;
    auto&       text  = writer.text_;
    if (q.coherent_ || q.volatil_ || q.restrict_) {
        Fail(symbol, Message::kMemoryQualifier);
    }
    if (q.layout_binding_ == IrQualifier{}.layout_binding_ ||
        (q.layout_set_ != 0 && q.layout_set_ != IrQualifier{}.layout_set_)) {
        Fail(symbol, Message::kNativeBinding);
    }
    if (type.basic_type_ == Basic::EbtSampler && type.sampler_.dim_ == IrSamplerDim::Esd2D &&
        type.sampler_.type_ == Basic::EbtFloat && type.sampler_.combined_ &&
        !type.sampler_.arrayed_ && !type.sampler_.shadow_ && !type.sampler_.ms_ &&
        !type.array_sizes_) {
        text += metal ? Text::kMetalTexture : Text::kHlslTexture;
        Number(writer, symbol.id_);
        text += metal ? Text::kMetalTextureIndex : Text::kTextureRegister;
        Number(writer, q.layout_binding_);
        text += metal ? Text::kMetalSampler : Text::kHlslSampler;
        Number(writer, symbol.id_);
        text += metal ? Text::kMetalSamplerIndex : Text::kSamplerRegister;
        Number(writer, q.layout_binding_);
        text += metal ? Text::kEndMetalIndex : Text::kEndCall;
        return;
    }
    if (q.storage_ == Storage::EvqBuffer && type.structure_ && type.structure_->size() == 1 &&
        !type.array_sizes_) {
        const auto* field = type.structure_->front().type_;
        if (!field || !field->array_sizes_ || field->array_sizes_->sizes_.size() != 1 ||
            field->array_sizes_->sizes_[0].size_ || field->qualifier_.layout_offset_ != 0 ||
            field->vector_size_ != 1 || field->matrix_cols_ ||
            field->basic_type_ == Basic::EbtBool ||
            q.layout_packing_ != IrLayoutPacking::ElpStd430) {
            Fail(symbol, Message::kNativeRuntimeArray);
        }
        text += metal ? Text::kDevice : Text::kStructuredBuffer;
        const auto basic = field->basic_type_;
        if (basic != Basic::EbtFloat && basic != Basic::EbtUint && basic != Basic::EbtInt) {
            Fail(symbol, Message::kNumericBuffer);
        }
        text += basic == Basic::EbtFloat ? Text::kFloat
                : basic == Basic::EbtInt ? Text::kInt
                                         : Text::kUint;
        text += metal ? Text::kPointerVariable : Text::kBufferVariable;
        Number(writer, symbol.id_);
        text += metal ? Text::kMetalBufferIndex : Text::kBufferRegister;
        Number(writer, q.layout_binding_);
        text += metal ? Text::kEndMetalIndex : Text::kEndCall;
        return;
    }
    Fail(symbol, Message::kResource);
}

/**
 * @brief Writes the entry parameters required by HLSL or Metal.
 * @param writer Current translation.
 */
void Parameters(Writer& writer) {
    auto&      text  = writer.text_;
    const bool metal = writer.target_ == Target::MSL;
    bool       comma = writer.input_;
    if (comma) {
        text += metal ? Text::kMetalStageInput : Text::kHlslStageInput;
    }
    for (unsigned i = 0; i < writer.builtin_count_; ++i) {
        const auto& symbol = *writer.builtins_[i];
        if (Output(symbol)) {
            continue;
        }
        if (comma) {
            text += Text::kSeparator;
        }
        System(writer, symbol);
        comma = true;
    }
    if (metal) {
        for (const auto declaration : writer.program_) {
            const auto* symbol = declaration.GetSymbol();
            if (!symbol || (symbol->type_.qualifier_.storage_ != Storage::EvqUniform &&
                            symbol->type_.qualifier_.storage_ != Storage::EvqBuffer)) {
                continue;
            }
            if (comma) {
                text += Text::kSeparator;
            }
            NativeResource(writer, *symbol);
            comma = true;
        }
    }
}

/**
 * @brief Emits stage declarations before function definitions.
 * @param writer Current translation.
 * @throws Codegen::Diagnostic For a storage class without a target representation.
 */
void Interfaces(Writer& writer) {
    Scan(writer, *writer.program_.GetRoot());
    if (IsGlsl(writer)) {
        GlslDeclarations(writer);
        return;
    }
    NativeLayout(writer);
    writer.input_  = Record(writer, false);
    writer.output_ = Record(writer, true);
    for (const auto declaration : writer.program_) {
        const auto* symbol = declaration.GetSymbol();
        if (!symbol) {
            if (declaration.GetKind() == Declaration::Kind::STRUCTURE ||
                declaration.GetKind() == Declaration::Kind::INTERFACE_BLOCK) {
                Fail(*declaration.GetNode(), Message::kNamedResource);
            }
            continue;
        }
        const auto storage = symbol->type_.qualifier_.storage_;
        if (storage == Storage::EvqVaryingIn || storage == Storage::EvqVaryingOut) {
            continue;
        }
        if (storage != Storage::EvqUniform && storage != Storage::EvqBuffer) {
            Fail(*symbol, Message::kGlobalStorage);
        }
        if (writer.target_ == Target::HLSL) {
            NativeResource(writer, *symbol);
        }
    }
    if (writer.program_.GetStage() == Stage::EShLangVertex) {
        for (unsigned i = 0; i < writer.builtin_count_; ++i) {
            if (writer.builtins_[i]->name_ == Text::kGlPosition) {
                return;
            }
        }
        Fail(*writer.program_.GetRoot(), Message::kVertexPosition);
    }
}

}
