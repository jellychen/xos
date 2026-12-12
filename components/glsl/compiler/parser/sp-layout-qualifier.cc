/**
 * @file sp-layout-qualifier.cc
 * @brief Keeps ordered layout entries and their constant-expression syntax.
 */

#include "sp-state.h"
#include "sp-constant-value.h"
#include <limits>

namespace GLSL {

namespace {

/**
 * @brief Looks up a declared storage image layout format without allocating.
 * @param name Lowercase layout identifier.
 * @return Format recorded by the IR, or ElfNone for a different layout qualifier.
 */
IrLayoutFormat ImageFormat(std::string_view name) noexcept {
    using F                                            = IrLayoutFormat;
    constexpr std::pair<std::string_view, F> formats[] = {
        {"r11f_g11f_b10f", F::ElfR11fG11fB10f},
        {           "r16",          F::ElfR16},
        {     "r16_snorm",     F::ElfR16Snorm},
        {          "r16f",         F::ElfR16f},
        {          "r16i",         F::ElfR16i},
        {         "r16ui",        F::ElfR16ui},
        {          "r32f",         F::ElfR32f},
        {          "r32i",         F::ElfR32i},
        {         "r32ui",        F::ElfR32ui},
        {          "r64i",         F::ElfR64i},
        {         "r64ui",        F::ElfR64ui},
        {            "r8",           F::ElfR8},
        {      "r8_snorm",      F::ElfR8Snorm},
        {           "r8i",          F::ElfR8i},
        {          "r8ui",         F::ElfR8ui},
        {          "rg16",         F::ElfRg16},
        {    "rg16_snorm",    F::ElfRg16Snorm},
        {         "rg16f",        F::ElfRg16f},
        {         "rg16i",        F::ElfRg16i},
        {        "rg16ui",       F::ElfRg16ui},
        {         "rg32f",        F::ElfRg32f},
        {         "rg32i",        F::ElfRg32i},
        {        "rg32ui",       F::ElfRg32ui},
        {           "rg8",          F::ElfRg8},
        {     "rg8_snorm",     F::ElfRg8Snorm},
        {          "rg8i",         F::ElfRg8i},
        {         "rg8ui",        F::ElfRg8ui},
        {      "rgb10_a2",      F::ElfRgb10A2},
        {    "rgb10_a2ui",    F::ElfRgb10a2ui},
        {        "rgba16",       F::ElfRgba16},
        {  "rgba16_snorm",  F::ElfRgba16Snorm},
        {       "rgba16f",      F::ElfRgba16f},
        {       "rgba16i",      F::ElfRgba16i},
        {      "rgba16ui",     F::ElfRgba16ui},
        {       "rgba32f",      F::ElfRgba32f},
        {       "rgba32i",      F::ElfRgba32i},
        {      "rgba32ui",     F::ElfRgba32ui},
        {         "rgba8",        F::ElfRgba8},
        {   "rgba8_snorm",   F::ElfRgba8Snorm},
        {        "rgba8i",       F::ElfRgba8i},
        {       "rgba8ui",      F::ElfRgba8ui},
        {      "size1x16",     F::ElfSize1x16},
        {      "size1x32",     F::ElfSize1x32},
        {       "size1x8",      F::ElfSize1x8},
        {      "size2x32",     F::ElfSize2x32},
        {      "size4x32",     F::ElfSize4x32},
    };

    for (const auto& [spelling, format] : formats) {
        if (spelling == name) {
            return format;
        }
    }
    return F::ElfNone;
}

/**
 * @brief Reflects common layout payloads immediately while leaving expressions in the syntax tree.
 * @param name Source layout identifier.
 * @param value Optional right-hand side.
 * @param q Destination qualifier.
 */
void ApplyLayout(std::string_view name, const IrTyped* value, IrQualifier& q) noexcept {
    using M = IrLayoutMatrix;
    using P = IrLayoutPacking;
    if (value == nullptr) {
        if (name == "row_major") {
            q.layout_matrix_ = M::ElmRowMajor;
        } else if (name == "column_major") {
            q.layout_matrix_ = M::ElmColumnMajor;
        } else if (name == "std140") {
            q.layout_packing_ = P::ElpStd140;
        } else if (name == "std430") {
            q.layout_packing_ = P::ElpStd430;
        } else if (name == "packed") {
            q.layout_packing_ = P::ElpPacked;
        } else if (name == "shared") {
            q.layout_packing_ = P::ElpShared;
        } else if (name == "scalar") {
            q.layout_packing_ = P::ElpScalar;
        } else if (name == "push_constant") {
            q.layout_push_constant_ = true;
        } else if (name == "buffer_reference") {
            q.layout_buffer_reference_ = true;
        } else if (name == "shaderrecordext" || name == "shaderrecordnv") {
            q.layout_shader_record_ = true;
        } else if (name == "origin_upper_left") {
            q.origin_upper_left_ = true;
        } else if (name == "pixel_center_integer") {
            q.pixel_center_integer_ = true;
        } else if (name == "viewport_relative") {
            q.layout_viewport_relative_ = true;
        } else if (name == "passthrough") {
            q.layout_passthrough_ = true;
        } else if (name == "depth_any") {
            q.fragment_depth_ = IrFragmentDepth::ANY;
        } else if (name == "depth_greater") {
            q.fragment_depth_ = IrFragmentDepth::GREATER;
        } else if (name == "depth_less") {
            q.fragment_depth_ = IrFragmentDepth::LESS;
        } else if (name == "depth_unchanged") {
            q.fragment_depth_ = IrFragmentDepth::UNCHANGED;
        } else if (name == "override_coverage") {
            q.layout_override_coverage_ = true;
        } else if (name == "non_coherent_color_attachment_readext") {
            q.non_coherent_color_attachment_read_ = true;
        } else if (name == "non_coherent_depth_attachment_readext") {
            q.non_coherent_depth_attachment_read_ = true;
        } else if (name == "non_coherent_stencil_attachment_readext") {
            q.non_coherent_stencil_attachment_read_ = true;
        } else if (name == "stencil_ref_unchanged_front_amd") {
            q.fragment_stencil_ = IrLayoutStencil::ElsRefUnchangedFrontAMD;
        } else if (name == "stencil_ref_greater_front_amd") {
            q.fragment_stencil_ = IrLayoutStencil::ElsRefGreaterFrontAMD;
        } else if (name == "stencil_ref_less_front_amd") {
            q.fragment_stencil_ = IrLayoutStencil::ElsRefLessFrontAMD;
        } else if (name == "stencil_ref_unchanged_back_amd") {
            q.fragment_stencil_ = IrLayoutStencil::ElsRefUnchangedBackAMD;
        } else if (name == "stencil_ref_greater_back_amd") {
            q.fragment_stencil_ = IrLayoutStencil::ElsRefGreaterBackAMD;
        } else if (name == "stencil_ref_less_back_amd") {
            q.fragment_stencil_ = IrLayoutStencil::ElsRefLessBackAMD;
        } else if (const auto format = ImageFormat(name); format != IrLayoutFormat::ElfNone) {
            q.layout_format_ = format;
        }

        return;
    }

    unsigned decoded = 0;
    if (!SpUnsignedLiteral(value, decoded)) {
        return;
    }

    if (name == "buffer_reference_align") {
        if (decoded != 0 && (decoded & (decoded - 1)) == 0) {
            unsigned exponent = 0;
            for (; decoded > 1; decoded >>= 1) {
                ++exponent;
            }
            q.layout_buffer_reference_align_ = exponent;
        }
        return;
    }

    if (name == "constant_id") {
        if (decoded < IrQualifier{}.layout_spec_constant_id_) {
            q.layout_spec_constant_id_ = decoded;
            q.spec_constant_           = true;
        }
        return;
    }

    constexpr std::pair<std::string_view, unsigned IrQualifier::*> fields[] = {
        {              "location",   &IrQualifier::layout_location_},
        {             "component",  &IrQualifier::layout_component_},
        {                   "set",        &IrQualifier::layout_set_},
        {               "binding",    &IrQualifier::layout_binding_},
        {                 "index",      &IrQualifier::layout_index_},
        {                "stream",     &IrQualifier::layout_stream_},
        {            "xfb_buffer", &IrQualifier::layout_xfb_buffer_},
        {            "xfb_stride", &IrQualifier::layout_xfb_stride_},
        {            "xfb_offset", &IrQualifier::layout_xfb_offset_},
        {"input_attachment_index", &IrQualifier::layout_attachment_},
    };

    for (const auto& [spelling, field] : fields) {
        if (spelling == name) {
            q.*field = decoded;
            return;
        }
    }

    if (decoded <= static_cast<unsigned>(std::numeric_limits<int>::max())) {
        if (name == "secondary_view_offset") {
            q.layout_secondary_viewport_relative_offset_ = static_cast<int>(decoded);
        } else if (name == "offset") {
            q.layout_offset_ = static_cast<int>(decoded);
        } else if (name == "align") {
            q.layout_align_ = static_cast<int>(decoded);
        }
    }
}

}

/**
 * @brief Reads a nonempty layout list with source-order entries and optional assignments.
 * @param owner Type whose qualifiers receive the parsed layout.
 */
void ParserState::ParseLayoutQualifier(IrAggregate& owner) {
    using K            = LexTokenKind;
    const auto keyword = Require(K::KW_LAYOUT);
    auto*      layout  = Aggregate(keyword, IrSyntaxKind::QUALIFIER);
    layout->name_      = Text(keyword);
    Require(K::LEFT_PAREN);
    do {
        const auto name       = Kind() == K::KW_SHARED ? Take() : Require(K::IDENTIFIER);
        auto*      identifier = Symbol(name);
        IrTyped*   entry      = identifier;
        IrTyped*   value      = nullptr;
        if (Kind() == K::ASSIGN) {
            const auto op = Take();
            value         = ParseConditional();
            entry         = Binary(op, IrOperatorKind::EOpAssign, *identifier, *value);
        }

        /*
         * Desktop layout identifiers are case-insensitive. Retain the source
         * span while sharing the canonical spelling with semantic and backend checks.
         */
        if (!essl_) {
            for (auto& ch : identifier->name_) {
                if (ch >= 'A' && ch <= 'Z') {
                    ch = char(ch - 'A' + 'a');
                }
            }
        }
        const auto& spelling = identifier->name_;
        if (spelling == "binding" &&
            (essl_ ? language_version_ < 310
                   : (language_version_ < 420 &&
                      !(name.extensions_ & ARB_SHADING_LANGUAGE_420PACK)))) {
            Fail("Descriptor binding requires layout binding support");
        }
        if ((spelling == "align" || spelling == "component") &&
            (essl_ || language_version_ < 150 ||
             (language_version_ < 440 && !(name.extensions_ & ARB_ENHANCED_LAYOUTS)))) {
            Fail("Qualifier requires enhanced layouts");
        }
        ApplyLayout(spelling, value, owner.type_.qualifier_);

        /*
         * ES exposes only the core image formats within each numeric family.
         * Reject desktop-only formats before they reach resource lowering.
         */
        using Format      = IrLayoutFormat;
        const auto format = owner.type_.qualifier_.layout_format_;
        if (essl_ && format != Format::ElfNone &&
            (language_version_ < 310 ||
             (format > Format::ElfEsFloatGuard && format < Format::ElfFloatGuard) ||
             (format > Format::ElfEsIntGuard && format < Format::ElfIntGuard) ||
             format > Format::ElfEsUintGuard)) {
            Fail("Image layout format is unavailable in this GLSL ES profile");
        }
        Attach(*layout, entry);
    } while (Match(K::COMMA));

    Require(K::RIGHT_PAREN);
    specialization_declared_ |= owner.type_.qualifier_.spec_constant_;
    Finish(*layout);
    Attach(owner, layout);
}

}
