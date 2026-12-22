/**
 * @file interpreter.h
 * @brief Provides a JavaScript interpreter with typed C++ bindings.
 */

#ifndef COMPONENTS_INTERPRETER_INTERPRETER_H
#define COMPONENTS_INTERPRETER_INTERPRETER_H

#if defined(XOS_INTERPRETER_HAS_V8) && !XOS_INTERPRETER_HAS_V8 && \
    (!defined(XOS_INTERPRETER_HAS_QUICKJS) || !XOS_INTERPRETER_HAS_QUICKJS)
#include "unsupported/interpreter.h"
#else

/**
 * @brief This header exposes the executable interpreter API.
 */
#define XOS_INTERPRETER_AVAILABLE 1

#include "system-support.h"
#include "class.h"
#include "json.h"
#include "memory-stats.h"
#include "object.h"
#include "script-exception.h"

#include <filesystem>
#include <functional>
#include <initializer_list>
#include <optional>
#include <span>
#include <vector>

namespace XOS::Interpreter {

/**
 * @brief Serialized script produced by a compatible QuickJS build.
 */
using Bytecode = std::vector<std::byte>;

namespace Detail {

class Runtime;

}  // namespace Detail

/**
 * @brief Owns a persistent JavaScript global environment on a private or shared heap.
 * @details Construct each interpreter on the thread that will use and destroy it. Different
 *          interpreters may run on different threads. Calls and native callbacks are synchronous.
 */
class Interpreter final {
public:

    /**
     * @brief Receives owned diagnostics by reference for the duration of the notification.
     */
    using ExceptionHandler = std::function<void(const ScriptException&)>;

    /**
     * @brief Start an isolated JavaScript environment.
     * @throws std::runtime_error If the runtime or context cannot be initialized.
     */
    Interpreter();

    /**
     * @brief Query the library's compile-time selection without creating an instance.
     * @return Linked backend or Backend::UNSUPPORTED in an inactive build.
     */
    [[nodiscard]] static Backend GetBackend() noexcept {
        return XOS::Interpreter::GetBackend();
    }

    /**
     * @brief Query script bytecode support without initializing the interpreter.
     * @return True when compilation, loading and execution are all available.
     */
    [[nodiscard]] static bool SupportsBytecode() noexcept {
        return XOS::Interpreter::SupportsBytecode();
    }

    /**
     * @brief Check support for reading and writing a JS buffer in place.
     * @return True when GetBuffer can pin a writable fixed-length ArrayBuffer.
     */
    [[nodiscard]] static bool SupportsBufferAccess() noexcept {
        return XOS::Interpreter::SupportsBufferAccess();
    }

    /**
     * @brief Check support for sharing host-owned ArrayBuffer memory without copying.
     * @return True when ShareBuffer can use fixed host memory in this build.
     */
    [[nodiscard]] static bool SupportsSharedBuffer() noexcept {
        return XOS::Interpreter::SupportsSharedBuffer();
    }

    /**
     * @brief Start a new global environment in this interpreter's runtime.
     * @details Siblings use the same thread and heap with independent globals, bindings and
     * handles.
     * @return New interpreter that can outlive this interpreter.
     */
    [[nodiscard]] Interpreter CreateContext() const;

    /**
     * @brief Release the JavaScript environment and its retained C++ bindings.
     */
    ~Interpreter();

    /**
     * @brief Trigger collection on the shared heap and drain completed native finalizers.
     * @details Calls JS_RunGC on QuickJS and LowMemoryNotification on V8.
     */
    void CollectGarbage();

    /**
     * @brief Inspect the current runtime's memory accounting and binding counts.
     * @return Per-interpreter snapshot, with memory quantities measured in bytes.
     */
    [[nodiscard]] MemoryStats GetMemoryStats() const;

    /**
     * @brief Observe JavaScript exceptions escaping synchronous host calls.
     * @details Runs on the owning thread before the C++ call throws. The handler may be replaced
     *          while it runs. Any C++ exception thrown by the handler leaves the original
     *          JavaScript diagnostic in place.
     * @param handler Callback retained by this context, or empty to remove it.
     * @return This interpreter for chaining.
     */
    Interpreter& SetExceptionHandler(ExceptionHandler handler);

