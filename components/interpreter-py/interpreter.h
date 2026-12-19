/**
 * @file interpreter.h
 * @brief Embeds Python with persistent globals and typed C++20 bindings.
 */

#ifndef COMPONENTS_INTERPRETER_PY_INTERPRETER_H
#define COMPONENTS_INTERPRETER_PY_INTERPRETER_H

#include "class.h"
#include "error.h"

#include <filesystem>
#include <vector>

namespace XOS::Python {

/**
 * @brief A persistent namespace in the process-wide Python main interpreter.
 * @details Construct one context per independent set of globals. Imports and builtins are
 *          shared. Calls are synchronous and internally locked. Keep captured host references
 *          alive for as long as Python may retain the corresponding binding.
 * @code
 * Interpreter py;
 * py.Bind("add", [](int a, int b) { return a + b; });
 * int answer = py.Evaluate<int>("add(20, 22)");
 * @endcode
 */
class Interpreter final {
public:

    /**
     * @brief Initialize Python if needed and create a fresh global dictionary.
     * @throws std::exception If initialization fails.
     */
    Interpreter();

    /**
     * @brief Unregister owned packages and release this namespace's references.
     * @details Existing Object handles remain valid. Destroy after concurrent calls finish.
     */
    ~Interpreter();

    /**
     * @brief Prevent accidental aliasing of a global dictionary.
     * @param other Existing context.
     */
    Interpreter(const Interpreter& other) = delete;

    /**
     * @brief Prevent replacing an active global dictionary.
     * @param other Existing context.
     * @return Unavailable assignment result.
     */
    Interpreter& operator=(const Interpreter& other) = delete;

    /**
     * @brief Bind data, an existing object, a free function or a capturing lambda.
     * @param name Global name copied by the interpreter.
     * @param value Data copied into Python or a callable retained until its last reference dies.
     * @return This context for chaining.
     * @throws std::exception For invalid data, an empty callable or a Python failure.
     */
    template <class T>
    Interpreter& Bind(std::string_view name, T&& value) {
        const Lock lock;
        Publish(name, Detail::Bind(name, std::forward<T>(value)));
        return *this;
    }

    /**
     * @brief Bind a callback with a strong Python receiver visible to the cycle collector.
     * @param name Global function name.
     * @param receiver Object passed as the callback's first argument on every invocation.
     * @param function Native operation with a concrete signature taking Object first.
     * @return This context for chaining.
     * @throws std::exception For invalid inputs or registration failure.
     */
    template <Detail::Callable F>
    Interpreter& Bind(std::string_view name, const Object& receiver, F&& function) {
        const Lock lock;
        auto       target = Detail::Bind(name, std::forward<F>(function));
        Publish(name, Detail::WithReceiver(target.Get(), Detail::Borrow(receiver)));
        return *this;
    }

    /**
     * @brief Install a direct entry point with a compile-time native call target.
     * @tparam Function Non-null free function pointer or captureless lambda.
     * @param name Global name copied into the function.
     * @return This context for chaining.
     * @throws std::exception On registration failure.
     */
    template <auto Function>
        requires Detail::Callable<decltype(Function)>
    Interpreter& Bind(std::string_view name) {
        const Lock lock;
        Publish(name, Detail::Bind<Function>(name));
        return *this;
    }

    /**
     * @brief Publish a native class with an in-place C++ constructor.
     * @tparam T Concrete class to expose.
     * @tparam Args Constructor parameters. Omit for a host-only non-default-constructible type.
     * @param name Global name of the new Python class.
     * @return Class handle for registering members and wrapping existing instances.
     * @throws std::exception On type creation failure.
     */
    template <class T, class... Args>
        requires(sizeof...(Args) == 0 || std::constructible_from<T, Args...>)
    Class<T> BindClass(std::string_view name) {
        const Lock lock;

        /*
         * Publish the completed type only after construction succeeds.
         */
        Class<T> type(name, std::type_identity<void(Args...)>{});
        Bind(name, type.type_);
        return type;
    }

    /**
     * @brief Create a native module object bound only in this context.
     * @param name UTF-8 global name.
     * @return Module on which Bind installs functions and constants.
     * @throws std::exception For invalid names or allocation failure.
     */
    [[nodiscard]] Object Module(std::string_view name);

    /**
     * @brief Create or reopen an importable package and its missing parent packages.
     * @param name Dotted Python identifiers, for example "host.geometry".
     * @return Package object supporting Bind and BindClass.
     * @throws std::exception For invalid names, conflicting modules or Python failures.
     * @details The process import cache exposes packages to all contexts until the creating
     *          context is destroyed. Existing modules and attributes are never replaced.
     */
    [[nodiscard]] Object Package(std::string_view name);

