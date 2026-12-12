/**
 * @file interface-spec.cc
 * @brief Validates XCOM's JSON schema before any generated files are touched.
 */

#include "interface-spec.h"

#include "tool-files.h"
#include "../supports.h"
#include "common/json/codec.h"

#include <algorithm>
#include <initializer_list>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace XOS::Xcom::Tools {

namespace {

/**
 * @brief Verify that an object has exactly its documented members.
 * @param value Parsed JSON value.
 * @param fields Required property names.
 * @param label Record name used in errors.
 */
void RequireFields(
    const Common::Value&                    value,
    std::initializer_list<std::string_view> fields,
    std::string_view                        label) {
    const auto* object = value.GetObject();
    if (!object || object->entries_.size() != fields.size() ||
        !std::ranges::all_of(fields, [&](auto field) { return value.Find(field) != nullptr; })) {
        std::string expected;
        for (const auto field : fields) {
            if (!expected.empty()) {
                expected += ", ";
            }
            expected += field;
        }
        throw std::runtime_error(std::string(label) + " requires exactly " + expected);
    }
}

/**
 * @brief Borrow a required string property.
 * @param record Validated record containing the key.
 * @param field Property expected to be text.
 * @return Text owned by the record.
 */
[[nodiscard]] const std::string& RequireText(const Common::Value& record, std::string_view field) {
    const auto* value = record.FindScalar<std::string>(field);
    if (!value) {
        throw std::runtime_error(std::string(field) + " must be a string");
    }
    return *value;
}

/**
 * @brief Borrow an ordered array property from a validated record.
 * @param record Validated record containing the key.
 * @param field Property expected to be an array.
 * @return Array owned by the record.
 */
[[nodiscard]] const Common::Value::Array& RequireArray(
    const Common::Value& record,
    std::string_view     field) {
    const auto* value = record.Find(field)->GetArray();
    if (!value) {
        throw std::runtime_error(std::string(field) + " must be an array");
    }
    return *value;
}

/**
 * @brief Validate an ASCII identifier with a fixed initial case.
 * @param name Candidate name.
 * @param highInitial True for PascalCase, false for lower camel case.
 * @return True when the name matches the IDL identifier grammar.
 */
[[nodiscard]] bool IsName(std::string_view name, bool highInitial) {
    const auto first = highInitial ? 'A' : 'a';
    const auto last  = highInitial ? 'Z' : 'z';
    return !name.empty() && name.front() >= first && name.front() <= last &&
           std::ranges::all_of(name.substr(1), [](const auto character) {
               return (character >= 'A' && character <= 'Z') ||
                      (character >= 'a' && character <= 'z') ||
                      (character >= '0' && character <= '9');
           });
}

/**
 * @brief Validate every qualifier in a namespace without allocating tokens.
 * @param scope Complete double-colon-separated namespace.
 */
void CheckNamespace(std::string_view scope) {
    for (;;) {
        const auto separator = scope.find("::");
        if (!IsName(scope.substr(0, separator), true)) {
            throw std::runtime_error("namespace must contain PascalCase names separated by ::");
        }
        if (separator == std::string_view::npos) {
            return;
        }
        scope.remove_prefix(separator + 2);
    }
}

/**
 * @brief Translate a validated IDL spelling to its type at the C ABI boundary.
 * @param text Scalar spelling with an optional const pointer qualifier.
 * @param isReturn True for a method result, allowing a plain void result.
 * @return C type spelling.
 */
[[nodiscard]] std::string AbiType(std::string_view text, bool isReturn) {
    constexpr std::pair<std::string_view, std::string_view> kTypes[]{
        {     "void",          "void"},
        {     "char",          "char"},
        {   "status",    "XComStatus"},
        {       "id",        "XComId"},
        {"interface", "XComInterface"},
        {       "i8",        "int8_t"},
        {      "i16",       "int16_t"},
        {      "i32",       "int32_t"},
        {      "i64",       "int64_t"},
        {       "u8",       "uint8_t"},
        {      "u16",      "uint16_t"},
        {      "u32",      "uint32_t"},
        {      "u64",      "uint64_t"},
        {      "f32",         "float"},
        {      "f64",        "double"},
    };
    const auto original = text;
    const bool isConst  = text.starts_with("const ");
    const bool pointer  = text.ends_with('*');
    if (isConst) {
        text.remove_prefix(6);
    }
    if (pointer) {
        text.remove_suffix(1);
    }
    for (const auto& [idl, native] : kTypes) {
        if (text == idl) {
            if (!pointer && (isConst || idl == "char" || idl == "id" || idl == "interface" ||
                             (!isReturn && idl == "void"))) {
                break;
            }
            return (isConst ? "const " : "") + std::string(native) + (pointer ? "*" : "");
        }
    }
    throw std::runtime_error("unsupported ABI type '" + std::string(original) + "'");
}

/**
 * @brief Convert a validated method name to a native ABI table member.
 * @param name Nonempty PascalCase method name.
 * @return Lowercase name with underscores, including the member suffix.
 */
[[nodiscard]] std::string FieldName(std::string_view name) {
    std::string field(1, static_cast<char>(name.front() + ('a' - 'A')));
    for (const auto character : name.substr(1)) {
        if (character >= 'A' && character <= 'Z') {
            field += '_';
            field += static_cast<char>(character + ('a' - 'A'));
        } else {
            field += character;
        }
    }
    return field + '_';
}

}  // namespace