    /**
     * @brief Prevent copying an interpreter.
     * @param other Interpreter that cannot be copied.
     */
    Interpreter(const Interpreter& other) = delete;

    /**
     * @brief Prevent assigning another interpreter.
     * @param other Interpreter that cannot be assigned.
     * @return Unavailable assignment result.
     */
    Interpreter& operator=(const Interpreter& other) = delete;

    /**
     * @brief Execute a UTF-8 script in this interpreter's persistent environment.
     * @param script Borrowed JavaScript source.
     * @param sourceName Borrowed name used in error diagnostics.
     * @return Owned completion value. JavaScript undefined is represented by null.
     * @throws std::runtime_error If compilation, execution or result conversion fails.
     */
    [[nodiscard]] Value Evaluate(std::string_view script, std::string_view sourceName = "<script>");

    /**
     * @brief Execute a script for its side effects.
     * @param script Borrowed UTF-8 source.
     * @param sourceName Borrowed name used in diagnostics and DevTools.
     */
    void Run(std::string_view script, std::string_view sourceName = "<script>") {
        Evaluate<void>(script, sourceName);
    }

    /**
     * @brief Run a script and select how its completion value is returned.
     * @tparam T Data type, Object, ArrayBuffer, a shared pointer to a registered class, or void.
     * @param script Borrowed JavaScript source.
     * @param sourceName Borrowed name used in errors.
     * @return Converted script result.
     */
    template <class T>
    T Evaluate(std::string_view script, std::string_view sourceName = "<script>") {
        return Detail::ReadScriptResult<T>(
            [&](bool copyResult) {
                return EvaluateValue(script, sourceName, copyResult, Detail::SelectFields<T>());
            },
            [&] { return EvaluateObject(script, sourceName); },
            [&](const void* nativeType) { return EvaluateNative(script, sourceName, nativeType); },
            [&] { return EvaluateBuffer(script, sourceName); });
    }

    /**
     * @brief Read and execute a UTF-8 script file using its path as the source name.
     * @tparam T Owned data type, Object to retain identity, or void to discard the result.
     * @param path Native filesystem path of a regular file.
     * @return Result selected by T.
     * @throws std::filesystem::filesystem_error If the file cannot be read.
     */
    template <class T = Value>
    T EvaluateFile(const std::filesystem::path& path) {
        const auto [script, sourceName] = ReadScriptFile(path);
        return Evaluate<T>(script, sourceName);
    }

    /**
     * @brief Execute a UTF-8 script file for its side effects.
     * @param path Native filesystem path of a regular file.
     */
    void RunFile(const std::filesystem::path& path) {
        EvaluateFile<void>(path);
    }

    /**
     * @brief Compile a global script without executing it.
     * @param script UTF-8 JavaScript source.
     * @param output Owned bytes replaced on success.
     * @param sourceName Name retained for runtime diagnostics.
     * @return SUPPORTED on success or UNSUPPORTED on V8.
     * @throws std::runtime_error For compilation or serialization errors.
     */
    [[nodiscard]] SystemSupport CompileBytecode(
        std::string_view script,
        Bytecode&        output,
        std::string_view sourceName = "<script>");

    /**
     * @brief Compile a source file and preserve its path for diagnostics.
     * @param path Native path of a UTF-8 script.
     * @param output Receives the compiled global script on success.
     * @return SUPPORTED on success or UNSUPPORTED on V8.
     * @throws std::runtime_error If reading or compilation fails.
     */
    [[nodiscard]] SystemSupport CompileBytecodeFile(
        const std::filesystem::path& path,
        Bytecode&                    output);

    /**
     * @brief Load a trusted, version-matched script into this context without running it.
     * @param bytes Bytecode borrowed for the duration of this call.
     * @param program Receives a callable script on success. Use program->Call<T>() to run it.
     * @return SUPPORTED on success or UNSUPPORTED on V8.
     * @throws std::runtime_error For invalid bytecode.
     */
    [[nodiscard]] SystemSupport LoadBytecode(
        std::span<const std::byte> bytes,
        std::optional<Object>&     program);

