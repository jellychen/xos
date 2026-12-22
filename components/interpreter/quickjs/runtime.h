/**
 * @file runtime.h
 * @brief Implements the internal interpreter contract with QuickJS.
 */

#ifndef COMPONENTS_INTERPRETER_QUICKJS_RUNTIME_H
#define COMPONENTS_INTERPRETER_QUICKJS_RUNTIME_H

#include "../interpreter.h"
#include "value.h"

#include <array>
#include <functional>
#include <unordered_map>
#include <unordered_set>

namespace XOS::Interpreter::Inspector {
class Session;
}

namespace XOS::Interpreter::Detail {

class QuickJsState;
struct QuickJsNative;
struct QuickJsCallback;
class QuickJsScope;

/**
 * @brief Manages one QuickJS context and its native bindings.
 */
class Runtime final : public std::enable_shared_from_this<Runtime> {
public:

    /**
     * @brief Access the shared runtime of an interpreter from an internal integration.
     * @param interpreter Interpreter whose runtime will be shared.
     * @return Reference valid until the interpreter is destroyed. Copy to retain the runtime.
     */
    [[nodiscard]] static const std::shared_ptr<Runtime>& ShareFrom(
        const Interpreter& interpreter) noexcept {
        return interpreter.runtime_;
    }

    /**
     * @brief Create a runtime and its persistent global context.
     */
    Runtime();

    /**
     * @brief Create an independent global environment on the same heap.
     * @return New context, with independent lifetime and native bindings.
     */
    [[nodiscard]] std::shared_ptr<Runtime> CreateContext() const;

    /**
     * @brief Reset persistent handles and dispose the runtime.
     */
    ~Runtime();

    /**
     * @brief Request collection and dispatch completed weak callbacks.
     */
    void CollectGarbage();

    /**
     * @brief Serialize a global script without running it.
     * @param script Borrowed UTF-8 source.
     * @param sourceName Resource name retained in the bytecode.
     * @return Owned bytes for this engine version.
     * @throws std::runtime_error On compilation or serialization failure.
     */
    [[nodiscard]] Bytecode CompileBytecode(std::string_view script, std::string_view sourceName);

    /**
     * @brief Read a trusted script once and retain its callable wrapper.
     * @param bytes Trusted version-matched bytecode borrowed during decoding.
     * @return Retained function tied to this context.
     * @throws std::runtime_error If the script cannot be decoded.
     */
    [[nodiscard]] Object LoadBytecode(std::span<const std::byte> bytes);

    /**
     * @brief Execute serialized code directly, creating no persistent handle.
     * @param bytes Trusted version-matched bytecode borrowed during execution.
     * @param result Optional completion value, left untouched on failure.
     * @throws std::runtime_error If decoding or execution fails.
     */
    void RunBytecode(std::span<const std::byte> bytes, Value* result);

    /**
     * @brief Read the current heap and binding statistics.
     * @return Per-runtime snapshot without starting a GC.
     */
    [[nodiscard]] MemoryStats GetMemoryStats() const;

    /**
     * @brief Replace the exception observer for this context.
     * @param handler New callback, or empty to remove the current callback.
     */
    void SetExceptionHandler(Interpreter::ExceptionHandler handler);

    /**
     * @brief Compile and run source in the persistent context.
     * @param script Borrowed UTF-8 source.
     * @param sourceName Resource name used for diagnostics.
     * @param copyResult Whether to translate the completion value.
     * @param fields Optional selection of top-level result properties.
     * @return Owned result or null when discarded.
     */
    [[nodiscard]] Value Evaluate(
        std::string_view script,
        std::string_view sourceName,
        bool             copyResult,
        FieldSelection   fields);

    /**
     * @brief Evaluate a script and directly pin the resulting ArrayBuffer.
     * @param script Borrowed script source.
     * @param sourceName Name for diagnostics.
     * @return Shared access to the original allocation.
     * @throws std::runtime_error If execution or pinning fails.
     */
    [[nodiscard]] ArrayBuffer EvaluateBuffer(std::string_view script, std::string_view sourceName);

    /**
     * @brief Execute source and retain the object returned by QuickJS.
     * @param script Borrowed JavaScript source.
     * @param sourceName Resource name used for diagnostics.
     * @return Handle to the result object.
     */
    [[nodiscard]] Object EvaluateObject(std::string_view script, std::string_view sourceName);

