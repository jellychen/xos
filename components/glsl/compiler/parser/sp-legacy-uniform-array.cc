/**
 * @file sp-legacy-uniform-array.cc
 * @brief Resolves implementation-sized uniform arrays in the GLSL compatibility profile.
 */

#include "sp-state.h"
#include <algorithm>
#include <iterator>

namespace GLSL {

namespace {

/**
 * @brief Describes a compatibility-profile uniform and the resource sizing its array.
 */
struct LegacyUniformArray {
    /**
     * @brief Exact source spelling.
     */
    std::string_view name_;

    /**
     * @brief Index of the resource shared by arrays with this extent.
     */
    unsigned resource_;

    /**
     * @brief Whether elements are mat4 values instead of vec4 values.
     */
    bool matrix_;
};

constexpr LegacyUniformArray kArrays[] = {
    {                    "gl_ClipPlane", 2, false},
    {                    "gl_EyePlaneQ", 0, false},
    {                    "gl_EyePlaneR", 0, false},
    {                    "gl_EyePlaneS", 0, false},
    {                    "gl_EyePlaneT", 0, false},
    {                 "gl_ObjectPlaneQ", 0, false},
    {                 "gl_ObjectPlaneR", 0, false},
    {                 "gl_ObjectPlaneS", 0, false},
    {                 "gl_ObjectPlaneT", 0, false},
    {              "gl_TextureEnvColor", 1, false},
    {                "gl_TextureMatrix", 0,  true},
    {         "gl_TextureMatrixInverse", 0,  true},
    {"gl_TextureMatrixInverseTranspose", 0,  true},
    {       "gl_TextureMatrixTranspose", 0,  true},
};

constexpr std::string_view kResources[] = {
    "gl_MaxTextureCoords",
    "gl_MaxTextureImageUnits",
    "gl_MaxClipPlanes",
};

}

/**
 * @brief Assigns a matrix or vector uniform type with the current resource extent.
 * @param symbol Unbound source reference.
 * @return Whether the name is one of the supported legacy uniform arrays.
 */
bool ParserState::ResolveLegacyUniformArray(IrSymbol& symbol) {
    const auto  name  = std::string_view(symbol.name_);
    const auto* entry = std::lower_bound(
        std::begin(kArrays),
        std::end(kArrays),
        name,
        [](const LegacyUniformArray& array, std::string_view spelling) {
            return array.name_ < spelling;
        });
    if (entry == std::end(kArrays) || entry->name_ != name) {
        return false;
    }

    auto*& sizes = legacy_uniform_arrays_[entry->resource_];
    if (sizes == nullptr) {
        sizes =
            MakeBuiltinArray(static_cast<unsigned>(ResourceValue(kResources[entry->resource_])));
    }

    auto& type               = symbol.type_;
    type.basic_type_         = IrBasicType::EbtFloat;
    type.qualifier_.storage_ = IrStorageQualifier::EvqUniform;
    type.array_sizes_        = sizes;
    if (entry->matrix_) {
        type.vector_size_ = 0;
        type.matrix_cols_ = type.matrix_rows_ = 4;
    } else {
        type.vector_size_ = 4;
    }
    symbol.id_ = -12288 - (entry - kArrays);
    return true;
}

}