    /**
     * @brief Load trusted bytecode from a regular file for repeated calls in this context.
     * @param path Native path of the version-matched script binary.
     * @param program Receives the retained callable on success.
     * @return SUPPORTED on success or UNSUPPORTED on V8.
     * @throws std::runtime_error If reading or decoding fails.
     */
    [[nodiscard]] SystemSupport LoadBytecodeFile(
        const std::filesystem::path& path,
        std::optional<Object>&       program);

    /**
     * @brief Load and execute trusted bytecode in one operation.
     * @param bytes Serialized global script from the same QuickJS version.
     * @param result Optional output. Omitting it skips conversion of the completion value.
     * @return SUPPORTED on success or UNSUPPORTED on V8.
     * @throws std::runtime_error If decoding or execution fails.
     */
    [[nodiscard]] SystemSupport RunBytecode(
        std::span<const std::byte> bytes,
        Value*                     result = nullptr);

    /**
     * @brief Load and execute trusted bytecode from a regular file.
     * @param path Native path of the version-matched script binary.
     * @param result Optional output. Omit to execute only for side effects.
     * @return SUPPORTED on success or UNSUPPORTED on V8.
     * @throws std::runtime_error If reading, decoding or execution fails.
     */
    [[nodiscard]] SystemSupport RunBytecodeFile(
        const std::filesystem::path& path,
        Value*                       result = nullptr);

    /**
     * @brief Run a script with the requested result type using the original typed entry point.
     * @param script Borrowed JavaScript source.
     * @param sourceName Borrowed name used in errors.
     * @return Converted, retained or discarded result as specified by T.
     */
    template <class T>
    [[nodiscard]] T EvaluateAs(std::string_view script, std::string_view sourceName = "<script>") {
        return Evaluate<T>(script, sourceName);
    }

    /**
     * @brief Check a global name without reading the property or invoking its getter.
     * @param name Property name on globalThis.
     * @return True for an own property, including one whose value is undefined.
     * @throws std::runtime_error If the context cannot inspect the property.
     */
    [[nodiscard]] bool HasOwnGlobal(std::string_view name) const;

    /**
     * @brief Receives a method name and space-separated UTF-8 arguments on the owning thread.
     * @details Both views expire when the callback returns.
     */
    using LogSink = std::function<void(std::string_view, std::string_view)>;

    /**
     * @brief Install logging methods on a shallow copy of a global logging object.
     * @details Each method forwards the original arguments to the previous callable, if any,
     *          then sends one line to the sink and returns undefined. Install before scripts run.
     *          The global is read-only. Logging methods are writable, configurable and enumerable.
     * @param name Configurable global holding an ordinary object, or an unused global name.
     * @param methods Distinct method names copied during registration.
     * @param sink Nonempty callback retained by the installed methods.
     * @return This interpreter for chaining.
     * @throws std::invalid_argument If the name, method list, method name or sink is empty,
     *                               or a method name is repeated.
     * @throws std::runtime_error If the logging object cannot be published.
     */
    Interpreter& BindLogMethods(
        std::string_view                        name,
        std::initializer_list<std::string_view> methods,
        LogSink                                 sink);

    /**
     * @brief Read a property from globalThis.
     * @tparam T Data type, Object, ArrayBuffer or a shared pointer to a registered class.
     * @param name Global property name.
     * @return Converted value or an object handle.
     */
    template <class T = Value>
    [[nodiscard]] T Get(std::string_view name) {
        if constexpr (std::same_as<T, Object>) {
            return GetGlobalObject(name);
        } else if constexpr (std::same_as<T, ArrayBuffer>) {
            return GetBuffer(name);
        } else if constexpr (Detail::NativeInstanceResult<T>) {
            using Native = typename T::element_type;
            return std::static_pointer_cast<Native>(
                ReadGlobalNative(name, &Detail::kNativeType<Native>));
        } else {
            return FromValue<T>(ReadGlobal(name, Detail::SelectFields<T>()));
        }
    }

    /**
     * @brief Pin the bytes of a writable fixed-length ArrayBuffer without copying them.
     * @param name Global property holding the buffer.
     * @return Shared memory that remains valid after collection or context shutdown.
     * @throws std::runtime_error If the buffer is detached, resizable or unsupported.
     */
    [[nodiscard]] ArrayBuffer GetBuffer(std::string_view name);

