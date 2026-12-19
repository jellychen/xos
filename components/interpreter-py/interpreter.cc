/**
 * @file interpreter.cc
 * @brief Implements namespace creation, import, compilation and script execution.
 */

#include "interpreter.h"

#include <Python.h>

#include <fstream>

namespace XOS::Python {
namespace {

/**
 * @brief Reject names that would become empty or truncated at a C string boundary.
 * @param name Borrowed Python name.
 * @throws std::invalid_argument For empty names or embedded nulls.
 */
void ValidateName(std::string_view name) {
    if (name.empty() || name.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("invalid Python name");
    }
}

}

/**
 * @brief Create a private namespace in the process interpreter.
 * @throws std::exception On initialization failure.
 */
Interpreter::Interpreter() : globals_(NewGlobals()) {
}

/**
 * @brief Initialize standard global names without modifying the host's main module.
 * @return Retained namespace dictionary.
 * @throws std::exception If Python or dictionary initialization fails.
 */
Object Interpreter::NewGlobals() {
    const Lock lock;
    auto       globals = Detail::Dictionary();
    Detail::SetItem(globals.Get(), Detail::WriteText("__builtins__").Get(), PyEval_GetBuiltins());
    Detail::SetItem(
        globals.Get(), Detail::WriteText("__name__").Get(), Detail::WriteText("__main__").Get());
    return Object(std::move(globals));
}

/**
 * @brief Replace one global only after its entire conversion succeeds.
 * @param name Global name copied as Unicode.
 * @param value Temporary reference retained through insertion.
 * @throws std::exception For invalid names or Python failures.
 */
void Interpreter::Publish(std::string_view name, Detail::Owned value) {
    ValidateName(name);
    Detail::SetItem(Detail::Borrow(globals_), Detail::WriteText(name).Get(), value.Get());
}

/**
 * @brief Group native bindings in a module local to this namespace.
 * @param name Global module name.
 * @return Owned module also retained in the current globals.
 * @throws std::exception For invalid names or allocation failure.
 */
Object Interpreter::Module(std::string_view name) {
    ValidateName(name);
    const Lock lock;
    Object     module(Detail::Check(PyModule_New(std::string(name).c_str())));
    Bind(name, module);
    return module;
}

/**
 * @brief Import the exact requested module, including dotted submodules.
 * @param name Qualified module name.
 * @return Owned module reference.
 * @throws std::exception For invalid names or Python import errors.
 */
Object Interpreter::Import(std::string_view name) const {
    ValidateName(name);
    const Lock lock;
    return Object(Detail::Check(PyImport_Import(Detail::WriteText(name).Get())));
}

/**
 * @brief Compile and execute statements under one lock.
 * @param script UTF-8 code.
 * @param sourceName Diagnostic name.
 * @throws std::exception On compilation or execution failure.
 */
void Interpreter::Run(std::string_view script, std::string_view sourceName) const {
    const Lock lock;
    static_cast<void>(Execute(CompileSource(script, sourceName, false).Get()));
}

/**
 * @brief Read a regular script in binary mode without holding the interpreter lock.
 * @param path Path used both for reading and for tracebacks.
 * @throws std::exception For I/O errors or script failures.
 */
void Interpreter::RunFile(const std::filesystem::path& path) const {
    /*
     * Read directly into the final source buffer. Treat short reads as I/O failures.
     */
    std::ifstream input;
    input.exceptions(std::ios::failbit | std::ios::badbit);
    input.open(path, std::ios::binary | std::ios::ate);
    std::string source(static_cast<std::size_t>(input.tellg()), '\0');
    input.seekg(0);
    input.read(source.data(), static_cast<std::streamsize>(source.size()));

    /*
     * Use UTF-8 for filenames even on hosts with wide native paths.
     */
    const auto             name = path.u8string();
    const std::string_view fileName(reinterpret_cast<const char*>(name.data()), name.size());
    const Lock             lock;
    auto                   code = CompileSource(source, fileName, false);
    globals_.SetItem("__file__", fileName);
    static_cast<void>(Execute(code.Get()));
}

/**
 * @brief Compile a reusable script without evaluating it.
 * @param script UTF-8 source.
 * @param sourceName Diagnostic name.
 * @return Owned Python code object.
 * @throws std::exception For invalid source.
 */
Object Interpreter::Compile(std::string_view script, std::string_view sourceName) const {
    const Lock lock;
    return Object(CompileSource(script, sourceName, false));
}

/**
 * @brief Run an existing code object in this namespace.
 * @param code Previously compiled script.
 * @throws std::exception On an invalid code object or execution failure.
 */
void Interpreter::Run(const Object& code) const {
    const Lock lock;
    static_cast<void>(Execute(Detail::Borrow(code)));
}

/**
 * @brief Enforce the null-terminated compiler API without silently truncating input.
 * @param source Borrowed script or expression.
 * @param sourceName File name retained in Python tracebacks.
 * @param expression Select expression grammar when true.
 * @return Owned code object.
 * @throws std::exception On invalid input or compilation errors.
 */
Detail::Owned
Interpreter::CompileSource(std::string_view source, std::string_view sourceName, bool expression) {
    if (source.find('\0') != std::string_view::npos ||
        sourceName.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("null byte in Python source or filename");
    }
    return Detail::Check(Py_CompileString(
        std::string(source).c_str(),
        std::string(sourceName).c_str(),
        expression ? Py_eval_input : Py_file_input));
}

/**
 * @brief Run code with identical locals and globals so definitions persist across calls.
 * @param code Borrowed compiled script or expression.
 * @return Owned evaluation result.
 * @throws std::exception For invalid code or unhandled Python exceptions.
 */
Detail::Owned Interpreter::Execute(Detail::Handle code) const {
    if (!PyCode_Check(code)) {
        throw std::invalid_argument("expected compiled Python code");
    }

    /*
     * The older evaluator requires a typed code pointer.
     */
    auto globals = Detail::Borrow(globals_);
#if PY_VERSION_HEX >= 0x03020000
    return Detail::Check(PyEval_EvalCode(code, globals, globals));
#else
    return Detail::Check(PyEval_EvalCode(reinterpret_cast<PyCodeObject*>(code), globals, globals));
#endif
}

/**
 * @brief Request collection of unreachable reference cycles.
 * @return Number of collected objects.
 * @throws Error If collection fails.
 */
std::size_t Interpreter::CollectGarbage() const {
    const Lock lock;
    const auto count = PyGC_Collect();
    if (count < 0) {
        Detail::Raise();
    }
    return static_cast<std::size_t>(count);
}

}