    /**
     * @brief Execute source and read the native instance carried by its result.
     * @param script Borrowed source.
     * @param sourceName Resource name used for diagnostics.
     * @param nativeType Exact registered native type expected by the caller.
     * @return Shared native ownership, empty for null or undefined.
     */
    [[nodiscard]] std::shared_ptr<void>
    EvaluateNative(std::string_view script, std::string_view sourceName, const void* nativeType);

    /**
     * @brief Resolve an object from a property and retain it by identity.
     * @param name Property name.
     * @param target Parent object, or null for the global object.
     * @return Persistent handle to the resolved object.
     */
    [[nodiscard]] Object ResolveObject(std::string_view name, const ObjectHandle* target = nullptr);

    /**
     * @brief Check whether a global name is already an own property.
     * @param name Global property name.
     * @return True for an own property, including one whose value is undefined.
     */
    [[nodiscard]] bool HasOwnGlobal(std::string_view name);

    /**
     * @brief Observe formatted arguments after a selected global object's original method runs.
     */
    using MethodObserver = Interpreter::LogSink;

    /**
     * @brief Publish a replacement for a configurable global object with observed methods.
     * @param name Global object name. An absent or nullish value starts with an empty object.
     * @param methods Method names copied into their callbacks.
     * @param observer Native callback moved into shared storage for the methods.
     * @throws std::runtime_error If the replacement cannot be published.
     */
    void ObserveGlobalMethods(
        std::string_view                  name,
        std::span<const std::string_view> methods,
        MethodObserver                    observer);

    /**
     * @brief Copy a property into a transfer value.
     * @param name Property name.
     * @param target Parent object, or null for the global object.
     * @param fields Optional selection of top-level result properties.
     * @return Owned data.
     */
    [[nodiscard]] Value
    ReadProperty(std::string_view name, const ObjectHandle* target, FieldSelection fields);

    /**
     * @brief Copy a retained JavaScript object into native data.
     * @param target Object to copy.
     * @param fields Optional selection of top-level result properties.
     * @return Owned data.
     */
    [[nodiscard]] Value ReadObject(const ObjectHandle& target, FieldSelection fields);

    /**
     * @brief Read native ownership from a retained object or a selected property.
     * @param target Retained object, or null for globalThis.
     * @param property Property name, or no name to read the object itself.
     * @param nativeType Exact registered native type expected by the caller.
     * @return Shared native ownership, empty for null or undefined.
     */
    [[nodiscard]] std::shared_ptr<void> ReadNative(
        const ObjectHandle*             target,
        std::optional<std::string_view> property,
        const void*                     nativeType);

    /**
     * @brief Convert native data into a new, retained JavaScript object.
     * @param data Transfer value borrowed until conversion finishes.
     * @return Persistent handle to the new object.
     */
    [[nodiscard]] Object CreateObject(const Value& data);

    /**
     * @brief Create a JavaScript ArrayBuffer backed by a fixed native allocation.
     * @param data Nonempty shared ownership transferred to the backing store.
     * @param size Number of writable bytes.
     * @return Persistent handle to the buffer.
     */
    [[nodiscard]] Object ShareBuffer(std::shared_ptr<void> data, std::size_t size);

    /**
     * @brief Materialize a byte range or shared storage in the active engine.
     * @param value Borrowed bytes or an owning buffer, consumed synchronously.
     * @return Retained JS wrapper.
     */
    [[nodiscard]] Object CreateBuffer(const NativeValue& value);

    /**
     * @brief Pin an ArrayBuffer by property name or existing object handle.
     * @param target Receiver or null for the global object.
     * @param property Name to resolve, or no name for the receiver itself.
     * @return Original shared storage without a JavaScript handle.
     * @throws std::runtime_error If the selected value cannot be pinned safely.
     */
    [[nodiscard]] ArrayBuffer ReadBuffer(
        const ObjectHandle*             target,
        std::optional<std::string_view> property);

    /**
     * @brief Create an unbound object with writable fields and staged native callbacks.
     * @param fields Named data, existing objects and native functions to install.
     * @return Handle to the new JavaScript object.
     */
    [[nodiscard]] Object CreateObject(std::span<const Binding> fields);