    /**
     * @brief Resolve a global function once and call it like a C++ callable without a receiver.
     * @tparam R Result type or void to skip result conversion.
     * @param name Global function name.
     * @return Callable retaining the original function until released or its context closes.
     * @throws std::exception If the global is missing or is not callable.
     */
    template <class R = Value>
    [[nodiscard]] auto GetFunction(std::string_view name) {
        /**
         * @brief Persistent function handle moved into the typed adapter.
         */
        auto function = GetGlobalObject(name);
        if (!function.IsCallable()) {
            throw std::invalid_argument("JavaScript value is not callable");
        }
        return [function = std::move(function)](const auto&... arguments) -> R {
            return function.Call<R>(arguments...);
        };
    }

    /**
     * @brief Call a named property with globalThis as the receiver.
     * @tparam R Data type, Object, ArrayBuffer, a shared pointer to a registered class, or void.
     * @param name Global property name.
     * @param arguments Arguments transferred in the specified order.
     * @return Converted, retained or discarded result as specified by R.
     */
    template <class R = Value, class... Args>
    R Call(std::string_view name, const Args&... arguments) {
        /**
         * @brief Arguments prepared before entering JavaScript.
         */
        const std::array<Detail::NativeValue, sizeof...(Args)> values{
            Detail::MakeBindingValue(arguments)...};
        return Detail::ReadScriptResult<R>(
            [&](bool copyResult) {
                return InvokeValue(name, values, copyResult, Detail::SelectFields<R>());
            },
            [&] { return InvokeObject(name, values); },
            [&](const void* nativeType) { return InvokeNative(name, values, nativeType); },
            [&] { return InvokeBuffer(name, values); });
    }

    /**
     * @brief Instantiate a constructor stored on globalThis as with JavaScript new.
     * @param name Global property containing the constructor.
     * @param arguments Data and retained JavaScript objects passed to the constructor.
     * @return The constructed JavaScript object.
     */
    template <class... Args>
    [[nodiscard]] Object New(std::string_view name, const Args&... arguments) {
        const std::array<Detail::NativeValue, sizeof...(Args)> values{
            Detail::MakeBindingValue(arguments)...};
        return InvokeObject(name, values, true);
    }

    /**
     * @brief Get an existing object from a property of globalThis.
     * @param name JavaScript global property name.
     * @return Handle to the object.
     * @throws std::runtime_error If the property is missing, cannot be read or is not an object.
     */
    [[nodiscard]] Object GetGlobalObject(std::string_view name);

#ifdef GetObject
#pragma push_macro("GetObject")
#undef GetObject
#define XOS_INTERPRETER_RESTORE_GET_OBJECT
#endif

    /**
     * @brief Look up a JavaScript object by property name.
     * @param name Property containing the JavaScript object.
     * @return Persistent object handle.
     */
    [[nodiscard]] Object GetObject(std::string_view name) {
        return GetGlobalObject(name);
    }

#ifdef XOS_INTERPRETER_RESTORE_GET_OBJECT
#pragma pop_macro("GetObject")
#undef XOS_INTERPRETER_RESTORE_GET_OBJECT
#endif

    /**
     * @brief Evaluate a script and retain its object result without copying its properties.
     * @param script Borrowed JavaScript source.
     * @param sourceName Borrowed name used in errors.
     * @return Handle to the result object.
     * @throws std::runtime_error If evaluation fails or the result is not an object.
     */
    [[nodiscard]] Object EvaluateObject(
        std::string_view script,
        std::string_view sourceName = "<script>");

    /**
     * @brief Create an unbound JavaScript object with writable own properties.
     * @param fields Named data, JavaScript objects or native callbacks.
     * @return Handle to the created object.
     */
    [[nodiscard]] Object NewObject(std::initializer_list<Binding> fields = {});

