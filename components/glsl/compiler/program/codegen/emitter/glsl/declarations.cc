/**
 * @file declarations.cc
 * @brief Converts stage qualifiers and global declarations to the requested language version.
 */

#include "declarations.h"
#include "../../literals.h"
#include "../syntax.h"
#include "../statements.h"

namespace XOS::Glsl::Detail::Source {

/**
 * @brief Reads layout groups without relying on token spelling in the source file.
 * @param writer Current translation.
 * @param node Qualifier declaration tree.
 * @param std::array<unsigned Workgroup dimensions updated for native backends.
 * @param size @throws Codegen::Diagnostic For unsupported native execution modes.
 */
static void Layout(Writer& writer, const IrNode& node, std::array<unsigned, 3>& size) {
    const auto* group = node.As<IrAggregate>();
    if (!group) {
        return;
    }
    const bool layout = group->name_ == Text::kLayout;
    auto&      text   = writer.text_;
    if (layout && IsGlsl(writer)) {
        text += Text::kBeginLayout;
    }
    for (auto* entry = node.GetChild(); entry; entry = entry->GetSibling()) {
        const auto* item = entry->GetTarget();
        if (!item) {
            continue;
        }
        if (!layout) {
            Layout(writer, *item, size);
            continue;
        }
        const bool  assigned = item->As<IrBinary>() != nullptr;
        const auto* name     = (assigned ? Operand(*item, Role::LEFT) : *item).As<IrSymbol>();
        if (!name) {
            Fail(*item, Message::kLayoutName);
        }
        if (IsGlsl(writer)) {
            if (name->name_ == Text::kLocalSizeXId || name->name_ == Text::kLocalSizeYId ||
                name->name_ == Text::kLocalSizeZId) {
                Fail(*name, Message::kClientFeature);
            }
            if (entry != node.GetChild()) {
                text += Text::kSeparator;
            }
            text += name->name_;
            if (assigned) {
                text += Text::kAssign;
                Expression(writer, Operand(*item, Role::RIGHT));
            }
        } else {
            const auto& key = name->name_;
            if (!assigned || (key != Text::kLocalSizeX && key != Text::kLocalSizeY &&
                              key != Text::kLocalSizeZ)) {
                Fail(*item, Message::kNativeExecutionLayout);
            }
            const auto* value = Operand(*item, Role::RIGHT).As<IrConstantUnion>();
            if (!value || value->const_array_.Size() != 1) {
                Fail(*item, Message::kLiteralWorkgroupSize);
            }
            const auto& number = value->const_array_[0].GetValue();
            const auto* i      = std::get_if<int>(&number);
            const auto* u      = std::get_if<unsigned>(&number);
            if ((!i || *i <= 0) && (!u || !*u)) {
                Fail(*item, Message::kWorkgroupSize);
            }
            size
                [key == Text::kLocalSizeX   ? 0
                 : key == Text::kLocalSizeY ? 1
                                            : 2] = u ? *u : unsigned(*i);
        }
    }
    if (layout && IsGlsl(writer)) {
        text += Text::kCloseParenSpace;
    }
}

/**
 * @brief Collects standalone execution layouts and records compute launch dimensions.
 * @param writer Current translation.
 * @throws Codegen::Diagnostic For unsupported stage qualifiers.
 */
void NativeLayout(Writer& writer) {
    const auto& root = *writer.program_.GetRoot();
    for (auto* entry = root.GetChild(); entry; entry = entry->GetSibling()) {
        const auto* value = entry->GetTarget();
        const auto* group = value ? value->As<IrAggregate>() : nullptr;
        if (!group || group->syntax_ != Syntax::QUALIFIER_DECLARATION) {
            continue;
        }
        const auto storage = group->type_.qualifier_.storage_;
        if (storage != Storage::EvqVaryingIn && storage != Storage::EvqVaryingOut) {
            Fail(*group, Message::kStandaloneQualifier);
        }
        Layout(writer, *group, writer.group_size_);
        if (IsGlsl(writer)) {
            writer.text_ += storage == Storage::EvqVaryingIn ? Text::kInputDeclaration
                                                             : Text::kOutputDeclaration;
        }
    }
}

/**
 * @brief Writes a uniform or storage block with a reproducible physical layout.
 * @param writer Current translation.
 * @param symbol Block instance.
 * @throws Codegen::Diagnostic For layouts outside the supported scalar buffer subset.
 */
static void Buffer(Writer& writer, const IrSymbol& symbol) {
    const auto& type = symbol.type_;
    const auto& q    = type.qualifier_;
    if ((q.layout_set_ != 0 && q.layout_set_ != IrQualifier{}.layout_set_) || q.coherent_ ||
        q.volatil_ || q.restrict_) {
        Fail(symbol, Message::kStorageBufferQualifiers);
    }
    const bool uniform = q.storage_ == Storage::EvqUniform;
    const bool std140  = q.layout_packing_ == IrLayoutPacking::ElpStd140;
    const bool es      = writer.target_ == Target::ESSL;
    if (!type.structure_ || type.structure_->empty() || type.array_sizes_ ||
        (!uniform && q.storage_ != Storage::EvqBuffer) || q.layout_push_constant_ ||
        (uniform && !std140) || (!std140 && q.layout_packing_ != IrLayoutPacking::ElpStd430) ||
        q.layout_binding_ == IrQualifier{}.layout_binding_ ||
        writer.version_ < (es        ? 310u
                           : uniform ? 420u
                                     : 430u)) {
        Fail(symbol, Message::kStorageBufferProfile);
    }
    auto& text = writer.text_;
    text += std140 ? Text::kStd140Binding : Text::kBufferLayout;
    Number(writer, q.layout_binding_);
    text += Text::kCloseParenSpace;
    if (q.readonly_) {
        text += Text::kReadOnly;
    }
    if (q.writeonly_) {
        text += Text::kWriteOnly;
    }
    text += uniform ? Text::kUniformBlock : Text::kBufferBlock;
    Number(writer, symbol.id_);
    text += Text::kBeginMembers;

    /*
     * Only omit explicit offsets if the target will reproduce every byte position.
     */
    std::uint64_t next = 0;
    for (const auto& member : *type.structure_) {
        const auto* field = member.type_;
        if (!field || !field->field_name_ || field->structure_ ||
            field->qualifier_.layout_offset_ < 0 ||
            field->qualifier_.layout_matrix_ == GLSL::IrLayoutMatrix::ElmRowMajor ||
            field->qualifier_.coherent_ || field->qualifier_.volatil_ ||
            field->qualifier_.restrict_ || (field->qualifier_.readonly_ && !q.readonly_) ||
            (field->qualifier_.writeonly_ && !q.writeonly_) ||
            (field->basic_type_ != Basic::EbtInt && field->basic_type_ != Basic::EbtUint &&
             field->basic_type_ != Basic::EbtFloat && field->basic_type_ != Basic::EbtBool)) {
            Fail(symbol, Message::kBufferLayout);
        }
        const unsigned width = field->matrix_cols_ ? field->matrix_rows_ : field->vector_size_;
        const unsigned alignment =
            width >= 3 || (std140 && (field->array_sizes_ || field->matrix_cols_)) ? 16 : width * 4;
        if (!alignment || (next + alignment - 1) / alignment * alignment !=
                              unsigned(field->qualifier_.layout_offset_)) {
            Fail(symbol, Message::kBlockOffset);
        }
        const unsigned stride  = field->matrix_cols_   ? field->matrix_cols_ * alignment
                                 : field->array_sizes_ ? alignment
                                                       : width * 4;
        auto           element = *field;
        element.array_sizes_   = nullptr;
        if (es && element.qualifier_.precision_ == IrPrecisionQualifier::EpqLow) {
            text += Text::kLowPrecision;
        } else if (es && element.qualifier_.precision_ == IrPrecisionQualifier::EpqMedium) {
            text += Text::kMediumPrecision;
        }
        WriteType(writer, element, symbol);
        text += Text::kSpace;
        text += *field->field_name_;
        std::uint64_t length = 1;
        if (field->array_sizes_) {
            const auto& dimensions = field->array_sizes_->sizes_;
            if (dimensions.size() != 1 ||
                (!dimensions[0].size_ && (uniform || &member != &type.structure_->back())) ||
                (dimensions[0].node_ && dimensions[0].node_->type_.qualifier_.spec_constant_)) {
                Fail(symbol, Message::kArraySize);
            }
            length = dimensions[0].size_;
            text += Text::kOpenBracket;
            if (length) {
                Number(writer, dimensions[0].size_);
            }
            text += Text::kCloseBracket;
        }
        next = field->qualifier_.layout_offset_ + length * stride;
        text += Text::kEndMember;
    }
    text += Text::kCloseBrace;
    text += Text::kSpace;
    text += symbol.name_;
    text += Text::kEndStatement;
}

/**
 * @brief Checks whether the generated preamble retains enhanced layout support.
 * @param writer Desktop GLSL output context.
 * @return True for core support or an active retained extension directive.
 */
static bool EnhancedLayouts(const Writer& writer) {
    if (writer.version_ >= 440) {
        return true;
    }
    const auto* directives = writer.program_.GetDirectives();
    if (!directives || writer.program_.IsEssl() ||
        writer.program_.GetVersion() != int(writer.version_)) {
        return false;
    }
    bool active = false;
    for (auto* entry = directives->GetChild(); entry; entry = entry->GetSibling()) {
        if (!entry->GetTarget()) {
            continue;
        }
        auto line = writer.program_.GetText(*entry->GetTarget());
        if (!line.starts_with(Text::kDirectiveMarker)) {
            continue;
        }
        line.remove_prefix(1);
        const auto token = [&]() -> std::string_view {
            const auto start = line.find_first_not_of(Text::kExtensionSeparators);
            if (start == std::string_view::npos) {
                return {};
            }
            line.remove_prefix(start);
            const auto word = line.substr(0, line.find_first_of(Text::kExtensionSeparators));
            line.remove_prefix(word.size());
            return word;
        };
        if (token() != Text::kExtensionCommand) {
            continue;
        }
        const auto name = token();
        const auto mode = token();
        if (name == Text::kEnhancedLayouts) {
            active = mode == Text::kExtensionRequire || mode == Text::kExtensionEnable ||
                     mode == Text::kExtensionWarn;
        } else if (name == Text::kAllExtensions && mode == Text::kExtensionDisable) {
            active = false;
        }
    }
    return active;
}

/**
 * @brief Emits ordinary variables with profile-aware locations and storage.
 * @param writer Current translation.
 * @param declaration Variable declaration.
 * @param colors Number of fragment color outputs already seen.
 * @throws Codegen::Diagnostic For an incompatible interface.
 */
static void Global(Writer& writer, const Declaration& declaration, unsigned& colors) {
    const auto& symbol = *declaration.GetSymbol();
    const auto& q      = symbol.type_.qualifier_;
    const auto  stage  = writer.program_.GetStage();
    const bool  es     = writer.target_ == Target::ESSL;
    const bool  input  = q.storage_ == Storage::EvqVaryingIn;
    const bool  output = q.storage_ == Storage::EvqVaryingOut;
    const bool  color  = stage == Stage::EShLangFragment && output;
    auto&       text   = writer.text_;
    if (q.layout_set_ != IrQualifier{}.layout_set_ && q.layout_set_ != 0) {
        Fail(symbol, Message::kDescriptorSet);
    }
    if (q.spec_constant_ || q.patch_ || q.sample_ ||
        q.layout_component_ != IrQualifier{}.layout_component_ ||
        q.layout_index_ != IrQualifier{}.layout_index_) {
        Fail(symbol, Message::kInterfaceDecoration);
    }
    if (IsLegacy(writer) && (input || output) && symbol.type_.basic_type_ != Basic::EbtFloat) {
        Fail(symbol, Message::kLegacyInterface);
    }
    if (color && IsLegacy(writer)) {
        if (colors++ ||
            (q.layout_location_ != IrQualifier{}.layout_location_ && q.layout_location_ != 0) ||
            symbol.type_.basic_type_ != Basic::EbtFloat || symbol.type_.vector_size_ != 4) {
            Fail(symbol, Message::kLegacyColor);
        }
        return;
    }
    constexpr IrQualifier defaults{};
    if ((q.layout_xfb_buffer_ != defaults.layout_xfb_buffer_ ||
         q.layout_xfb_stride_ != defaults.layout_xfb_stride_ ||
         q.layout_xfb_offset_ != defaults.layout_xfb_offset_) &&
        (!output || color || es || !EnhancedLayouts(writer))) {
        Fail(symbol, Message::kTransformFeedback);
    }
    const auto capture = [&](unsigned value, unsigned unset, const char* prefix) {
        if (value == unset) {
            return;
        }
        text += prefix;
        Number(writer, value);
        text += Text::kCloseParenSpace;
    };
    capture(q.layout_xfb_buffer_, defaults.layout_xfb_buffer_, Text::kXfbBufferLayout);
    capture(q.layout_xfb_stride_, defaults.layout_xfb_stride_, Text::kXfbStrideLayout);
    capture(q.layout_xfb_offset_, defaults.layout_xfb_offset_, Text::kXfbOffsetLayout);
    if (q.layout_viewport_relative_) {
        if (es || writer.program_.GetVersion() != int(writer.version_)) {
            Fail(symbol, Message::kInterfaceDecoration);
        }
        text += Text::kViewportRelative;
        if (q.layout_secondary_viewport_relative_offset_ !=
            IrQualifier{}.layout_secondary_viewport_relative_offset_) {
            text += Text::kSecondaryViewOffset;
            Number(writer, q.layout_secondary_viewport_relative_offset_);
        }
        text += Text::kCloseParenSpace;
    }
    if (input || output) {
        /*
         * Before location qualifiers, vertex outputs and fragment inputs link by name.
         */
        const bool     endpoint = (input && stage == Stage::EShLangVertex) || color;
        const unsigned minimum  = endpoint ? (es ? 300 : 330) : (es ? 310 : 410);
        if (q.layout_location_ != IrQualifier{}.layout_location_ && writer.version_ >= minimum) {
            text += Text::kLocationLayout;
            Number(writer, q.layout_location_);
            text += Text::kCloseParenSpace;
        }
        if (q.invariant_) {
            text += Text::kInvariant;
        }
        if (IsLegacy(writer) && (q.flat_ || q.nopersp_ || q.centroid_)) {
            Fail(symbol, Message::kLegacyInterpolation);
        }
        if (q.centroid_) {
            text += Text::kCentroid;
        }
        if (q.flat_) {
            text += Text::kFlat;
        }
        if (q.nopersp_) {
            if (es) {
                Fail(symbol, Message::kEsInterpolation);
            }
            text += Text::kNoPerspective;
        }
        if (IsLegacy(writer)) {
            text += input && stage == Stage::EShLangVertex ? Text::kAttribute : Text::kVarying;
        } else {
            text += input ? Text::kIn : Text::kOut;
        }
    } else if (q.storage_ == Storage::EvqUniform) {
        if (q.layout_binding_ != IrQualifier{}.layout_binding_ &&
            writer.version_ >= (es ? 310u : 420u)) {
            text += Text::kBindingLayout;
            Number(writer, q.layout_binding_);
            text += Text::kCloseParenSpace;
        }
        text += Text::kUniform;
    } else if (q.storage_ == Storage::EvqConst) {
        text += Text::kConst;
    } else if (q.storage_ == Storage::EvqShared) {
        text += Text::kShared;
    } else if (q.storage_ != Storage::EvqGlobal) {
        Fail(symbol, Message::kGlobalDeclaration);
    }
    if (es && symbol.type_.basic_type_ != Basic::EbtBool) {
        if (q.precision_ == IrPrecisionQualifier::EpqLow) {
            text += Text::kLowPrecision;
        }
        if (q.precision_ == IrPrecisionQualifier::EpqMedium) {
            text += Text::kMediumPrecision;
        }
    }
    WriteType(writer, symbol.type_, symbol);
    text += Text::kSpace;
    text += symbol.name_;
    const auto* first = declaration.GetNode()->GetChild();
    if (first && first->GetSibling() && first->GetSibling()->GetTarget()) {
        text += Text::kAssign;
        Expression(writer, *first->GetSibling()->GetTarget());
    }
    text += Text::kEndStatement;
}

/**
 * @brief Writes layouts, profile conversions and GLSL stage variables.
 * @param writer Current translation.
 * @throws Codegen::Diagnostic For unsupported declarations.
 */
void GlslDeclarations(Writer& writer) {
    NativeLayout(writer);
    unsigned colors = 0;
    for (unsigned i = 0; i < writer.builtin_count_; ++i) {
        const auto& symbol = *writer.builtins_[i];
        if (symbol.name_ == Text::kGlFragDepth && writer.target_ == Target::ESSL &&
            IsLegacy(writer)) {
            Fail(symbol, Message::kFragmentDepth);
        }
        if (symbol.name_ == Text::kGlFragColor && !IsLegacy(writer) && !writer.compatibility_) {
            writer.text_ += Text::kFragmentColorDeclaration;
        }
        if ((symbol.name_ == Text::kGlVertexID || symbol.name_ == Text::kGlInstanceID) &&
            IsLegacy(writer)) {
            Fail(symbol, Message::kVertexVersion);
        }
    }
    for (const auto declaration : writer.program_) {
        if (declaration.GetKind() == Declaration::Kind::VARIABLE) {
            Global(writer, declaration, colors);
        } else if (
            declaration.GetKind() == Declaration::Kind::INTERFACE_BLOCK &&
            declaration.GetSymbol()) {
            Buffer(writer, *declaration.GetSymbol());
        } else if (
            declaration.GetKind() == Declaration::Kind::FUNCTION ||
            declaration.GetKind() == Declaration::Kind::PROTOTYPE) {
            /*
             * A global initializer may call a preceding prototype.
             */
            WriteFunction(writer, declaration);
        } else {
            Fail(*declaration.GetNode(), Message::kGlslAggregate);
        }
    }
}

}