    /**
     * @brief Create a native wrapper and retain it for use from C++.
     * @param object Nonempty native instance of a class registered in this runtime.
     * @return Handle that can be reused in callbacks and property bindings.
     */
    [[nodiscard]] Object RetainNativeObject(NativeObject&& object);

    /**
     * @brief Serialize a retained object using QuickJS's JSON implementation.
     * @param target Object to serialize.
     * @param indentation Spaces per level, clamped to ten.
     * @return UTF-8 JSON document.
     */
    [[nodiscard]] std::string StringifyObject(const ObjectHandle& target, unsigned indentation);

    /**
     * @brief Determine whether a retained JavaScript object is callable.
     * @param target Object to inspect.
     * @return True if the object can be called.
     */
    [[nodiscard]] bool IsCallable(const ObjectHandle& target) const noexcept;

    /**
     * @brief Call a JavaScript function and optionally copy its result.
     * @param target Function or method receiver, or null for a named global call.
     * @param method Property to invoke, or no name for a direct call.
     * @param arguments Borrowed native arguments.
     * @param copyResult Whether to convert the completion value.
     * @param fields Optional selection of top-level result properties.
     * @return Owned completion value or null when discarded.
     */
    [[nodiscard]] Value CallValue(
        const ObjectHandle*             target,
        std::optional<std::string_view> method,
        std::span<const NativeValue>    arguments,
        bool                            copyResult,
        FieldSelection                  fields);

    /**
     * @brief Call a function and pin the result inside the same context scope.
     * @param target Retained receiver, or null for a global call.
     * @param method Method name, or no name for a direct call.
     * @param arguments Host inputs valid through argument conversion.
     * @return Shared access to the original allocation.
     * @throws std::runtime_error If the call or pinning fails.
     */
    [[nodiscard]] ArrayBuffer CallBuffer(
        const ObjectHandle*             target,
        std::optional<std::string_view> method,
        std::span<const NativeValue>    arguments);

    /**
     * @brief Call a JavaScript function and retain the result's identity.
     * @param target Function or method receiver, or null for a named global call.
     * @param method Property to invoke, or no name for a direct call.
     * @param arguments Borrowed native arguments.
     * @param construct Whether to invoke the target as a constructor.
     * @return Persistent object handle.
     */
    [[nodiscard]] Object CallObject(
        const ObjectHandle*             target,
        std::optional<std::string_view> method,
        std::span<const NativeValue>    arguments,
        bool                            construct = false);

    /**
     * @brief Call a JavaScript function and extract native ownership from the result.
     * @param target Function or method receiver, or null for a named global call.
     * @param method Property to invoke, or no name for a direct call.
     * @param arguments Borrowed native arguments.
     * @param nativeType Exact registered native type expected by the caller.
     * @return Shared native ownership, empty for null or undefined.
     */
    [[nodiscard]] std::shared_ptr<void> CallNative(
        const ObjectHandle*             target,
        std::optional<std::string_view> method,
        std::span<const NativeValue>    arguments,
        const void*                     nativeType);

    /**
     * @brief Assign native data or a persistent object using JavaScript property semantics.
     * @param name Property name.
     * @param value Prepared data or object from this interpreter.
     * @param target Destination object, or null for the global object.
     */
    void AssignValue(
        std::string_view    name,
        const NativeValue&  value,
        const ObjectHandle* target = nullptr);

    /**
     * @brief Install a data or persistent object binding.
     * @param name Nonempty unused global name.
     * @param value Native data or an existing object in the context.
     * @param target Destination object, or null for the global object.
     */
    void PublishValue(
        std::string_view    name,
        const NativeValue&  value,
        const ObjectHandle* target = nullptr);

    /**
     * @brief Install a global function.
     * @param name Nonempty unused global name.
     * @param function Native callback transferred to the runtime.
     * @param target Destination object, or null for the global object.
     */
    void PublishFunction(
        std::string_view    name,
        NativeFunction&&    function,
        const ObjectHandle* target = nullptr);

    /**
     * @brief Publish a populated object after all field registrations succeed.
     * @param name Nonempty unused property name.
     * @param fields Named data and functions copied into the new object.
     * @param target Destination object, or null for the global object.
     */
    void PublishBindings(
        std::string_view         name,
        std::span<const Binding> fields,
        const ObjectHandle*      target = nullptr);