    /**
     * @brief Create a retained JS wrapper for an instance of a registered C++ class.
     * @details Shared ownership also upgrades an existing borrowed wrapper in place.
     * @param object Live shared, uniquely owned or weakly held instance. Move unique pointers.
     * @return Handle to the instance's existing live JS wrapper or a newly created one.
     * @throws std::invalid_argument If the instance is empty or its class is not registered here.
     */
    template <class T>
        requires requires(T&& object) { Detail::OwnNativeObject(std::forward<T>(object)); }
    [[nodiscard]] Object Wrap(T&& object) {
        return WrapInstance(Detail::OwnNativeObject(std::forward<T>(object)));
    }

    /**
     * @brief Share a fixed writable allocation with JavaScript as an ArrayBuffer.
     * @details Register each allocation once and reuse the returned Object. The storage must
     *          remain valid until its last owner releases it. Use it on the interpreter thread.
     * @param data Shared byte array with a thread-safe deleter that never calls the interpreter.
     * @param size Number of accessible bytes starting at data.get().
     * @return Retained JavaScript buffer sharing the original memory.
     * @throws std::invalid_argument For missing ownership or a null nonempty array.
     * @throws std::runtime_error If the engine cannot safely share this allocation.
     */
    template <class Byte>
        requires(std::same_as<Byte, std::byte> || std::same_as<Byte, std::uint8_t>)
    [[nodiscard]] Object ShareBuffer(std::shared_ptr<Byte[]> data, std::size_t size) {
        return ShareStorage(std::move(data), size);
    }

    /**
     * @brief Create an independent JavaScript object, array or buffer from native data.
     * @param data Transfer value borrowed during conversion.
     * @return Handle to the newly created object.
     * @throws std::runtime_error If the data does not produce an object or exceeds engine limits.
     */
    [[nodiscard]] Object ToObject(const Value& data);

    /**
     * @brief Convert data to a new JS object, sharing storage only for an explicit ArrayBuffer.
     * @tparam T ArrayBuffer or a record or container supported by ToValue.
     * @param data C++ data borrowed during conversion.
     * @return Handle to the newly created object.
     */
    template <class T>
        requires(
            !std::same_as<std::remove_cvref_t<T>, Value> &&
            (Detail::StructuredValue<std::remove_cvref_t<T>> ||
             std::same_as<std::remove_cvref_t<T>, ArrayBuffer>))
    [[nodiscard]] Object ToObject(T&& data) {
        using Data = std::remove_cvref_t<T>;
        if constexpr (Detail::DirectBuffer<Data> || std::same_as<Data, ArrayBuffer>) {
            return CreateBuffer(Detail::MakeBindingValue(std::forward<T>(data)));
        } else {
            return ToObject(ToValue(std::forward<T>(data)));
        }
    }

    /**
     * @brief Bind a constant, transferable data or an existing JavaScript object.
     * @param name Nonempty unused global name.
     * @param value C++ data or an object from this interpreter to publish by identity.
     * @return This interpreter for chaining.
     */
    template <class T>
        requires(!Detail::NativeCallable<T> && Detail::PropertyValue<T>)
    Interpreter& Bind(std::string_view name, const T& value) {
        return BindValue(name, Detail::MakeBindingValue(value));
    }

    /**
     * @brief Publish owned data or an instance of a registered class.
     * @param name Nonempty unused global name.
     * @param value Movable data or a smart pointer. Move unique pointers to transfer ownership.
     * @return This interpreter for chaining.
     */
    template <class T>
        requires(Detail::MovableValue<T> || Detail::NativePointer<T>)
    Interpreter& Bind(std::string_view name, T&& value) {
        return BindValue(name, Detail::MakeNativeValue(std::forward<T>(value)));
    }

    /**
     * @brief Bind a free function or lambda with a concrete signature.
     * @details JavaScript may omit trailing std::optional parameters. Return Undefined{}
     *          explicitly for JavaScript undefined. A void function still returns null.
     * @param name Nonempty unused global name.
     * @param function Native callable copied or moved into the interpreter.
     * @return This interpreter for chaining.
     */
    template <Detail::NativeCallable F>
    Interpreter& Bind(std::string_view name, F&& function) {
        ExposeFunction(name, std::forward<F>(function));
        return *this;
    }

