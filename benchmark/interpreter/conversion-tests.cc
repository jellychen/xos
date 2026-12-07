/**
 * @file conversion-tests.cc
 * @brief Verifies JSON and bidirectional conversion of native application records.
 */

#include <components/interpreter/interpreter.h>

#include <array>
#include <limits>
#include <stdexcept>

namespace XOS::Interpreter::Test {

/**
 * @brief Example native record mapped once for both directions of transfer.
 */
class Settings final {
public:

    /**
     * @brief Label shown by the application.
     */
    std::string label_;

    /**
     * @brief Dimensions transferred as a JavaScript array.
     */
    std::vector<int> sizes_;

    /**
     * @brief Optional descriptive text.
     */
    std::optional<std::string> note_;
};

}  // namespace XOS::Interpreter::Test

namespace XOS::Interpreter {

/**
 * @brief Selects the properties exposed for the example record.
 */
template <>
struct ValueConverter<Test::Settings> {
    /**
     * @brief Shared mapping for native input and output.
     * @return Property names and their C++ data members.
     */
    static constexpr auto Fields() noexcept {
        return std::tuple{
            Field("label", &Test::Settings::label_),
            Field("sizes", &Test::Settings::sizes_),
            Field("note", &Test::Settings::note_)};
    }
};

}  // namespace XOS::Interpreter

namespace XOS::Interpreter::Test {
namespace {

/**
 * @brief Fail a conversion check with a description of the mismatch.
 * @param condition Expected invariant.
 * @param message Diagnostic reported by the test runner.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verify that an input is rejected with the expected exception type.
 * @tparam E Exception expected from the conversion.
 * @param action Operation under test.
 * @param message Diagnostic if the conversion succeeds unexpectedly.
 */
template <class E, class F>
void CheckRejected(F action, const char* message) {
    try {
        action();
    } catch (const E&) {
        return;
    }
    throw std::runtime_error(message);
}

}  // namespace

/**
 * @brief Verify strict JSON parsing, native record mapping and V8 JSON serialization.
 */
void CheckJsonConversions() {
    /**
     * @brief JSON values that must survive conversion without an active interpreter.
     */
    const auto  data   = ParseJson(R"JSON({
        "data": [null, true, -9223372036854775808, 18446744073709551615, 1.5],
        "label": "a\u0000b", "repeat": 1, "repeat": 2
    })JSON");
    const auto* array  = data.Find("data");
    const auto* label  = data.Find("label");
    const auto* repeat = data.Find("repeat");
    Check(array && label && repeat, "JSON parser dropped an object property");
    const auto items = array->GetArray();
    Check(
        items.size() == 5 && items[0].GetType() == Val::Type::NULL_VALUE &&
            items[1].As<bool>() == true &&
            items[2].As<std::int64_t>() == std::numeric_limits<std::int64_t>::min() &&
            items[3].As<std::uint64_t>() == std::numeric_limits<std::uint64_t>::max() &&
            items[4].As<double>() == 1.5,
        "JSON parser changed native numeric or array values");
    Check(
        label->GetString() == std::string_view("a\0b", 3) && repeat->As<int>() == 2,
        "JSON parser lost escaped bytes or failed to use the last property value");
    for (const auto text : std::array<std::string_view, 7>{
             "",
             "{} []",
             "\"\xc0\x80\"",
             "18446744073709551616",
             "1e999",
             "1e-999",
             std::string_view("null\0true", 9)}) {
        CheckRejected<std::invalid_argument>(
            [&] { static_cast<void>(ParseJson(text)); }, "invalid JSON was accepted");
    }
    const auto tooDeep = std::string(65, '[') + std::string(65, ']');
    CheckRejected<std::invalid_argument>(
        [&] { static_cast<void>(ParseJson(tooDeep)); }, "JSON nesting limit was ignored");

    Interpreter js;
    const auto  original = ParseJson<Settings>(R"({"label":"panel","sizes":[10,20],"unused":1})");
    Check(
        !original.note_ && original.sizes_ == std::vector<int>{10, 20}, "JSON record did not map");
    CheckRejected<std::invalid_argument>(
        [] { static_cast<void>(ParseJson<Settings>(R"({"label":"panel"})")); },
        "missing required record field was accepted");

    /**
     * @brief Named and unnamed objects exercise typed property, parameter and result conversion.
     */
    const auto panel = js.ToObject(original);
    js.Bind("panel", panel).Bind("fromCpp", original).Bind("resize", [](Settings input) {
        input.sizes_.push_back(30);
        return input;
    });
    js.Evaluate<void>(R"JS(
        panel.label = 'changed';
        panel.note = 'saved';
        panel.self = panel;
        Object.defineProperty(panel, 'unmapped', {
            enumerable: true, get() { throw new Error('unmapped getter was read'); },
        });
        globalThis.readPanel = () => panel;
    )JS");
    const auto changed = panel.GetValue<Settings>();
    Check(
        changed.label_ == "changed" && changed.note_ == "saved" && original.label_ == "panel",
        "JavaScript edits did not round-trip as an independent native record");
    const auto resized = js.Call<Settings>("resize", panel);
    Check(
        resized.sizes_ == std::vector<int>{10, 20, 30} &&
            js.Get<Settings>("fromCpp").label_ == original.label_ &&
            js.Get<Settings>("panel").label_ == "changed" &&
            js.Call<Settings>("readPanel").note_ == "saved" &&
            js.Evaluate<Settings>("panel").note_ == "saved" &&
            js.Evaluate<std::optional<Settings>>("panel")->note_ == "saved" &&
            !js.Evaluate<std::optional<Settings>>("null"),
        "registered fields were not used by arguments, results and bindings");

    /**
     * @brief JSON export uses V8 semantics even if script replaces the global JSON object.
     */
    js.Evaluate<void>("globalThis.JSON = null;");
    const auto custom  = js.Evaluate<Object>(R"JS(({
        toJSON() { return {values: [, Infinity, undefined], skip: undefined, label: '\u70b9'}; }
    }))JS");
    const auto compact = custom.ToJson();
    const auto pretty  = custom.ToJson(2);
    Check(
        compact == "{\"values\":[null,null,null],\"label\":\"\xe7\x82\xb9\"}" &&
            pretty.starts_with("{\n  \"values\": [\n"),
        "JSON export did not use V8 serialization or indentation");
    Check(js.ToObject(ParseJson("[1,2]")).ToJson() == "[1,2]", "JSON array did not round-trip");
    CheckRejected<std::runtime_error>(
        [&] { static_cast<void>(js.ToObject(ParseJson("null"))); },
        "primitive created an object handle");
    for (const auto script :
         {"(() => {const value = {}; value.self = value; return value;})()",
          "({value: 1n})",
          "() => null",
          "({toJSON() { throw new Error('serialization failed'); }})"}) {
        const auto object = js.Evaluate<Object>(script);
        CheckRejected<std::runtime_error>(
            [&] { static_cast<void>(object.ToJson()); },
            "unsupported JavaScript JSON export succeeded");
    }
    Check(js.Evaluate<int>("40 + 2") == 42, "failed JSON export left a pending exception");
}

}  // namespace XOS::Interpreter::Test