/**
 * @brief Parse one document and validate all input before returning the interface.
 * @param source File containing the interface definition.
 * @return Validated names, UUID and method order.
 */
InterfaceSpec ReadSpec(const std::filesystem::path& source) {
    const auto parsed = Common::ParseJson(ReadText(source));
    if (!parsed) {
        const auto& error = parsed.GetError();
        throw std::runtime_error(
            PathText(source) + ":" + std::to_string(error.offset_) + ": " +
            std::string(error.message_));
    }

    const auto& root = parsed.GetValue();
    RequireFields(root, {"namespace", "name", "iid", "methods"}, "interface");
    const auto& scope = RequireText(root, "namespace");
    const auto& name  = RequireText(root, "name");
    CheckNamespace(scope);
    if (!IsName(name, true) || name == "Methods" || name == "VTable") {
        throw std::runtime_error("invalid interface name '" + name + "'");
    }
    const auto id = ParseId(RequireText(root, "iid"));
    if (!id || *id == Id{} || *id == GetIid<Supports>()) {
        throw std::runtime_error("iid must be a canonical, nonreserved UUID");
    }

    InterfaceSpec                   spec{scope, name, *id, {}};
    std::unordered_set<std::string> methods{
        "Base",
        "Bind",
        "Create",
        "Invoke",
        "Methods",
        "Operations",
        "QueryInterface",
        "VTable",
        name};
    for (const auto& value : RequireArray(root, "methods")) {
        RequireFields(value, {"name", "returns", "params"}, "method");
        const auto& method = RequireText(value, "name");
        if (!IsName(method, true) || !methods.emplace(method).second) {
            throw std::runtime_error("invalid, duplicate or reserved method name '" + method + "'");
        }
        Method declaration{
            method, FieldName(method), AbiType(RequireText(value, "returns"), true), {}};
        std::unordered_set<std::string> parameters;
        for (const auto& parameter : RequireArray(value, "params")) {
            RequireFields(parameter, {"name", "type"}, "parameter");
            const auto& argument = RequireText(parameter, "name");
            if (!IsName(argument, false) || !parameters.emplace(argument).second) {
                throw std::runtime_error(
                    method + " has invalid or duplicate parameter '" + argument + "'");
            }
            auto nativeName = "arg" + argument;
            nativeName[3]   = static_cast<char>(nativeName[3] - ('a' - 'A'));
            declaration.parameters_.push_back({
                AbiType(RequireText(parameter, "type"), false),
                std::move(nativeName),
            });
        }
        spec.methods_.emplace_back(std::move(declaration));
    }
    return spec;
}

}  // namespace XOS::Xcom::Tools