    /**
     * @brief Publish a JavaScript object containing data and native functions.
     * @param name Nonempty unused global name.
     * @param fields Unique named properties installed before publication.
     * @return This interpreter for chaining.
     */
    Interpreter& Bind(std::string_view name, std::initializer_list<Binding> fields);

    /**
     * @brief Assign a property on globalThis using JavaScript assignment semantics.
     * @param name Global property name.
     * @param value C++ data, an object from this interpreter or a registered native instance.
     * @return This interpreter for chaining.
     * @throws std::runtime_error If JavaScript rejects the assignment.
     */
    template <class T>
        requires(Detail::PropertyValue<T> || Detail::NativePointer<T>)
    Interpreter& Set(std::string_view name, T&& value) {
        return SetValue(name, Detail::MakeBindingValue(std::forward<T>(value)));
    }

    /**
     * @brief Bind an existing shared C++ object with live fields and methods.
     * @param name Nonempty unused global name.
     * @param object Non-null shared instance retained by the interpreter.
     * @param methods JavaScript names paired with data members or member functions.
     * @return This interpreter for chaining.
     */
    template <class T>
    Interpreter& Bind(
        std::string_view                                              name,
        const std::shared_ptr<T>&                                     object,
        std::initializer_list<MethodBinding<std::type_identity_t<T>>> methods) {
        ExposeObject(name, object, Class<T>(methods));
        return *this;
    }

    /**
     * @brief Install a JavaScript class with a constructor, live properties and methods.
     * @tparam T Native class to construct.
     * @tparam Args Constructor argument types. Omit for a default constructor.
     * @param name Nonempty unused global name.
     * @param methods JavaScript names paired with data members or member functions.
     * @return This interpreter for chaining.
     */
    template <class T, class... Args>
    Interpreter& BindClass(
        std::string_view                        name,
        std::initializer_list<MethodBinding<T>> methods = {}) {
        ExposeClass(name, Class<T>(methods).template Constructor<Args...>());
        return *this;
    }

    /**
     * @brief Install a class using a factory, inferring its native type when omitted.
     * @tparam T Optional explicit receiver type, for example a base of the factory result.
     * @param name Nonempty unused global name.
     * @param factory Typed callable returning a class instance, shared pointer or unique pointer.
     * @param methods JavaScript names paired with data members or member functions.
     * @param destination Optional namespace in this context, null for global publication.
     * @return This interpreter for chaining.
     * @throws std::invalid_argument If the factory or a member descriptor is invalid.
     */
    template <class T = void, Detail::NativeCallable F>
    Interpreter& BindClass(
        std::string_view                                                 name,
        F&&                                                              factory,
        std::initializer_list<MethodBinding<Detail::FactoryClass<T, F>>> methods = {},
        const Object* destination = nullptr) {
        using Receiver = Detail::FactoryClass<T, F>;
        ExposeClass(
            name,
            Class<Receiver>(methods).UseFactory(
                std::forward<F>(factory), std::type_identity<Detail::NativeSignature<F>>{}), destination);
        return *this;
    }

    /**
     * @brief Publish a non-writable, non-configurable global value.
     * @param name Nonempty unused JavaScript global property name.
     * @param value Transferred data copied into the JavaScript heap.
     * @throws std::exception If registration fails.
     */
    void ExposeConstant(std::string_view name, const Value& value);

    /**
     * @brief Publish a function from a free function or a lambda with a concrete signature.
     * @param name Nonempty unused JavaScript global property name.
     * @param function Native callable copied or moved into the interpreter.
     * @throws std::exception If registration fails.
     */
    template <class F>
    void ExposeFunction(std::string_view name, F&& function) {
        ExposeFunctionImpl(name, Detail::AdaptFunction(std::forward<F>(function)));
    }

    /**
     * @brief Publish a JavaScript object with copied data properties.
     * @param name Nonempty unused JavaScript global property name.
     * @param fields Borrowed fields used to construct the object.
     * @throws std::exception If registration fails.
     */
    void ExposeObject(std::string_view name, std::initializer_list<Val::Member> fields);

    /**
     * @brief Publish a JavaScript object from an existing transferred object value.
     * @param name Nonempty unused JavaScript global property name.
     * @param object Borrowed object whose data is copied.
     * @throws std::exception If the value is not an object or registration fails.
     */
    void ExposeObject(std::string_view name, const Value& object);