    /**
     * @brief Install methods bound to one native instance.
     * @param name Nonempty unused global name.
     * @param object Shared instance retained by the exposed methods.
     * @param methods Borrowed method descriptors.
     */
    void PublishObject(
        std::string_view              name,
        const std::shared_ptr<void>&  object,
        std::span<const NativeMethod> methods);

    /**
     * @brief Install a constructor and prototype methods.
     * @param name Nonempty unused property name.
     * @param nativeType Identity of the C++ type produced by this class.
     * @param constructor Native factory.
     * @param methods Borrowed method descriptors.
     * @param target Optional namespace in this context, null for global publication.
     */
    void PublishClass(
        std::string_view              name,
        const void*                   nativeType,
        const NativeConstructor&      constructor,
        std::span<const NativeMethod> methods,
        const ObjectHandle* target);

private:

    friend class NativeArguments;
    friend class ObjectHandle;
    friend class Inspector::Session;
    friend struct QuickJsNative;
    friend struct QuickJsCallback;
    friend class QuickJsScope;

    /**
     * @brief Adapter invoked on the context thread with arguments borrowed for one call.
     */
    using Callback = std::function<JsValue(Runtime&, JSValueConst, int, const JSValue*)>;

    /**
     * @brief Open another realm on an existing QuickJS heap.
     * @param state Heap retained until all sibling contexts close.
     * @throws std::bad_alloc If the engine cannot allocate the realm.
     */
    explicit Runtime(std::shared_ptr<QuickJsState> state);

    /**
     * @brief Unregister a handle before releasing its engine reference.
     * @param handle Registered handle being destroyed.
     */
    void ReleaseHandle(ObjectHandle& handle) noexcept;

    /**
     * @brief Root a JavaScript object and register it for context shutdown.
     * @param value Borrowed engine reference.
     * @return Shared handle that does not extend the context lifetime.
     * @throws std::runtime_error If the value is a primitive.
     */
    [[nodiscard]] std::shared_ptr<ObjectHandle> RetainHandle(JSValueConst value);

    /**
     * @brief Pin the storage of a fixed, live, writable ArrayBuffer in the entered context.
     * @param value Borrowed engine value.
     * @return Shared access to the original bytes.
     * @throws std::runtime_error If the value cannot provide stable writable storage.
     */
    [[nodiscard]] ArrayBuffer PinBuffer(JSValueConst value);

    /**
     * @brief Create a new JS wrapper sharing an existing native buffer's storage.
     * @param buffer Storage borrowed until the wrapper obtains its own reference.
     * @return ArrayBuffer in the active context.
     */
    [[nodiscard]] JsValue OpenBuffer(const ArrayBuffer& buffer);

    /**
     * @brief Expose a persistent handle through the public object API.
     * @param value Borrowed object reference.
     * @return Handle scoped to this context.
     */
    [[nodiscard]] Object Retain(JSValueConst value);

    /**
     * @brief Run global code and flush pending jobs at the outer host boundary.
     * @param script Borrowed source bytes.
     * @param source Name for errors and the source cache key.
     * @return Owned completion value.
     * @throws std::runtime_error On a script or job failure.
     */
    [[nodiscard]] JsValue EvaluateScript(std::string_view script, std::string_view source);

    /**
     * @brief Run pending jobs once control returns from the outermost script.
     * @throws std::runtime_error If an active context reports a rejected job.
     */
    void RunJobs();

    /**
     * @brief Decode trusted bytecode and require a global function body.
     * @param bytes Borrowed version-matched bytes.
     * @return Owned engine function bytecode.
     * @throws std::runtime_error If the script is empty, invalid or incompatible.
     */
    [[nodiscard]] JsValue ReadBytecode(std::span<const std::byte> bytes);

    /**
     * @brief Call a function or constructor in this context.
     * @param target Borrowed receiver, or null for the global object.
     * @param name Optional method name, omitted for a direct call.
     * @param arguments Arguments borrowed until the synchronous call returns.
     * @param construct Select constructor invocation.
     * @return Owned JavaScript result.
     * @throws std::runtime_error For an invalid target or JavaScript exception.
     */
    [[nodiscard]] JsValue Invoke(
        const ObjectHandle*             target,
        std::optional<std::string_view> name,
        std::span<const NativeValue>    arguments,
        bool                            construct);

