/**
 * @file sp-fragment-builtin.cc
 * @brief Types extended fragment-coordinate and rasterization built-ins.
 */

#include "sp-state.h"
#include <algorithm>
#include <cstdint>
#include <iterator>

namespace GLSL {

namespace {

using B = IrBasicType;
using V = IrBuiltInVariable;
using P = IrPrecisionQualifier;

/**
 * @brief Shape and availability of one extended fragment input.
 */
struct FragmentBuiltin {
    /**
     * @brief GLSL identifier spelling.
     */
    std::string_view name_;

    /**
     * @brief Built-in semantic tag.
     */
    V builtin_;

    /**
     * @brief Component type.
     */
    B basic_;

    /**
     * @brief Number of scalar components.
     */
    std::uint8_t width_;

    /**
     * @brief First desktop source version.
     */
    std::uint16_t glsl_;

    /**
     * @brief First embedded source version, or zero if absent.
     */
    std::uint16_t essl_;

    /**
     * @brief Whether the input is flat-interpolated.
     */
    bool flat_;

    /**
     * @brief Embedded-profile precision qualifier.
     */
    P precision_ = P::EpqNone;
};

/**
 * @brief Sorted table consulted only for otherwise unresolved fragment built-ins.
 */
// clang-format off
constexpr FragmentBuiltin kFragmentInputs[] = {
    {               "gl_BaryCoordEXT",             V::EbvBaryCoordEXT, B::EbtFloat, 3, 450, 320, false, P::EpqNone},
    {                "gl_BaryCoordNV",              V::EbvBaryCoordNV, B::EbtFloat, 3, 450, 320, false, P::EpqNone},
    {        "gl_BaryCoordNoPerspAMD",         V::EbvBaryCoordNoPersp, B::EbtFloat, 2, 450,   0, false, P::EpqNone},
    {"gl_BaryCoordNoPerspCentroidAMD", V::EbvBaryCoordNoPerspCentroid, B::EbtFloat, 2, 450,   0, false, P::EpqNone},
    {        "gl_BaryCoordNoPerspEXT",      V::EbvBaryCoordNoPerspEXT, B::EbtFloat, 3, 450, 320, false, P::EpqNone},
    {         "gl_BaryCoordNoPerspNV",       V::EbvBaryCoordNoPerspNV, B::EbtFloat, 3, 450, 320, false, P::EpqNone},
    {  "gl_BaryCoordNoPerspSampleAMD",   V::EbvBaryCoordNoPerspSample, B::EbtFloat, 2, 450,   0, false, P::EpqNone},
    {      "gl_BaryCoordPullModelAMD",       V::EbvBaryCoordPullModel, B::EbtFloat, 3, 450,   0, false, P::EpqNone},
    {         "gl_BaryCoordSmoothAMD",          V::EbvBaryCoordSmooth, B::EbtFloat, 2, 450,   0, false, P::EpqNone},
    { "gl_BaryCoordSmoothCentroidAMD",  V::EbvBaryCoordSmoothCentroid, B::EbtFloat, 2, 450,   0, false, P::EpqNone},
    {   "gl_BaryCoordSmoothSampleAMD",    V::EbvBaryCoordSmoothSample, B::EbtFloat, 2, 450,   0, false, P::EpqNone},
    {         "gl_FragFullyCoveredNV",       V::EbvFragFullyCoveredNV,  B::EbtBool, 1, 430,   0, false, P::EpqNone},
    {     "gl_FragInvocationCountEXT",   V::EbvFragInvocationCountEXT,   B::EbtInt, 1, 450, 310,  true, P::EpqNone},
    {                "gl_FragSizeEXT",              V::EbvFragSizeEXT,   B::EbtInt, 2, 450, 310,  true, P::EpqNone},
    {             "gl_FragmentSizeNV",           V::EbvFragmentSizeNV,   B::EbtInt, 2, 450, 320,  true, P::EpqNone},
    {      "gl_InvocationsPerPixelNV",    V::EbvInvocationsPerPixelNV,   B::EbtInt, 1, 450, 320,  true, P::EpqNone},
    {             "gl_ShadingRateEXT",           V::EbvShadingRateKHR,   B::EbtInt, 1, 450, 310,  true, P::EpqHigh},
};
// clang-format on

static_assert([] {
    for (unsigned i = 1; i < std::size(kFragmentInputs); ++i) {
        if (kFragmentInputs[i - 1].name_ >= kFragmentInputs[i].name_) {
            return false;
        }
    }
    return true;
}());

}

/**
 * @brief Applies the type of an available extended fragment input.
 * @param symbol Unbound identifier in a fragment shader.
 */
void ParserState::ResolveExtendedFragmentInput(IrSymbol& symbol) const noexcept {
    const auto  name  = std::string_view(symbol.name_);
    const auto* entry = std::lower_bound(
        std::begin(kFragmentInputs),
        std::end(kFragmentInputs),
        name,
        [](const FragmentBuiltin& input, std::string_view spelling) {
            return input.name_ < spelling;
        });
    if (entry == std::end(kFragmentInputs) || entry->name_ != name) {
        return;
    }

    const auto minimum = essl_ ? entry->essl_ : entry->glsl_;
    if (minimum == 0 || language_version_ < static_cast<int>(minimum)) {
        return;
    }

    auto& type                 = symbol.type_;
    type.basic_type_           = entry->basic_;
    type.vector_size_          = entry->width_;
    type.qualifier_.storage_   = IrStorageQualifier::EvqVaryingIn;
    type.qualifier_.built_in_  = entry->builtin_;
    type.qualifier_.flat_      = entry->flat_;
    type.qualifier_.precision_ = essl_ ? entry->precision_ : P::EpqNone;
    symbol.id_                 = -1 - static_cast<long long>(entry->builtin_);
}

}