    /**
     * @brief Publish an existing shared C++ object with the selected methods.
     * @param name Nonempty unused JavaScript global property name.
     * @param object Non-null shared instance retained until interpreter destruction.
     * @param binding Descriptor whose method registrations are copied.
     * @throws std::exception If registration fails.
     */
    template <class T>
    void
    ExposeObject(std::string_view name, const std::shared_ptr<T>& object, const Class<T>& binding) {
        ExposeObjectImpl(name, object, binding.methods_);
    }

    /**
     * @brief Publish a C++ class as a JavaScript constructor and prototype methods.
     * @param name Nonempty unused JavaScript global property name.
     * @param binding Descriptor with a constructor and optional methods.
     * @param destination Optional namespace in this context, null for global publication.
     * @throws std::exception If registration fails.
     */
    template <class T>
    void ExposeClass(std::string_view name, const Class<T>& binding,
                     const Object* destination = nullptr) {
        ExposeClassImpl(name, &Detail::kNativeType<T>, binding.constructor_, binding.methods_, destination);
    }

private:

    /**
     * @brief Adopt an independently owned context created on an existing runtime.
     * @param runtime New context and its shared engine ownership.
     */
    explicit Interpreter(std::shared_ptr<Detail::Runtime> runtime);

    /**
     * @brief Allows runtime integrations to share the underlying runtime.
     */
    friend class Detail::Runtime;

    /**
     * @brief Wrap and retain a type-erased instance in this interpreter.
     * @param object Native instance with shared ownership and its class identity.
     * @return Handle to the created JavaScript wrapper.
     */
    [[nodiscard]] Object WrapInstance(Detail::NativeObject&& object);

    /**
     * @brief Execute and pin the result before leaving the active script context.
     * @param script Borrowed JavaScript source.
     * @param sourceName Script name for diagnostics.
     * @return Original fixed ArrayBuffer storage.
     */
    [[nodiscard]] ArrayBuffer EvaluateBuffer(std::string_view script, std::string_view sourceName);

    /**
     * @brief Create a buffer directly from a byte range or a shared allocation.
     * @param value Borrowed bytes or an owning ArrayBuffer.
     * @return Retained JS wrapper.
     */
    [[nodiscard]] Object CreateBuffer(const Detail::NativeValue& value);

    /**
     * @brief Check the ownership contract before handing memory to the selected backend.
     * @param data Shared writable host memory.
     * @param size Accessible length in bytes.
     * @return Retained ArrayBuffer with the supplied backing memory.
     */
    [[nodiscard]] Object ShareStorage(std::shared_ptr<void> data, std::size_t size);

    /**
     * @brief Read the source and prepare its name for diagnostics.
     * @param path Native filesystem path of a regular file.
     * @return Owned script bytes and UTF-8 source name.
     */
    [[nodiscard]] static std::pair<std::string, std::string> ReadScriptFile(
        const std::filesystem::path& path);

    /**
     * @brief Run source and optionally copy its completion value.
     * @param script Borrowed JavaScript source.
     * @param sourceName Borrowed name used in diagnostics.
     * @param copyResult Whether to convert the script result.
     * @param fields Optional selection of top-level result properties.
     * @return Owned result, or null if discarded.
     */
    [[nodiscard]] Value EvaluateValue(
        std::string_view       script,
        std::string_view       sourceName,
        bool                   copyResult,
        Detail::FieldSelection fields);

    /**
     * @brief Copy data from a global JavaScript property.
     * @param name Name of the property on globalThis.
     * @param fields Optional selection of top-level result properties.
     * @return Owned data copied from the property.
     */
    [[nodiscard]] Value ReadGlobal(std::string_view name, Detail::FieldSelection fields);

    /**
     * @brief Read the original C++ instance from a global property.
     * @param name Property on globalThis.
     * @param nativeType Registered C++ type of the expected instance.
     * @return Shared native ownership, empty for null or undefined.
     */
    [[nodiscard]] std::shared_ptr<void> ReadGlobalNative(
        std::string_view name,
        const void*      nativeType);