    /**
     * @brief Import a Python module using the runtime's standard import machinery.
     * @param name Qualified UTF-8 module name.
     * @return Module handle without assigning a global name.
     * @throws Error If import fails.
     */
    [[nodiscard]] Object Import(std::string_view name) const;

    /**
     * @brief Run UTF-8 statements in this context.
     * @param script Python source borrowed until compilation finishes.
     * @param sourceName File name displayed in tracebacks.
     * @throws std::exception For invalid source or a Python exception.
     */
    void Run(std::string_view script, std::string_view sourceName = "<script>") const;

    /**
     * @brief Read a script file, setting __file__ and using its path for diagnostics.
     * @param path Native file path.
     * @throws std::exception For I/O, compilation or execution failure.
     */
    void RunFile(const std::filesystem::path& path) const;

    /**
     * @brief Evaluate a UTF-8 expression in the persistent namespace.
     * @param expression Python expression.
     * @param sourceName File name displayed in tracebacks.
     * @return Converted result or a retained object by default.
     * @throws std::exception For source, execution or conversion failure.
     */
    template <class T = Object>
    T Evaluate(std::string_view expression, std::string_view sourceName = "<expression>") const {
        const Lock lock;
        return Object::Result<T>(Execute(CompileSource(expression, sourceName, true).Get()));
    }

    /**
     * @brief Compile statements once for repeated execution with Run.
     * @param script UTF-8 Python source.
     * @param sourceName File name displayed in tracebacks.
     * @return Retained code object.
     * @throws std::exception For invalid source.
     */
    [[nodiscard]] Object Compile(std::string_view script, std::string_view sourceName = "<script>")
        const;

    /**
     * @brief Execute a previously compiled script with this context's globals.
     * @param code Retained code object produced by Compile.
     * @throws std::exception On invalid code or execution failure.
     */
    void Run(const Object& code) const;

    /**
     * @brief Read a global by name.
     * @param name UTF-8 global name.
     * @return Checked host value or retained Object.
     * @throws std::exception If the global is missing or conversion fails.
     */
    template <class T = Object>
    [[nodiscard]] T Get(std::string_view name) const {
        return globals_.Item<T>(name);
    }

    /**
     * @brief Resolve and call a global Python function or class.
     * @param name UTF-8 global name.
     * @param args Positional inputs.
     * @return Converted value, retained object or nothing for void.
     * @throws std::exception On lookup, invocation or conversion failure.
     */
    template <class T = Object, class... Args>
    T Call(std::string_view name, Args&&... args) const {
        const Lock lock;
        return Get(name).CallLocked<T>(lock, std::forward<Args>(args)...);
    }

    /**
     * @brief Resolve a callable once and retain it independently of later global writes.
     * @param name UTF-8 global name.
     * @return Typed C++ callable owning the Python target.
     * @throws std::exception If the global is missing or not callable.
     */
    template <class T = Object>
    [[nodiscard]] auto GetFunction(std::string_view name) const {
        /*
         * Validate at lookup time so the hot path only performs the actual call.
         */
        auto target = Get(name);
        if (!target.IsCallable()) {
            throw std::invalid_argument("Python global is not callable");
        }
        return [target = std::move(target)](auto&&... args) {
            return target.Call<T>(std::forward<decltype(args)>(args)...);
        };
    }

    /**
     * @brief Collect unreachable Python cycles in the shared interpreter.
     * @return Number of objects reported by the Python collector.
     * @throws Error On collection failure.
     */
    std::size_t CollectGarbage() const;

private:

    /**
     * @brief Create a global dictionary containing the standard builtins and module name.
     * @return Owned dictionary.
     * @throws std::exception On runtime or namespace initialization failure.
     */
    [[nodiscard]] static Object NewGlobals();

    /**
     * @brief Assign a previously converted binding under the existing lock.
     * @param name UTF-8 global name.
     * @param value Converted value transferred for publication.
     * @throws std::exception For invalid names or assignment failures.
     */
    void Publish(std::string_view name, Detail::Owned value);

    /**
     * @brief Compile a script or expression under the existing lock.
     * @param source Borrowed source text.
     * @param sourceName Diagnostic file name.
     * @param expression True to require a single expression.
     * @return Owned code object.
     * @throws std::exception For invalid source or compilation errors.
     */
    [[nodiscard]] static Detail::Owned
    CompileSource(std::string_view source, std::string_view sourceName, bool expression);

    /**
     * @brief Evaluate validated code under the existing lock.
     * @param code Borrowed Python code object.
     * @return Owned result, including None for scripts.
     * @throws std::exception If execution fails.
     */
    [[nodiscard]] Detail::Owned Execute(Detail::Handle code) const;

    /**
     * @brief Persistent globals retained independently of other contexts.
     */
    Object globals_;

    /**
     * @brief Strong package references in parent-first order for identity-checked cleanup.
     */
    std::vector<std::pair<std::string, Object>> packages_;
};

}

#endif