    /**
     * @brief Read a named property, including inherited accessors.
     * @param object Borrowed receiver.
     * @param name UTF-8 property key.
     * @return Owned property value.
     */
    [[nodiscard]] JsValue Property(JSValueConst object, std::string_view name);

    /**
     * @brief Hold a receiver through a possibly reentrant operation.
     * @param target Valid handle in this context, or null for the global object.
     * @return Owned receiver reference.
     */
    [[nodiscard]] JsValue Target(const ObjectHandle* target);

    /**
     * @brief Convert borrowed binding data into an engine argument.
     * @param value Native data, object or buffer borrowed for conversion.
     * @return Owned JavaScript reference.
     */
    [[nodiscard]] JsValue Open(const NativeValue& value);

    /**
     * @brief Validate handle ownership before entering QuickJS.
     * @param handle Persistent object from this context.
     * @return Owned duplicate of the registered reference.
     * @throws std::invalid_argument For a foreign or expired handle.
     */
    [[nodiscard]] JsValue Open(const std::shared_ptr<ObjectHandle>& handle);

    /**
     * @brief Transfer a native callback result into the active call frame.
     * @param value Callback result moved from the host.
     * @return Owned reference for the QuickJS caller.
     */
    [[nodiscard]] JsValue Return(NativeResult&& value);

    /**
     * @brief Create a callable with deferred native destruction.
     * @param name Diagnostic name copied into the function.
     * @param callback Callable transferred to the closure.
     * @param constructor Require construction with new.
     * @return Owned function reference.
     */
    [[nodiscard]] JsValue
    MakeFunction(std::string_view name, Callback callback, bool constructor = false);

    /**
     * @brief Define a property and report any rejected definition.
     * @param receiver Borrowed object being initialized.
     * @param name UTF-8 property key.
     * @param value Owned value transferred to the property.
     * @param flags QuickJS property attributes.
     */
    void Define(JSValueConst receiver, std::string_view name, JsValue value, int flags);

    /**
     * @brief Install a native method or accessors on a private class prototype or instance.
     * @param receiver Destination object.
     * @param method Member descriptor prepared during registration.
     * @param flags Property attributes.
     * @param make Factory creating a callable with receiver checks and lifetime handling.
     */
    template <class Make>
    void DefineMember(JSValueConst receiver, const NativeMethod& method, int flags, Make&& make);

    /**
     * @brief Stage a namespace before publishing any of its members.
     * @param fields Borrowed data and callable descriptors.
     * @param flags Attributes for each staged member.
     * @return Owned namespace object.
     */
    [[nodiscard]] JsValue MakeObject(std::span<const Binding> fields, int flags);

    /**
     * @brief Reuse a live native wrapper or create one with an engine finalizer.
     * @param object Instance descriptor transferred into the wrapper.
     * @param prototype Borrowed constructor prototype, or undefined for registry lookup.
     * @param binding Matching class identity, or null for registry lookup.
     * @return Owned wrapper or JavaScript null for an empty instance.
     */
    [[nodiscard]] JsValue
    Wrap(NativeObject object, JSValueConst prototype = JS_UNDEFINED, const void* binding = nullptr);

    /**
     * @brief Check exact native class identity and acquire shared ownership.
     * @param value Borrowed wrapper or nullish value.
     * @param type Expected class token.
     * @return Shared instance, empty for null or undefined.
     * @throws std::runtime_error For a type mismatch or expired borrowed instance.
     */
    [[nodiscard]] std::shared_ptr<void> Unwrap(JSValueConst value, const void* type);

    /**
     * @brief Convert native data recursively within the transfer depth limit.
     * @param value Borrowed data tree.
     * @param depth Zero-based nesting level.
     * @return Owned JavaScript value.
     */
    [[nodiscard]] inline JsValue ToJs(const Value& value, std::size_t depth = 0);

    /**
     * @brief Allocate a string, buffer or container after checking the transfer depth.
     * @param value Non-scalar payload to materialize.
     * @param depth Current depth, used to bound recursive children.
     * @return Owned JavaScript value.
     */
    [[nodiscard]] JsValue ToJsPayload(const Value& value, std::size_t depth);