    /**
     * @brief Execute source and read the native instance carried by its result.
     * @param script Borrowed source.
     * @param sourceName Source name for error reporting.
     * @param nativeType Registered C++ type of the expected instance.
     * @return Shared native ownership, empty for null or undefined.
     */
    [[nodiscard]] std::shared_ptr<void>
    EvaluateNative(std::string_view script, std::string_view sourceName, const void* nativeType);

    /**
     * @brief Call a global function and read native ownership from its result.
     * @param name Property on globalThis to invoke.
     * @param arguments Prepared call arguments.
     * @param nativeType Registered C++ type of the expected instance.
     * @return Shared native ownership, empty for null or undefined.
     */
    [[nodiscard]] std::shared_ptr<void> InvokeNative(
        std::string_view                     name,
        std::span<const Detail::NativeValue> arguments,
        const void*                          nativeType);

    /**
     * @brief Call a global property and optionally translate its result.
     * @param name Name of the property on globalThis.
     * @param arguments Prepared native data or objects.
     * @param copyResult Whether to translate the completion value.
     * @param fields Optional selection of top-level result properties.
     * @return Owned result, or null if discarded.
     */
    [[nodiscard]] Value InvokeValue(
        std::string_view                     name,
        std::span<const Detail::NativeValue> arguments,
        bool                                 copyResult,
        Detail::FieldSelection               fields);

    /**
     * @brief Invoke a function and acquire its buffer without a temporary persistent handle.
     * @param name Global function name.
     * @param arguments Prepared arguments for the synchronous call.
     * @return Original fixed ArrayBuffer storage.
     */
    [[nodiscard]] ArrayBuffer InvokeBuffer(
        std::string_view                     name,
        std::span<const Detail::NativeValue> arguments);

    /**
     * @brief Call a global property and keep the original object result.
     * @param name Name of the property on globalThis.
     * @param arguments Prepared native data or objects.
     * @param construct Whether to invoke the property as a constructor.
     * @return Persistent handle to the completion object.
     */
    [[nodiscard]] Object InvokeObject(
        std::string_view                     name,
        std::span<const Detail::NativeValue> arguments,
        bool                                 construct = false);

    /**
     * @brief Assign prepared data or a persistent object to a global property.
     * @param name Name on globalThis.
     * @param value Data or a persistent object handle used during assignment.
     * @return This interpreter for chaining.
     */
    Interpreter& SetValue(std::string_view name, const Detail::NativeValue& value);

    /**
     * @brief Publish prepared data or a persistent object as a global value.
     * @param name Nonempty unused global name.
     * @param value Data or a persistent object handle used during publication.
     * @return This interpreter for chaining.
     */
    Interpreter& BindValue(std::string_view name, const Detail::NativeValue& value);

    /**
     * @brief Install a type-erased global function.
     * @param name Nonempty unused global name.
     * @param function Callback transferred to the runtime.
     */
    void ExposeFunctionImpl(std::string_view name, Detail::NativeFunction&& function);

    /**
     * @brief Install methods bound to one existing C++ instance.
     * @param name Nonempty unused global name.
     * @param object Shared native instance retained by the runtime.
     * @param methods Borrowed method descriptors copied during registration.
     */
    void ExposeObjectImpl(
        std::string_view                      name,
        const std::shared_ptr<void>&          object,
        std::span<const Detail::NativeMethod> methods);

    /**
     * @brief Install a type-erased class constructor and its methods.
     * @param name Nonempty unused property name.
     * @param nativeType Identity of the C++ type produced by this class.
     * @param constructor Factory copied during registration.
     * @param methods Borrowed method descriptors copied during registration.
     * @param destination Optional namespace in this context, null for global publication.
     */
    void ExposeClassImpl(
        std::string_view                      name,
        const void*                           nativeType,
        const Detail::NativeConstructor&      constructor,
        std::span<const Detail::NativeMethod> methods,
        const Object* destination);

    /**
     * @brief Owns the runtime, global context and callback storage.
     */
    std::shared_ptr<Detail::Runtime> runtime_;
};

}  // namespace XOS::Interpreter

#endif  // Engine backend

#endif  // COMPONENTS_INTERPRETER_INTERPRETER_H
