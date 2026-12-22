/**
 * @file runtime.h
 * @brief Owns the V8 resources and native bindings of one interpreter.
 */

#ifndef COMPONENTS_INTERPRETER_RUNTIME_H
#define COMPONENTS_INTERPRETER_RUNTIME_H

#if defined(XOS_INTERPRETER_HAS_QUICKJS) && XOS_INTERPRETER_HAS_QUICKJS
#include "quickjs/runtime.h"
#else

#include "interpreter.h"
#include "native-instance.h"
#include "registered-class.h"

#include <v8.h>

#include <list>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace XOS::Interpreter::Inspector {

class Session;

}  // namespace XOS::Interpreter::Inspector

namespace XOS::Interpreter::Detail {

struct NativeInstance;
class ObjectHandle;
class IsolateState;

/**
 * @brief Manages a context and its bindings within an owned or shared isolate.
 */
class Runtime final : public std::enable_shared_from_this<Runtime> {
public:

    /**
     * @brief Access the shared runtime of an interpreter from an internal integration.
     * @param interpreter Interpreter whose isolate will be shared.
     * @return Reference valid until the interpreter is destroyed. Copy to retain the runtime.
     */
    [[nodiscard]] static const std::shared_ptr<Runtime>& ShareFrom(
        const Interpreter& interpreter) noexcept {
        return interpreter.runtime_;
    }

    /**
     * @brief Create an isolate and its persistent global context.
     */
    Runtime();

    /**
     * @brief Start a new context sharing an existing V8 heap.
     * @param isolate Shared heap retained by this context.
     */
    explicit Runtime(std::shared_ptr<IsolateState> isolate);

    /**
     * @brief Create an independent global environment on this runtime's isolate.
     * @return New context, with independent lifetime and native bindings.
     */
    [[nodiscard]] std::shared_ptr<Runtime> CreateContext() const;

    /**
     * @brief Reset persistent handles and dispose the isolate.
     */
    ~Runtime();

    /**
     * @brief Request collection and dispatch completed weak callbacks.
     */
    void CollectGarbage();

    /**
     * @brief Read the current heap and binding statistics.
     * @return Per-isolate snapshot without starting a GC.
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
     * @brief Execute source and retain the object returned by V8.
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
     * @brief Serialize a retained object using V8's JSON implementation.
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
    [[nodiscard]] bool IsCallable(const ObjectHandle& target);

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

    /**
     * @brief Allow weak callbacks to remove instances from this runtime.
     */
    friend struct NativeInstance;

    /**
     * @brief Allows an object handle to unregister itself during destruction.
     */
    friend class ObjectHandle;

    /**
     * @brief Allows the argument reader to retain a V8 object for a native callback.
     */
    friend class NativeArguments;

    /**
     * @brief Allows the optional inspector session to enter the isolate on its owning thread.
     */
    friend class Inspector::Session;

    /**
     * @brief Allows scoped V8 entry and completion on the owning thread.
     */
    friend struct ContextScope;

    /**
     * @brief V8 callback information borrowed during synchronous dispatch.
     */
    using CallInfo = v8::FunctionCallbackInfo<v8::Value>;

    /**
     * @brief Native function invoked by a V8 callback.
     */
    using CallbackFunction = std::function<void(const CallInfo&)>;

    struct Callback;

    /**
     * @brief Staged and published callbacks with stable addresses and order.
     */
    using CallbackList = std::list<std::unique_ptr<Callback>>;

    /**
     * @brief Process optional debugger traffic before user code runs.
     * @pre The outermost interpreter context is entered.
     */
    void DispatchDebugger();

    /**
     * @brief Retains a callable at a stable address while its JavaScript function is reachable.
     */
    struct Callback {
        /**
         * @brief Create a staging record for the callable.
         * @param function Callable moved into this entry.
         */
        explicit Callback(CallbackFunction&& function);

        /**
         * @brief Clear the weak function handle during V8's first GC pass.
         * @param info Collected function's callback record.
         */
        static void ResetHandle(const v8::WeakCallbackInfo<Callback>& info);

        /**
         * @brief Callable dispatched when the function runs.
         */
        CallbackFunction function_;

        /**
         * @brief Weak wrapper for functions. Class templates have runtime lifetime.
         */
        v8::Global<v8::Function> wrapper_;

        /**
         * @brief Runtime owning the entry after publication.
         */
        Runtime* owner_ = nullptr;

        /**
         * @brief Iterator retained across staging and publication using list splice.
         */
        CallbackList::iterator entry_;
    };

    /**
     * @brief Resolve a persistent object or select the context's global object.
     * @param context Entered context.
     * @param target Persistent object handle, or null for the global object.
     * @return Receiver in the current handle scope.
     */
    [[nodiscard]] v8::Local<v8::Object> ResolveTarget(
        v8::Local<v8::Context> context,
        const ObjectHandle*    target) const;

