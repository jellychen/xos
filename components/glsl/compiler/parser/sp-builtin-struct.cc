/**
 * @file sp-builtin-struct.cc
 * @brief Defines built-in structure identities and the uniforms that use them.
 */

#include "sp-state.h"
#include <algorithm>
#include <initializer_list>
#include <iterator>

namespace GLSL {

namespace {

using B = IrBasicType;

/**
 * @brief Names a structure and its ordered scalar or vector fields.
 */
struct BuiltinStructure {
    /**
     * @brief Immutable name shared by the type nodes in all parses.
     */
    std::string name_;

    /**
     * @brief Common field component type.
     */
    B component_;

    /**
     * @brief Field names and lane counts in declaration order.
     */
    std::initializer_list<std::pair<std::string, unsigned>> fields_;
};

/**
 * @brief Shader types supplied by the compatibility profile and supported extensions.
 */
const BuiltinStructure kStructures[] = {
    { "gl_DepthRangeParameters",B::EbtFloat,                         {{"near", 1}, {"far", 1}, {"diff", 1}}                                             },
    {        "gl_FogParameters",
     B::EbtFloat,
     {{"color", 4}, {"density", 1}, {"start", 1}, {"end", 1}, {"scale", 1}}                                              },
    { "gl_LightModelParameters", B::EbtFloat,                                                            {{"ambient", 4}}},
    {   "gl_LightModelProducts", B::EbtFloat,                                                         {{"sceneColor", 4}}},
    {        "gl_LightProducts", B::EbtFloat,                           {{"ambient", 4}, {"diffuse", 4}, {"specular", 4}}},
    {"gl_LightSourceParameters",
     B::EbtFloat,
     {{"ambient", 4},
     {"diffuse", 4},
     {"specular", 4},
     {"position", 4},
     {"halfVector", 4},
     {"spotDirection", 3},
     {"spotExponent", 1},
     {"spotCutoff", 1},
     {"spotCosCutoff", 1},
     {"constantAttenuation", 1},
     {"linearAttenuation", 1},
     {"quadraticAttenuation", 1}}                                                                                        },
    {   "gl_MaterialParameters",
     B::EbtFloat,
     {{"emission", 4}, {"ambient", 4}, {"diffuse", 4}, {"specular", 4}, {"shininess", 1}}                                },
    {      "gl_PointParameters",
     B::EbtFloat,
     {{"size", 1},
     {"sizeMin", 1},
     {"sizeMax", 1},
     {"fadeThresholdSize", 1},
     {"distanceConstantAttenuation", 1},
     {"distanceLinearAttenuation", 1},
     {"distanceQuadraticAttenuation", 1}}                                                                                },
    { "gl_TextureFootprint2DNV",
     B::EbtUint,
     {{"anchor", 2}, {"offset", 2}, {"mask", 2}, {"lod", 1}, {"granularity", 1}}                                         },
    { "gl_TextureFootprint3DNV",
     B::EbtUint,
     {{"anchor", 3}, {"offset", 3}, {"mask", 2}, {"lod", 1}, {"granularity", 1}}                                         },
};

/**
 * @brief Finds the immutable description of a named built-in type.
 * @param name Exact source spelling.
 * @return Description, or null for another name.
 */
const BuiltinStructure* FindStructure(std::string_view name) noexcept {
    if (name.substr(0, 3) != "gl_") {
        return nullptr;
    }
    const auto* found = std::lower_bound(
        std::begin(kStructures),
        std::end(kStructures),
        name,
        [](const BuiltinStructure& structure, std::string_view spelling) {
            return std::string_view(structure.name_) < spelling;
        });
    return found != std::end(kStructures) && found->name_ == name ? found : nullptr;
}

}

/**
 * @brief Creates the shared fields for a built-in type in the current arena.
 * @param name Exact structure spelling.
 * @return Materialized type, or null if the source name does not name a built-in structure.
 */
const IrType* ParserState::BuiltinStruct(std::string_view name) {
    static_assert(std::size(kStructures) == kBuiltinStructCount);
    const auto* description = FindStructure(name);
    if (description == nullptr) {
        return nullptr;
    }

    auto*& type = builtin_structs_[description - kStructures];
    if (type == nullptr) {
        auto* fields = arena_.Make<std::pmr::vector<IrTypeLocation>>(arena_.Resource());
        fields->reserve(description->fields_.size());
        for (const auto& [field_name, width] : description->fields_) {
            auto* field                = arena_.Make<IrType>();
            field->basic_type_         = description->component_;
            field->vector_size_        = width;
            field->field_name_         = &field_name;
            field->qualifier_.storage_ = IrStorageQualifier::EvqGlobal;
            if (essl_ && name == "gl_DepthRangeParameters") {
                field->qualifier_.precision_ = IrPrecisionQualifier::EpqHigh;
            }
            fields->push_back({field, {}});
        }

        type              = arena_.Make<IrType>();
        type->basic_type_ = B::EbtStruct;
        type->type_name_  = &description->name_;
        type->structure_  = fields;
    }
    return type;
}

/**
 * @brief Resolves window-space and fixed-function state uniforms to their shared record types.
 * @param symbol Source reference with no corresponding declaration.
 * @return Whether a built-in uniform with the requested spelling exists.
 */
bool ParserState::ResolveBuiltinStructUniform(IrSymbol& symbol) {
    using Q                                                            = IrStorageQualifier;
    constexpr std::pair<std::string_view, std::string_view> uniforms[] = {
        { "gl_BackLightModelProduct",    "gl_LightModelProducts"},
        {      "gl_BackLightProduct",         "gl_LightProducts"},
        {          "gl_BackMaterial",    "gl_MaterialParameters"},
        {            "gl_DepthRange",  "gl_DepthRangeParameters"},
        {                   "gl_Fog",         "gl_FogParameters"},
        {"gl_FrontLightModelProduct",    "gl_LightModelProducts"},
        {     "gl_FrontLightProduct",         "gl_LightProducts"},
        {         "gl_FrontMaterial",    "gl_MaterialParameters"},
        {            "gl_LightModel",  "gl_LightModelParameters"},
        {           "gl_LightSource", "gl_LightSourceParameters"},
        {           "gl_NormalScale",                         ""},
        {                 "gl_Point",       "gl_PointParameters"},
    };
    const auto  name    = std::string_view(symbol.name_);
    const auto* uniform = std::lower_bound(
        std::begin(uniforms),
        std::end(uniforms),
        name,
        [](const auto& entry, std::string_view spelling) { return entry.first < spelling; });
    if (uniform == std::end(uniforms) || uniform->first != name ||
        (!legacy_desktop_ && name != "gl_DepthRange")) {
        return false;
    }

    if (uniform->second.empty()) {
        symbol.type_.basic_type_ = B::EbtFloat;
    } else {
        symbol.type_ = *BuiltinStruct(uniform->second);
    }
    if (uniform->second == "gl_LightProducts" || name == "gl_LightSource") {
        if (light_array_ == nullptr) {
            light_array_ = MakeBuiltinArray(static_cast<unsigned>(ResourceValue("gl_MaxLights")));
        }
        symbol.type_.array_sizes_ = light_array_;
    }
    symbol.type_.qualifier_.storage_ = Q::EvqUniform;
    symbol.id_ = name == "gl_DepthRange" ? -8192 : -16384 - (uniform - std::begin(uniforms));
    return true;
}

/**
 * @brief Checks a type position for a recognized built-in structure name.
 * @param name Spelling of the candidate identifier.
 * @return Whether a description exists for the name.
 */
bool ParserState::IsBuiltinStruct(std::string_view name) noexcept {
    return FindStructure(name) != nullptr;
}

}