    /**
     * @brief Start a bounded transfer with a fresh cycle detection stack.
     * @param value Borrowed JavaScript value.
     * @param fields Optional top-level property selection.
     * @return Owned native data tree.
     */
    [[nodiscard]] Value FromJs(JSValueConst value, FieldSelection fields);

    /**
     * @brief Copy one node while rejecting cycles and excessive nesting.
     * @param value Borrowed JavaScript node.
     * @param fields Selected keys, or null for all enumerable properties.
     * @param depth Number of ancestors on the current path.
     * @param remaining Remaining node budget across all branches.
     * @param ancestors Scratch space shared by the traversal.
     * @return Owned native subtree.
     * @throws std::runtime_error For cycles, unsupported values or exhausted limits.
     */
    [[nodiscard]] Value CopyValue(
        JSValueConst                                value,
        FieldSelection                              fields,
        std::size_t                                 depth,
        std::size_t&                                remaining,
        std::array<const void*, kMaxTransferDepth>& ancestors);

    /**
     * @brief Copy the UTF-8 representation, preserving embedded zero bytes.
     * @param value Borrowed value to stringify.
     * @return Owned string or an empty string if conversion failed.
     */
    [[nodiscard]] std::string ReadString(JSValueConst value);

    /**
     * @brief Adopt an engine result and forward any pending exception.
     * @param value Owned result or exception sentinel.
     * @param source Fallback diagnostic origin.
     * @return Owned value on success.
     * @throws std::runtime_error For a pending JavaScript exception.
     */
    [[nodiscard]] JsValue Check(JSValue value, std::string_view source);

    /**
     * @brief Check a status returned by the QuickJS C API.
     * @param result Negative for a pending exception.
     * @param source Fallback diagnostic origin.
     * @throws std::runtime_error On a negative status.
     */
    void Check(int result, std::string_view source);

    /**
     * @brief Report a pending exception at the correct host boundary.
     * @param source Fallback origin when no stack location is available.
     * @throws std::runtime_error Always, after notifying the exception observer.
     */
    [[noreturn]] void Fail(std::string_view source);

    /**
     * @brief Invoke a native callback without unwinding through the C ABI.
     * @param context Non-null calling realm.
     * @param receiver Borrowed receiver or derived constructor.
     * @param count Number of arguments.
     * @param values Borrowed argument range, possibly empty.
     * @param magic Reserved QuickJS callback selector, unused here.
     * @param opaque Non-null callback payload retained by the closure.
     * @return Owned result or a pending JavaScript exception.
     */
    static JSValue Dispatch(
        JSContext*    context,
        JSValueConst  receiver,
        int           count,
        JSValueConst* values,
        int           magic,
        void*         opaque) noexcept;

    /**
     * @brief Single-entry cache, keyed by both source bytes and diagnostic name.
     */
    struct CompiledScript {
        /**
         * @brief Owned UTF-8 source and its diagnostic name, both part of the cache key.
         */
        std::string script_;
        std::string source_;

        /**
         * @brief Compiled function retained until replacement or explicit collection.
         */
        JsValue bytecode_;
    };

    /**
     * @brief Shared heap, kept alive until all context-owned values have been destroyed.
     */
    std::shared_ptr<QuickJsState> state_;

    /**
     * @brief Most recent eligible small script, empty after explicit collection.
     */
    std::optional<CompiledScript> recent_script_;

    /**
     * @brief Owned realm and original String intrinsic used for console symbols.
     */
    JSContext* context_          = nullptr;
    JSValue    stringify_symbol_ = JS_UNDEFINED;

    /**
     * @brief Observer kept alive while a nested call may replace it.
     */
    std::shared_ptr<Interpreter::ExceptionHandler> handler_;

    /**
     * @brief Non-owning registry used to invalidate handles before closing the realm.
     */
    std::unordered_set<ObjectHandle*> handles_;

    /**
     * @brief Owned prototypes indexed by exact C++ type.
     */
    std::unordered_map<const void*, JsValue> prototypes_;

    /**
     * @brief Wrapper index referenced weakly by finalizers so it never roots a JS object.
     */
    std::shared_ptr<std::unordered_multimap<const void*, QuickJsNative*>> instances_;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_QUICKJS_RUNTIME_H