    /**
     * @brief Pin an object and register its persistent handle for isolate teardown.
     * @param value Object produced by a script or property lookup.
     * @return Handle to the pinned object.
     */
    [[nodiscard]] Object RetainObject(v8::Local<v8::Value> value);

    /**
     * @brief Retain a V8 object for a new C++ handle.
     * @param value Local value in this isolate's context.
     * @return Registered persistent object handle.
     */
    [[nodiscard]] std::shared_ptr<ObjectHandle> RetainHandle(v8::Local<v8::Value> value);

    /**
     * @brief Pin the storage of a fixed, live, writable ArrayBuffer in the entered context.
     * @param value Borrowed engine value.
     * @return Shared access to the original bytes.
     * @throws std::runtime_error If the value cannot provide stable writable storage.
     */
    [[nodiscard]] ArrayBuffer PinBuffer(v8::Local<v8::Value> value);

    /**
     * @brief Create a new JS wrapper sharing an existing native buffer's storage.
     * @param buffer Storage borrowed until the wrapper obtains its own reference.
     * @return ArrayBuffer in the active context.
     */
    [[nodiscard]] v8::Local<v8::ArrayBuffer> OpenBuffer(const ArrayBuffer& buffer);

    /**
     * @brief Lift copied data or a retained handle into this isolate.
     * @param context Entered context.
     * @param value Borrowed data or object handle.
     * @return Local handle in the current scope.
     */
    [[nodiscard]] v8::Local<v8::Value> OpenValue(
        v8::Local<v8::Context> context,
        const NativeValue&     value);

    /**
     * @brief Open a persistent handle only if it belongs to this live interpreter.
     * @param object Retained JavaScript object.
     * @return Original object in the current handle scope.
     */
    [[nodiscard]] v8::Local<v8::Object> OpenObject(const std::shared_ptr<ObjectHandle>& object);

    /**
     * @brief Dispatch a V8 call with a direct function or a method receiver.
     * @param context Entered context.
     * @param target Function or method receiver, or null for a named global call.
     * @param method Named property or no name for a direct call.
     * @param arguments Borrowed copied data and object handles.
     * @param construct Whether to invoke the target as a constructor.
     * @return Raw result in the current V8 scope.
     */
    [[nodiscard]] v8::Local<v8::Value> InvokeJavaScript(
        v8::Local<v8::Context>          context,
        const ObjectHandle*             target,
        std::optional<std::string_view> method,
        std::span<const NativeValue>    arguments,
        bool                            construct = false);

    /**
     * @brief Assemble an object and stage its native callbacks for publication.
     * @param context Entered V8 context.
     * @param fields Named properties to install in declaration order.
     * @param pending Callback storage owned by the caller until publication succeeds.
     * @param attributes Property flags for the assembled object.
     * @return Object in the active handle scope.
     */
    [[nodiscard]] v8::Local<v8::Object> BuildObject(
        v8::Local<v8::Context>   context,
        std::span<const Binding> fields,
        CallbackList&            pending,
        v8::PropertyAttribute    attributes);

    /**
     * @brief Dispatch a callback using stack scratch space for typical argument counts.
     * @param info Borrowed V8 call information.
     * @param function Callable receiving the argument adapter.
     * @return Native result of the call.
     */
    template <class F>
    decltype(auto) WithArguments(const CallInfo& info, F&& function);

    /**
     * @brief Pass native data or a retained object back to V8.
     * @param info Borrowed V8 call information.
     * @param result Native result whose ownership can transfer to the wrapper.
     */
    void ReturnValue(const CallInfo& info, NativeResult&& result);

    /**
     * @brief Create a native class receiver without calling its constructor again.
     * @tparam Native NativeObject reference type, which determines whether ownership can move.
     * @param context Entered V8 context.
     * @param result Native object whose ownership is copied or moved only for a new wrapper.
     * @return Instance of the registered JavaScript class, or null for an empty result.
     */
    template <class Native>
    [[nodiscard]] v8::Local<v8::Value> WrapNativeObject(
        v8::Local<v8::Context> context,
        Native&&               result);

    /**
     * @brief Find a live wrapper with the same exact C++ type, address and ownership.
     * @param object Incoming instance, whose ownership can be shared with a borrowed wrapper.
     * @return Existing wrapper, or an empty handle if it needs to be created.
     */
    [[nodiscard]] v8::Local<v8::Object> FindNativeWrapper(const NativeObject& object);

