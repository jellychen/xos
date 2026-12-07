/**
 * @file workflow-tests.cc
 * @brief Exercises loading scripts and working with mutable and constructed objects from C++.
 */

#include <components/interpreter/interpreter.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>

namespace XOS::Interpreter::Test {
namespace {

namespace fs = std::filesystem;

/**
 * @brief Owns a private directory for scripts created by the workflow test.
 */
class ScriptFixture final {
public:

    /**
     * @brief Create a unique directory under the test runner's temporary directory.
     */
    ScriptFixture() {
        std::random_device entropy;
        root_ = fs::temp_directory_path() / ("interpreter-scripts-" + std::to_string(entropy()) +
                                             "-" + std::to_string(entropy()));
        if (!fs::create_directory(root_)) {
            throw std::runtime_error("could not create script fixture directory");
        }
    }

    /**
     * @brief Clean up the files owned by this test.
     */
    ~ScriptFixture() {
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }

    /**
     * @brief Write a script for the host to load through its native path.
     * @param name Filename inside the fixture directory.
     * @param source UTF-8 source bytes.
     * @return Full path to the fixture file.
     */
    fs::path Write(const fs::path& name, std::string_view source) const {
        const auto    path = root_ / name;
        std::ofstream file(path, std::ios::binary);
        file.write(source.data(), static_cast<std::streamsize>(source.size()));
        file.close();
        if (!file) {
            throw std::runtime_error("could not write script fixture");
        }
        return path;
    }

private:

    /**
     * @brief Directory exclusively created for this test instance.
     */
    fs::path root_;
};

/**
 * @brief Report a failed workflow assertion.
 * @param condition Expected invariant.
 * @param message Diagnostic for the test runner.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verify file loading, typed completion values and source-location diagnostics.
 * @param js Interpreter on which to execute the fixtures.
 */
void CheckFiles(Interpreter& js) {
    /**
     * @brief A native path with non-ASCII characters and a script with persistent state.
     */
    ScriptFixture fixture;
    const auto    script = fixture.Write(u8"\u811a\u672c.js", R"JS(
        globalThis.fileRuns = (globalThis.fileRuns ?? 0) + 1;
        globalThis.twice = value => value * 2;
        globalThis.fileRuns;
    )JS");
    js.RunFile(script);
    Check(
        js.Call<int>("twice", 21) == 42 && js.EvaluateFile<int>(script) == 2,
        "file execution lost state or the typed result");

    const auto empty = fixture.Write("empty.js", "");
    Check(js.EvaluateFile(empty).GetType() == Val::Type::NULL_VALUE, "empty script was rejected");
    const auto broken = fixture.Write("broken.js", "\nthrow new Error('file failure');\n");
    try {
        js.RunFile(broken);
        throw std::logic_error("throwing script succeeded");
    } catch (const std::runtime_error& error) {
        const std::string_view text(error.what());
        Check(
            text.find("broken.js:2") != text.npos && text.find("file failure") != text.npos,
            "script error lost its file name or line");
    }
    for (const auto& path : {script.parent_path(), script.parent_path() / "missing.js"}) {
        try {
            js.RunFile(path);
            throw std::logic_error("invalid script path succeeded");
        } catch (const fs::filesystem_error&) {
        }
    }
}

/**
 * @brief Verify assignment, object identity and constructor semantics.
 * @param js Interpreter used to exercise the normal host API.
 */
void CheckObjects(Interpreter& js) {
    /**
     * @brief Writable object with a native method and a retained child object.
     */
    auto state  = js.NewObject({
        {"width",                         640},
        {"twice", [](int n) { return n * 2; }}
    });
    auto parent = js.NewObject({
        {"state", state}
    });
    js.Set("parent", parent).Bind("constant", 3);
    js.Run(R"JS(
        globalThis.Box = class { constructor(value) { this.value = value; } };
        Object.defineProperty(parent.state, 'setWidth', {
            set(value) { this.width = value + 1; },
        });
        Reflect.set = () => false;
    )JS");
    state.Set("setWidth", 799).Set("label", "panel");
    Check(
        state.CallMethod<int>("twice", 21) == 42 &&
            js.Evaluate<bool>("parent.state.width === 800 && parent.state.label === 'panel'"),
        "assignment did not preserve setter or object identity semantics");

    const auto direct   = js.New("Box", state);
    const auto retained = js.Get<Object>("Box").New(parent);
    js.Set("direct", direct).Set("retained", retained);
    Check(
        js.Evaluate<bool>(
            "direct instanceof Box && direct.value === parent.state && retained.value === parent"),
        "construction lost its prototype or argument identity");

    try {
        js.Set("constant", 4);
        throw std::logic_error("read-only global assignment succeeded");
    } catch (const std::runtime_error&) {
        Check(js.Get<int>("constant") == 3, "assignment changed a binding declared read-only");
    }
    auto proxy = js.Evaluate<Object>("new Proxy({}, {set() { return false; }})");
    try {
        proxy.Set("x", 1);
        throw std::logic_error("rejected proxy assignment succeeded");
    } catch (const std::runtime_error&) {
    }
    try {
        static_cast<void>(js.Get<Object>("twice").New(2));
        throw std::logic_error("an arrow function was treated as a constructor");
    } catch (const std::runtime_error& error) {
        Check(
            std::string_view(error.what()).find("not a constructor") != std::string_view::npos,
            "non-constructor failed with an unrelated error");
    }
}

}  // namespace

/**
 * @brief Exercise the file and object workflow end to end in an ordinary interpreter.
 */
void CheckHostWorkflow() {
    Interpreter js;
    CheckFiles(js);
    CheckObjects(js);
    js.Run("const cycle = {}; cycle.self = cycle; cycle;");
}

}  // namespace XOS::Interpreter::Test