    /**
     * @brief Share native ownership from a JS argument of the registered class.
     * @param value JS argument, which may be null or undefined.
     * @param nativeType Exact native type expected by the callback.
     * @return Shared ownership or an empty pointer for nullish input.
     */
    [[nodiscard]] std::shared_ptr<void> UnwrapNativeObject(
        v8::Local<v8::Value> value,
        const void*          nativeType);

    /**
     * @brief Release native captures and instances after their V8 GC callbacks have returned.
     */
    void DrainCollected();

    /**
     * @brief Release instances retired by V8, including during a long-running script.
     */
    void DrainCollectedInstances();

    /**
     * @brief Queue this context for cleanup using allocation-free GC bookkeeping.
     */
    void QueueCollected() noexcept;

    /**
     * @brief Remove this context from the isolate's cleanup queue if present.
     */
    void UnqueueCollected() noexcept;

    /**
     * @brief Release collected resources for all sibling contexts outside V8 GC.
     */
    void DrainIsolateCollected();

    /**
     * @brief Finish pending weak callbacks at the outermost C++ entry point.
     */
    void FinishJavaScript();

    /**
     * @brief Reset a persistent object handle before its C++ owner is released.
     * @param handle Handle to reset and unregister.
     */
    void ReleaseHandle(ObjectHandle& handle) noexcept;

    /**
     * @brief Create a V8 function backed by a stable staged callback.
     * @param context Entered context.
     * @param name JavaScript function name.
     * @param pending Staging list retained only when publication succeeds.
     * @param callback Native function moved into the list.
     * @return V8 function in the current handle scope.
     */
    [[nodiscard]] v8::Local<v8::Function> MakeFunction(
        v8::Local<v8::Context> context,
        v8::Local<v8::String>  name,
        CallbackList&          pending,
        CallbackFunction&&     callback);

    /**
     * @brief Invoke a stable native callback and translate exceptions at the V8 boundary.
     * @param info V8 arguments, receiver and callback data.
     */
    static void Dispatch(const CallInfo& info);

    /**
     * @brief Associate a native instance with its JavaScript receiver.
     * @param receiver Newly constructed JavaScript object.
     * @param object Native type and ownership to attach to the wrapper.
     * @param classId Stable identity of the registered constructor.
     */
    void AttachInstance(v8::Local<v8::Object> receiver, NativeObject&& object, const void* classId);

    /**
     * @brief Shared V8 heap retained until this context has released its handles.
     */
    std::shared_ptr<IsolateState> isolate_state_;

    /**
     * @brief Borrowed isolate pointer used by the runtime's hot paths.
     */
    v8::Isolate* isolate_ = nullptr;

    /**
     * @brief Microtasks owned by this context and detached before it closes.
     */
    std::unique_ptr<v8::MicrotaskQueue> microtasks_;

    /**
     * @brief Persistent context that preserves globals across evaluations.
     */
    v8::Global<v8::Context> context_;

    /**
     * @brief Original Reflect.set, retained independently of changes to script globals.
     */
    v8::Global<v8::Function> reflect_set_;

    /**
     * @brief Shares the observer with any notification already in progress.
     */
    std::shared_ptr<Interpreter::ExceptionHandler> exception_handler_;

    /**
     * @brief Callback storage kept stable until the isolate has been disposed.
     */
    CallbackList callbacks_;

    /**
     * @brief Retains native objects published directly as globals.
     */
    std::vector<std::shared_ptr<void>> objects_;

    /**
     * @brief Index by native address, with stable records and weak JS wrapper handles.
     */
    std::unordered_multimap<const void*, NativeInstance> instances_;

    /**
     * @brief Number of records whose JS wrapper has not been collected.
     */
    std::size_t live_instances_ = 0;

    /**
     * @brief First successfully published JavaScript class for each native result type.
     */
    std::unordered_map<const void*, RegisteredClass> registered_classes_;

    /**
     * @brief Live object handles reset before isolate teardown.
     */
    std::unordered_set<ObjectHandle*> handles_;

    /**
     * @brief Collects callbacks that are no longer reachable in JavaScript.
     */
    CallbackList retired_callbacks_;

    /**
     * @brief Head of the queue of records to release after V8 leaves garbage collection.
     */
    NativeInstance* retired_instances_ = nullptr;

    /**
     * @brief Next context pending cleanup, with a link back for constant-time removal.
     */
    Runtime*  next_collected_ = nullptr;
    Runtime** collected_link_ = nullptr;

    /**
     * @brief Borrows the optional Inspector attached to this isolate until it detaches.
     */
    Inspector::Session* inspector_ = nullptr;

    /**
     * @brief Dispatch entry supplied by Inspector so the runtime can link independently.
     */
    void (*dispatch_inspector_)(Inspector::Session&) = nullptr;
};

}  // namespace XOS::Interpreter::Detail

#endif  // Engine backend

#endif  // COMPONENTS_INTERPRETER_RUNTIME_H
