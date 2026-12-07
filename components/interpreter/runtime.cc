/**
 * @file runtime.cc
 * @brief Implements per-isolate evaluation, binding and V8 process initialization.
 */

#include "runtime.h"

#include "native-instance.h"
#include "object-handle.h"
#include "value-conversion.h"

#include <libplatform/libplatform.h>

#include <algorithm>
#include <array>
#include <limits>

namespace XOS::Interpreter::Detail {
namespace {

/**
 * @brief Initializes the shared V8 platform and shuts it down after all interpreters.
 */
class Platform final {
public:

    /**
     * @brief Set up V8 and initialize ICU data linked into the selected SDK.
     */
    Platform() : platform_(v8::platform::NewDefaultPlatform()) {
        if (!v8::V8::InitializeICU()) {
            throw std::runtime_error("could not initialize V8 ICU data");
        }
        v8::V8::InitializePlatform(platform_.get());
        if (!v8::V8::Initialize()) {
            v8::V8::DisposePlatform();
            throw std::runtime_error("could not initialize V8");
        }
    }

    /**
     * @brief Shut down V8 before releasing the shared platform's worker threads.
     */
    ~Platform() {
        v8::V8::Dispose();
        v8::V8::DisposePlatform();
    }

    /**
     * @brief Get the platform initialized on first use, with thread-safe initialization.
     * @return Borrowed process-wide V8 platform.
     */
    static v8::Platform* Get() {
        /** @brief Process-wide platform with lifetime independent of any one interpreter. */
        static Platform shared;
        return shared.platform_.get();
    }

private:

    /**
     * @brief V8's platform for background jobs and isolate foreground tasks.
     */
    std::unique_ptr<v8::Platform> platform_;
};

}  // namespace

/**
 * @brief Enters an isolate and a context in the order required by V8.
 */
struct ContextScope {
    /**
     * @brief Lock the runtime and start local handles and exception handling.
     * @param runtime Owner of the V8 context and its pending GC callbacks.
     */
    explicit ContextScope(Runtime& runtime)
        : runtime_(runtime),
          lock_(runtime.isolate_),
          isolate_scope_(runtime.isolate_),
          handles_(runtime.isolate_),
          context_(runtime.context_.Get(runtime.isolate_)),
          context_scope_(context_),
          errors_(runtime.isolate_) {
        ++runtime_.scope_depth_;
    }

    /**
     * @brief Finish pending GC work before leaving the outermost native entry.
     */
    ~ContextScope() {
        runtime_.FinishJavaScript();
        --runtime_.scope_depth_;
    }

    /** @brief Runtime kept alive by the parent operation. */
    Runtime& runtime_;

    /** @brief Acquires access until all inner scopes have exited. */
    v8::Locker lock_;

    /** @brief Sets the current isolate on the calling thread. */
    v8::Isolate::Scope isolate_scope_;

    /** @brief Releases local handles when the operation returns. */
    v8::HandleScope handles_;

    /** @brief Context handle borrowed within this scope. */
    v8::Local<v8::Context> context_;

    /** @brief Sets the runtime's context as current. */
    v8::Context::Scope context_scope_;

    /** @brief Retains JavaScript exceptions raised inside the operation. */
    v8::TryCatch errors_;
};

namespace {

/**
 * @brief Property attributes for a binding that cannot be replaced from JavaScript.
 */
constexpr auto kBindingAttributes =
    static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontDelete);

/**
 * @brief Wrap a native pointer for V8 versions with or without external pointer tags.
 * @param isolate Entered isolate.
 * @param pointer Native address retained by the runtime.
 * @return Local external handle.
 */
template <class External = v8::External>
v8::Local<External> MakeExternal(v8::Isolate* isolate, void* pointer) {
    if constexpr (requires { External::New(isolate, pointer, 0); }) {
        return External::New(isolate, pointer, 0);
    } else {
        return External::New(isolate, pointer);
    }
}

/**
 * @brief Recover an address using the external handle's default tag.
 * @param external V8 wrapper for a runtime-owned pointer.
 * @return Borrowed native pointer.
 */
template <class External>
void* ReadExternal(v8::Local<External> external) {
    if constexpr (requires { external->Value(0); }) {
        return external->Value(0);
    } else {
        return external->Value();
    }
}

/**
 * @brief Validate an unused own property name without modifying the object.
 * @param isolate Entered isolate.
 * @param context Entered context.
 * @param target Destination object.
 * @param name Nonempty unused property name.
 * @return Name in the current handle scope.
 */
v8::Local<v8::String> CheckName(
    v8::Isolate*           isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Object>  target,
    std::string_view       name) {
    if (name.empty()) {
        throw std::invalid_argument("JavaScript binding name is empty");
    }
    // A Proxy trap can retain a staged function even when publishing the property fails.
    if (target->IsProxy()) {
        throw std::invalid_argument("cannot bind properties on a JavaScript Proxy");
    }

    /** @brief Key checked against the target's existing own properties. */
    const auto key = MakeString(isolate, name);
    if (target->HasOwnProperty(context, key).FromMaybe(true)) {
        throw std::invalid_argument("JavaScript binding already exists: " + std::string(name));
    }
    return key;
}

/**
 * @brief Publish a completed binding on a JavaScript object.
 * @param context Entered context.
 * @param target Object receiving the binding.
 * @param key Validated property name.
 * @param value Fully constructed binding.
 * @param attributes Property flags applied to the new own property.
 */
void DefineBinding(
    v8::Local<v8::Context> context,
    v8::Local<v8::Object>  target,
    v8::Local<v8::String>  key,
    v8::Local<v8::Value>   value,
    v8::PropertyAttribute  attributes = kBindingAttributes) {
    if (!target->DefineOwnProperty(context, key, value, attributes).FromMaybe(false)) {
        throw std::runtime_error("could not define JavaScript binding");
    }
}

/**
 * @brief Format a JavaScript exception as an error with source location.
 * @param scope Active V8 context and catcher.
 * @param isolate Entered isolate.
 * @param sourceName Fallback script name when V8 did not attach a source location.
 * @param fallback Native error message when there is no JavaScript exception.
 * @return Owned diagnostic message.
 */
std::string DescribeError(
    ContextScope&    scope,
    v8::Isolate*     isolate,
    std::string_view sourceName,
    const char*      fallback) {
    /** @brief Script origin used if V8 does not provide a resource name. */
    std::string location(sourceName);

    /** @brief V8's exception message, which can be empty on native failures. */
    const auto message = scope.errors_.Message();
    if (message.IsEmpty()) {
        return location + ": " + fallback;
    }

    /** @brief Origin of the actual failing script and its one-based line number. */
    const auto resource = message->GetScriptResourceName();
    if (!resource.IsEmpty() && resource->IsString()) {
        location = ReadString(isolate, resource.As<v8::String>());
    }
    if (const auto line = message->GetLineNumber(scope.context_).FromMaybe(0); line > 0) {
        location += ":" + std::to_string(line);
    }
    return location + ": " + ReadString(isolate, message->Get());
}

/**
 * @brief Compile and run JavaScript in an entered context.
 * @param isolate Entered isolate.
 * @param context Entered context.
 * @param script Borrowed JavaScript source.
 * @param sourceName Borrowed script origin.
 * @return Local V8 handle to the completion value.
 */
v8::Local<v8::Value> RunScript(
    v8::Isolate*           isolate,
    v8::Local<v8::Context> context,
    std::string_view       script,
    std::string_view       sourceName) {
    /** @brief Script origin and compiled source held in the current V8 handle scope. */
    v8::ScriptOrigin origin(MakeString(isolate, sourceName));
    const auto       compiled =
        RequireLocal(v8::Script::Compile(context, MakeString(isolate, script), &origin));
    return RequireLocal(compiled->Run(context));
}

/**
 * @brief Dispose an isolate after notifying the shared platform.
 * @param isolate Owned isolate with no active scope or locker.
 */
void DisposeIsolate(v8::Isolate* isolate) {
    v8::platform::NotifyIsolateShutdown(Platform::Get(), isolate);
    isolate->Dispose();
}

}  // namespace

/**
 * @brief Run a callback with lazy access to its JavaScript arguments.
 * @param info V8 call information borrowed for this invocation.
 * @param function Native callback receiving a typed argument adapter.
 * @return Native callback result.
 */
template <class F>
decltype(auto) Runtime::WithArguments(const CallInfo& info, F&& function) {
    return std::forward<F>(function)(
        NativeArguments(*this, &info, static_cast<std::size_t>(info.Length())));
}

/**
 * @brief Pass the native result back into the currently active JavaScript call.
 * @param info V8 call information.
 * @param result Transferred data, retained JavaScript object or native class instance.
 */
void Runtime::ReturnValue(const CallInfo& info, NativeResult&& result) {
    const auto context = isolate_->GetCurrentContext();
    if (const auto* data = std::get_if<Value>(&result)) {
        info.GetReturnValue().Set(ToJavaScript(isolate_, context, *data));
    } else if (auto* object = std::get_if<NativeObject>(&result)) {
        info.GetReturnValue().Set(WrapNativeObject(context, std::move(*object)));
    } else {
        info.GetReturnValue().Set(OpenObject(std::get<std::shared_ptr<ObjectHandle>>(result)));
    }
}

/**
 * @brief Create the isolate and the default context for this runtime.
 */
Runtime::Runtime() {
    Platform::Get();
    allocator_.reset(v8::ArrayBuffer::Allocator::NewDefaultAllocator());

    /** @brief Creation options binding ArrayBuffer allocation to this runtime. */
    v8::Isolate::CreateParams parameters;
    parameters.array_buffer_allocator = allocator_.get();
    isolate_                          = v8::Isolate::New(parameters);
    if (!isolate_) {
        throw std::runtime_error("could not create V8 isolate");
    }

    try {
        /** @brief Scopes necessary while creating the first context. */
        v8::Locker         lock(isolate_);
        v8::Isolate::Scope isolateScope(isolate_);
        v8::HandleScope    handles(isolate_);

        /** @brief Initial context retained for the lifetime of the interpreter. */
        const auto context = v8::Context::New(isolate_);
        if (context.IsEmpty()) {
            throw std::runtime_error("could not create V8 context");
        }

        /**
         * @brief Capture the assignment intrinsic before a script can replace it.
         */
        v8::Context::Scope entered(context);
        const auto         reflect =
            RequireLocal(context->Global()->Get(context, MakeString(isolate_, "Reflect")));
        if (!reflect->IsObject()) {
            throw std::runtime_error("V8 context is missing Reflect");
        }
        const auto set =
            RequireLocal(reflect.As<v8::Object>()->Get(context, MakeString(isolate_, "set")));
        if (!set->IsFunction()) {
            throw std::runtime_error("V8 context is missing Reflect.set");
        }
        reflect_set_.Reset(isolate_, set.As<v8::Function>());
        context_.Reset(isolate_, context);
    } catch (...) {
        DisposeIsolate(isolate_);
        throw;
    }
}

/**
 * @brief Reset persistent handles before disposing V8 and releasing C++ callback data.
 */
Runtime::~Runtime() {
    {
        /** @brief Isolate access while the runtime resets its persistent handles. */
        v8::Locker lock(isolate_);
        for (auto& instance : instances_) {
            instance.wrapper_.Reset();
        }
        for (auto* handle : handles_) {
            handle->object_.Reset();
        }
        for (auto& callback : callbacks_) {
            callback->wrapper_.Reset();
        }
        registered_classes_.clear();
        reflect_set_.Reset();
        context_.Reset();
    }
    DisposeIsolate(isolate_);
    DrainCollected();
}

/**
 * @brief Ask V8 to collect unreachable objects and flush completed release callbacks.
 */
void Runtime::CollectGarbage() {
    /** @brief Holds the isolate during collection and processes deferred releases on exit. */
    ContextScope scope(*this);
    isolate_->LowMemoryNotification();
}

/**
 * @brief Capture V8 heap accounting and native binding counts without running a collection.
 * @return Per-isolate memory snapshot.
 */
MemoryStats Runtime::GetMemoryStats() const {
    /** @brief Enters the isolate long enough to query the counters. */
    v8::Locker         lock(isolate_);
    v8::Isolate::Scope scope(isolate_);

    /** @brief Counters as reported by the V8 heap. */
    v8::HeapStatistics statistics;
    isolate_->GetHeapStatistics(&statistics);
    return {
        .used_heap_bytes_            = statistics.used_heap_size(),
        .total_heap_bytes_           = statistics.total_heap_size(),
        .physical_heap_bytes_        = statistics.total_physical_size(),
        .heap_limit_bytes_           = statistics.heap_size_limit(),
        .external_bytes_             = statistics.external_memory(),
        .malloced_bytes_             = statistics.malloced_memory(),
        .peak_malloced_bytes_        = statistics.peak_malloced_memory(),
        .used_global_handles_bytes_  = statistics.used_global_handles_size(),
        .total_global_handles_bytes_ = statistics.total_global_handles_size(),
        .native_contexts_            = statistics.number_of_native_contexts(),
        .detached_contexts_          = statistics.number_of_detached_contexts(),
        .retained_object_handles_    = handles_.size(),
        .native_instances_           = instances_.size(),
    };
}

/**
 * @brief Dispatch through the optional Inspector at an outermost entry.
 */
void Runtime::DispatchDebugger() {
    // Inspector commands can call back into the runtime. The outer scope owns dispatch.
    if (inspector_ && scope_depth_ == 1) {
        dispatch_inspector_(*inspector_);
    }
}

/**
 * @brief Run a script and copy its completion value if requested.
 * @param script Borrowed UTF-8 source.
 * @param sourceName Borrowed origin name.
 * @param copyResult Whether to translate the completion value.
 * @param fields Optional selection of top-level result properties.
 * @return Owned completion value or null when discarded.
 */
Value Runtime::Evaluate(
    std::string_view script,
    std::string_view sourceName,
    bool             copyResult,
    FieldSelection   fields) {
    /** @brief Context access and exception capture for compilation, execution and conversion. */
    ContextScope scope(*this);
    try {
        DispatchDebugger();

        /**
         * @brief Completion value inspected only for callers requesting data.
         */
        const auto result = RunScript(isolate_, scope.context_, script, sourceName);
        return copyResult ? FromJavaScript(isolate_, scope.context_, result, fields) : Value{};
    } catch (const std::exception& error) {
        throw std::runtime_error(DescribeError(scope, isolate_, sourceName, error.what()));
    }
}

/**
 * @brief Run a script and preserve the identity of its resulting object.
 * @param script Borrowed JavaScript source.
 * @param sourceName Borrowed origin name.
 * @return Persistent C++ handle to the script result.
 */
Object Runtime::EvaluateObject(std::string_view script, std::string_view sourceName) {
    /** @brief Context access and exception capture for compilation and execution. */
    ContextScope scope(*this);
    try {
        DispatchDebugger();
        auto object = RetainObject(RunScript(isolate_, scope.context_, script, sourceName));
        return object;
    } catch (const std::exception& error) {
        throw std::runtime_error(DescribeError(scope, isolate_, sourceName, error.what()));
    }
}

/**
 * @brief Select the object for a property operation.
 * @param context Entered context.
 * @param target Optional persistent destination.
 * @return Local handle to the destination or global object.
 */
v8::Local<v8::Object> Runtime::ResolveTarget(
    v8::Local<v8::Context> context,
    const ObjectHandle*    target) const {
    return target ? target->object_.Get(isolate_) : context->Global();
}

/**
 * @brief Unregister and reset an object handle while the isolate is alive.
 * @param handle C++ handle whose last owner is releasing it.
 */
void Runtime::ReleaseHandle(ObjectHandle& handle) noexcept {
    /** @brief Holds isolate access until the persistent handle is cleared. */
    v8::Locker lock(isolate_);
    handle.object_.Reset();
    handles_.erase(&handle);
}

/**
 * @brief Resolve and retain a JavaScript object by identity.
 * @param name Property containing the object.
 * @param target Parent object, or null for the global object.
 * @return Owned C++ handle to the selected JavaScript object.
 */
Object Runtime::ResolveObject(std::string_view name, const ObjectHandle* target) {
    /** @brief Enters the context and retains exceptions from property access. */
    ContextScope scope(*this);
    try {
        /** @brief Property selected on the parent object or global object. */
        return RetainObject(RequireLocal(ResolveTarget(scope.context_, target)
                                             ->Get(scope.context_, MakeString(isolate_, name))));
    } catch (const std::exception& error) {
        throw std::runtime_error(DescribeError(scope, isolate_, name, error.what()));
    }
}

/**
 * @brief Retain the object selected by a script or a property access.
 * @param value Local handle in the current context.
 * @return C++ handle whose persistent object is cleared during runtime teardown.
 */
Object Runtime::RetainObject(v8::Local<v8::Value> value) {
    return Object(RetainHandle(value));
}

/**
 * @brief Allocate and register a handle for an actual JavaScript object.
 * @param value Local value in the current context.
 * @return Strong object handle and weak runtime ownership.
 */
std::shared_ptr<ObjectHandle> Runtime::RetainHandle(v8::Local<v8::Value> value) {
    if (!value->IsObject()) {
        throw std::runtime_error("JavaScript value is not an object");
    }

    /** @brief Strong JavaScript handle with weak ownership of its runtime. */
    auto handle =
        std::make_shared<ObjectHandle>(weak_from_this(), isolate_, value.As<v8::Object>());
    handles_.insert(handle.get());
    return handle;
}

/**
 * @brief Copy a JavaScript property out of the current context.
 * @param name Property to read.
 * @param target Parent object, or null for the global object.
 * @param fields Optional selection of top-level result properties.
 * @return Owned copy of the property.
 */
Value Runtime::ReadProperty(
    std::string_view    name,
    const ObjectHandle* target,
    FieldSelection      fields) {
    /** @brief Enters the context and retains exceptions from property access. */
    ContextScope scope(*this);
    try {
        return FromJavaScript(
            isolate_,
            scope.context_,
            RequireLocal(ResolveTarget(scope.context_, target)
                             ->Get(scope.context_, MakeString(isolate_, name))),
            fields);
    } catch (const std::exception& error) {
        throw std::runtime_error(DescribeError(scope, isolate_, name, error.what()));
    }
}

/**
 * @brief Release native resources that V8 has finished collecting.
 */
void Runtime::DrainCollected() {
    if (retired_callbacks_.empty() && retired_instances_.empty()) {
        return;
    }

    /** @brief Detach pending releases first so destructors can safely reenter the runtime. */
    CallbackList retired;
    retired.splice(retired.end(), retired_callbacks_);
    std::list<NativeInstance> instances;
    instances.splice(instances.end(), retired_instances_);
}

/**
 * @brief Service second-pass callbacks scheduled on V8's foreground queue.
 */
void Runtime::FinishJavaScript() {
    if (scope_depth_ != 1) {
        return;
    }
    if (pending_weak_callbacks_ != 0) {
        /** @brief Isolates errors produced by unrelated foreground tasks from the caller's result.
         */
        v8::TryCatch taskErrors(isolate_);

        // V8 can post the second weak callback pass as a foreground task after an ordinary GC.
        while (pending_weak_callbacks_ != 0 &&
               v8::platform::PumpMessageLoop(Platform::Get(), isolate_)) {
        }
    }
    DrainCollected();
}

/**
 * @brief Convert data or use the original V8 handle of a shared JavaScript object.
 * @param context Entered context.
 * @param value Native data or a persistent handle.
 * @return A local value belonging to this isolate.
 */
v8::Local<v8::Value> Runtime::OpenValue(v8::Local<v8::Context> context, const NativeValue& value) {
    if (const auto* data = std::get_if<Value>(&value)) {
        return ToJavaScript(isolate_, context, *data);
    }
    if (const auto* bytes = std::get_if<std::span<const std::byte>>(&value)) {
        return MakeArrayBuffer(isolate_, *bytes);
    }

    return OpenObject(std::get<std::shared_ptr<ObjectHandle>>(value));
}

/**
 * @brief Validate a persistent handle before accessing the object it owns.
 * @param object Persistent JavaScript object.
 * @return Original object in the current isolate.
 */
v8::Local<v8::Object> Runtime::OpenObject(const std::shared_ptr<ObjectHandle>& object) {
    if (!object || object->LockRuntime().get() != this) {
        throw std::invalid_argument("JavaScript object belongs to another or expired interpreter");
    }
    return object->object_.Get(isolate_);
}

/**
 * @brief Copy the retained object's data without re-resolving its original property.
 * @param target Object whose data should be copied.
 * @param fields Optional selection of top-level result properties.
 * @return Owned transfer value.
 */
Value Runtime::ReadObject(const ObjectHandle& target, FieldSelection fields) {
    /** @brief Context scope for reading the object's data and any JavaScript getters. */
    ContextScope scope(*this);
    try {
        return FromJavaScript(isolate_, scope.context_, target.object_.Get(isolate_), fields);
    } catch (const std::exception& error) {
        throw std::runtime_error(DescribeError(scope, isolate_, "<object>", error.what()));
    }
}

/**
 * @brief Create a JavaScript object without binding a global name.
 * @param data Native value to convert in the current isolate.
 * @return Persistent handle to the new object.
 */
Object Runtime::CreateObject(const Value& data) {
    /**
     * @brief Entered context and catch scope for V8 allocations and property creation.
     */
    ContextScope scope(*this);
    try {
        return RetainObject(ToJavaScript(isolate_, scope.context_, data));
    } catch (const std::exception& error) {
        throw std::runtime_error(DescribeError(scope, isolate_, "<to object>", error.what()));
    }
}

/**
 * @brief Serialize directly from the V8 heap without snapshotting the object to a transfer value.
 * @param target Object to serialize.
 * @param indentation Spaces per level, clamped to ten.
 * @return Owned UTF-8 JSON document.
 */
std::string Runtime::StringifyObject(const ObjectHandle& target, unsigned indentation) {
    /**
     * @brief Context and exception scope for getter and toJSON calls made by V8.
     */
    ContextScope scope(*this);
    try {
        DispatchDebugger();

        /**
         * @brief Optional indentation and serialized output in the current V8 scope.
         */
        v8::Local<v8::String> gap;
        if (indentation != 0) {
            gap = MakeString(isolate_, std::string(std::min(indentation, 10u), ' '));
        }
        v8::Local<v8::String> output;
        if (!v8::JSON::Stringify(scope.context_, target.object_.Get(isolate_), gap)
                 .ToLocal(&output)) {
            throw std::runtime_error("JavaScript value did not produce JSON");
        }

        /**
         * @brief JSON text, excluding the stringified representation of an undefined result.
         */
        auto text = ReadString(isolate_, output);
        if (text == "undefined") {
            throw std::runtime_error("JavaScript value did not produce JSON");
        }
        return text;
    } catch (const std::exception& error) {
        throw std::runtime_error(DescribeError(scope, isolate_, "<to JSON>", error.what()));
    }
}

/**
 * @brief Check whether the retained object is callable.
 * @param target Persistent object to inspect.
 * @return True if V8 supports calling the object.
 */
bool Runtime::IsCallable(const ObjectHandle& target) {
    /** @brief Context scope for accessing the persistent handle. */
    ContextScope scope(*this);
    return target.object_.Get(isolate_)->IsCallable();
}

/**
 * @brief Invoke a retained JavaScript function or named method within the active context.
 * @param context Entered V8 context.
 * @param target Function or method receiver, or null for a named global call.
 * @param method Named property or no name for a direct call.
 * @param arguments Native data or object handles borrowed until the call returns.
 * @param construct Whether to invoke the target as a constructor.
 * @return Local completion value.
 */
v8::Local<v8::Value> Runtime::InvokeJavaScript(
    v8::Local<v8::Context>          context,
    const ObjectHandle*             target,
    std::optional<std::string_view> method,
    std::span<const NativeValue>    arguments,
    bool                            construct) {
    /** @brief Receiver and callable. A direct function call uses an undefined receiver. */
    const auto           object   = ResolveTarget(context, target);
    v8::Local<v8::Value> callable = object;
    v8::Local<v8::Value> receiver = v8::Undefined(isolate_);
    if (method) {
        callable = RequireLocal(object->Get(context, MakeString(isolate_, *method)));
        receiver = object;
    }
    if (!callable->IsObject() || !(construct ? callable.As<v8::Object>()->IsConstructor()
                                             : callable.As<v8::Object>()->IsCallable())) {
        throw std::invalid_argument(
            construct ? "JavaScript value is not a constructor"
                      : "JavaScript value is not callable");
    }
    if (arguments.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("too many JavaScript call arguments");
    }

    /** @brief Local handle array, using the stack for typical JavaScript calls. */
    std::array<v8::Local<v8::Value>, 8> inlineArguments;
    std::vector<v8::Local<v8::Value>>   largeArguments;
    std::span<v8::Local<v8::Value>>     values(inlineArguments);
    if (arguments.size() > values.size()) {
        largeArguments.resize(arguments.size());
        values = largeArguments;
    }
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        values[index] = OpenValue(context, arguments[index]);
    }
    if (construct) {
        return RequireLocal(callable.As<v8::Object>()->CallAsConstructor(
            context, static_cast<int>(arguments.size()), values.data()));
    }
    return RequireLocal(callable.As<v8::Object>()->CallAsFunction(
        context, receiver, static_cast<int>(arguments.size()), values.data()));
}

/**
 * @brief Run a retained function and optionally copy its return value.
 * @param target Function or method receiver, or null for a named global call.
 * @param method Named method or no name for a direct call.
 * @param arguments Borrowed argument list.
 * @param copyResult Whether the caller requests a data snapshot.
 * @param fields Optional selection of top-level result properties.
 * @return Owned result or null if discarded.
 */
Value Runtime::CallValue(
    const ObjectHandle*             target,
    std::optional<std::string_view> method,
    std::span<const NativeValue>    arguments,
    bool                            copyResult,
    FieldSelection                  fields) {
    /** @brief Context scope capturing JavaScript exceptions during lookup and execution. */
    ContextScope scope(*this);
    try {
        DispatchDebugger();
        /** @brief Completion data copied before V8 clears its handle scope. */
        const auto result = InvokeJavaScript(scope.context_, target, method, arguments);
        auto       value =
            copyResult ? FromJavaScript(isolate_, scope.context_, result, fields) : Value{};
        return value;
    } catch (const std::exception& error) {
        throw std::runtime_error(
            DescribeError(scope, isolate_, method.value_or("<call>"), error.what()));
    }
}

/**
 * @brief Run a retained function and keep the original returned JavaScript object.
 * @param target Function or method receiver, or null for a named global call.
 * @param method Named method or no name for a direct call.
 * @param arguments Borrowed argument list.
 * @param construct Whether to invoke the target as a constructor.
 * @return Handle to the completion object.
 */
Object Runtime::CallObject(
    const ObjectHandle*             target,
    std::optional<std::string_view> method,
    std::span<const NativeValue>    arguments,
    bool                            construct) {
    /** @brief Context scope capturing JavaScript exceptions during lookup and execution. */
    ContextScope scope(*this);
    try {
        DispatchDebugger();
        /** @brief Object result pinned before releasing collected callbacks. */
        auto object =
            RetainObject(InvokeJavaScript(scope.context_, target, method, arguments, construct));
        return object;
    } catch (const std::exception& error) {
        throw std::runtime_error(DescribeError(
            scope, isolate_, method.value_or(construct ? "<new>" : "<call>"), error.what()));
    }
}

/**
 * @brief Assign a property and report rejection and JavaScript exceptions to the caller.
 * @param name Property name.
 * @param value Native data or an object from this interpreter.
 * @param target Destination object, or null for a global.
 */
void Runtime::AssignValue(
    std::string_view    name,
    const NativeValue&  value,
    const ObjectHandle* target) {
    /**
     * @brief V8 context for converting the value and invoking setters or proxy traps.
     */
    ContextScope scope(*this);
    try {
        /**
         * @brief Reflect.set arguments prepared before any JavaScript callbacks run.
         */
        v8::Local<v8::Value> arguments[]{
            ResolveTarget(scope.context_, target),
            MakeString(isolate_, name),
            OpenValue(scope.context_, value)};
        DispatchDebugger();
        const auto result = RequireLocal(reflect_set_.Get(isolate_)->Call(
            scope.context_, v8::Undefined(isolate_), 3, arguments));
        if (!result->IsTrue()) {
            throw std::runtime_error("JavaScript property assignment was rejected");
        }
    } catch (const std::exception& error) {
        throw std::runtime_error(DescribeError(scope, isolate_, name, error.what()));
    }
}

/**
 * @brief Bind native data or an existing JavaScript object as a property.
 * @param name Nonempty unused JavaScript name.
 * @param value Native data or an object from the same interpreter.
 * @param target Destination object, or null for a global.
 */
void Runtime::PublishValue(
    std::string_view    name,
    const NativeValue&  value,
    const ObjectHandle* target) {
    /** @brief Current context, destination and validated property key. */
    ContextScope scope(*this);
    const auto   destination = ResolveTarget(scope.context_, target);
    const auto   key         = CheckName(isolate_, scope.context_, destination, name);
    DefineBinding(scope.context_, destination, key, OpenValue(scope.context_, value));
}

/**
 * @brief Create a non-constructible V8 function backed by a staged callback.
 * @param context Entered context.
 * @param name Function name exposed to JavaScript.
 * @param pending List holding staged callbacks at stable addresses.
 * @param callback Native callback moved into its staging entry.
 * @return V8 function ready to publish.
 */
v8::Local<v8::Function> Runtime::MakeFunction(
    v8::Local<v8::Context> context,
    v8::Local<v8::String>  name,
    CallbackList&          pending,
    CallbackFunction&&     callback) {
    /** @brief Stable staging entry that survives splice into the runtime's list. */
    auto entry = pending.insert(pending.end(), std::make_unique<Callback>(std::move(callback)));

    /** @brief JavaScript function dispatching through the stable callback. */
    const auto function = RequireLocal(
        v8::Function::New(
            context,
            Dispatch,
            MakeExternal(isolate_, entry->get()),
            0,
            v8::ConstructorBehavior::kThrow));
    function->SetName(name);
    (*entry)->owner_ = this;
    (*entry)->entry_ = entry;
    (*entry)->wrapper_.Reset(isolate_, function);
    (*entry)->wrapper_.SetWeak(
        entry->get(), Callback::ResetHandle, v8::WeakCallbackType::kParameter);
    return function;
}

/**
 * @brief Store the callable in its final, stable list node.
 * @param function Native callable moved into this callback record.
 */
Runtime::Callback::Callback(CallbackFunction&& function) : function_(std::move(function)) {
}

/**
 * @brief Clear the persistent handle before V8 leaves its first weak callback pass.
 * @param info Collected function's callback record.
 */
void Runtime::Callback::ResetHandle(const v8::WeakCallbackInfo<Callback>& info) {
    /** @brief Callback being cleared before the deferred release may run. */
    auto* callback = info.GetParameter();
    callback->wrapper_.Reset();
    ++callback->owner_->pending_weak_callbacks_;
    info.SetSecondPassCallback(ReleaseFunction);
}

/**
 * @brief Unlink a collected function before destructing the host's captured state.
 * @param info Collected function's callback record.
 */
void Runtime::Callback::ReleaseFunction(const v8::WeakCallbackInfo<Callback>& info) {
    /** @brief Published callback that V8 can no longer invoke. */
    auto* callback = info.GetParameter();
    --callback->owner_->pending_weak_callbacks_;

    /** @brief Entries ready to be released after V8 returns from garbage collection. */
    auto& retired = callback->owner_->retired_callbacks_;
    retired.splice(retired.end(), callback->owner_->callbacks_, callback->entry_);
}

/**
 * @brief Publish a native function with runtime-owned callback storage.
 * @param name Nonempty unused JavaScript name.
 * @param function Native function transferred into the runtime.
 * @param target Destination object, or null for a global.
 */
void Runtime::PublishFunction(
    std::string_view    name,
    NativeFunction&&    function,
    const ObjectHandle* target) {
    /** @brief Current context, destination and validated property key. */
    ContextScope scope(*this);
    const auto   destination = ResolveTarget(scope.context_, target);
    const auto   key         = CheckName(isolate_, scope.context_, destination, name);

    /** @brief Staging entry kept only if the property is published successfully. */
    CallbackList pending;
    const auto   native = MakeFunction(
        scope.context_, key, pending, [this, function = std::move(function)](const CallInfo& info) {
            ReturnValue(info, WithArguments(info, function));
        });
    DefineBinding(scope.context_, destination, key, native);
    callbacks_.splice(callbacks_.end(), pending);
}

/**
 * @brief Publish a new object containing a mixture of data and functions.
 * @param name Nonempty unused JavaScript name.
 * @param fields Borrowed field descriptors, each with a unique name.
 * @param target Destination object, or null for a global.
 */
void Runtime::PublishBindings(
    std::string_view         name,
    std::span<const Binding> fields,
    const ObjectHandle*      target) {
    /** @brief Current context, destination and validated property key. */
    ContextScope scope(*this);
    const auto   destination = ResolveTarget(scope.context_, target);
    const auto   key         = CheckName(isolate_, scope.context_, destination, name);

    /** @brief Callback storage prepared privately before the binding becomes visible. */
    CallbackList pending;
    const auto   object = BuildObject(scope.context_, fields, pending, kBindingAttributes);
    DefineBinding(scope.context_, destination, key, object);
    callbacks_.splice(callbacks_.end(), pending);
}

/**
 * @brief Create a standalone object from data and callback descriptors.
 * @param fields Named properties that are writable and configurable.
 * @return Handle that keeps the new object alive.
 */
Object Runtime::CreateObject(std::span<const Binding> fields) {
    /**
     * @brief Context access and unpublished callback storage for this object.
     */
    ContextScope scope(*this);
    CallbackList pending;
    auto         object = RetainObject(BuildObject(scope.context_, fields, pending, v8::None));
    callbacks_.splice(callbacks_.end(), pending);
    return object;
}

/**
 * @brief Assemble each property on a private object before publishing it.
 * @param context Entered V8 context.
 * @param fields Named data or functions to install.
 * @param pending Callbacks staged until the object has been published or retained.
 * @param attributes Flags to assign to each created own property.
 * @return Newly assembled object.
 */
v8::Local<v8::Object> Runtime::BuildObject(
    v8::Local<v8::Context>   context,
    std::span<const Binding> fields,
    CallbackList&            pending,
    v8::PropertyAttribute    attributes) {
    /**
     * @brief Ordinary object that cannot be observed until this operation succeeds.
     */
    const auto object = v8::Object::New(isolate_);
    for (const auto& field : fields) {
        /** @brief Field name checked on the newly assembled object. */
        const auto property = CheckName(isolate_, context, object, field.name_);
        if (const auto* data = std::get_if<NativeValue>(&field.item_)) {
            DefineBinding(context, object, property, OpenValue(context, *data), attributes);
        } else {
            /** @brief V8 function retaining its native callable independently of the descriptor. */
            const auto function = MakeFunction(
                context,
                property,
                pending,
                [this, invoke = std::get<NativeFunction>(field.item_)](const CallInfo& info) {
                    ReturnValue(info, WithArguments(info, invoke));
                });
            DefineBinding(context, object, property, function, attributes);
        }
    }
    return object;
}

/**
 * @brief Publish an existing object with methods that retain its shared instance.
 * @param name Nonempty unused JavaScript name.
 * @param object Non-null instance to retain.
 * @param methods Borrowed method descriptors.
 */
void Runtime::PublishObject(
    std::string_view              name,
    const std::shared_ptr<void>&  object,
    std::span<const NativeMethod> methods) {
    if (!object) {
        throw std::invalid_argument("native object is empty");
    }

    /** @brief Current context and validated global key. */
    ContextScope scope(*this);
    const auto   key = CheckName(isolate_, scope.context_, scope.context_->Global(), name);

    /** @brief Wrapper and callback storage staged until the global can be published. */
    const auto   wrapper = v8::Object::New(isolate_);
    CallbackList pending;
    for (const auto& method : methods) {
        /** @brief Non-constructible method bound directly to the existing C++ object. */
        const auto methodKey = MakeString(isolate_, method.name_);
        const auto function  = MakeFunction(
            scope.context_,
            methodKey,
            pending,
            [this, receiver = object.get(), invoke = method.invoke_](const CallInfo& info) {
                ReturnValue(info, WithArguments(info, [&](const NativeArguments& arguments) {
                                return invoke(receiver, arguments);
                            }));
            });
        DefineBinding(scope.context_, wrapper, methodKey, function, v8::None);
    }
    objects_.push_back(object);
    try {
        DefineBinding(scope.context_, scope.context_->Global(), key, wrapper);
    } catch (...) {
        objects_.pop_back();
        throw;
    }
    callbacks_.splice(callbacks_.end(), pending);
}

/**
 * @brief Publish a class and protect prototype methods with V8 receiver signatures.
 * @param name Nonempty unused JavaScript name.
 * @param nativeType Identity of the C++ type produced by this class.
 * @param constructor Native factory copied into the constructor callback.
 * @param methods Borrowed method descriptors.
 */
void Runtime::PublishClass(
    std::string_view              name,
    const void*                   nativeType,
    const NativeConstructor&      constructor,
    std::span<const NativeMethod> methods) {
    if (!constructor) {
        throw std::invalid_argument("native class needs a constructor");
    }

    /** @brief Current context and validated global key. */
    ContextScope scope(*this);
    const auto   key = CheckName(isolate_, scope.context_, scope.context_->Global(), name);

    /** @brief Staged constructor and methods retained once the class is published. */
    CallbackList pending;
    pending.push_back(std::make_unique<Callback>([this, constructor](const CallInfo& info) {
        if (!info.IsConstructCall()) {
            throw std::invalid_argument("native class constructor requires new");
        }
        AttachInstance(
            info.This(),
            WithArguments(info, constructor),
            ReadExternal(info.Data().As<v8::External>()));
    }));

    /** @brief Constructor template with one internal field for the instance pointer. */
    const auto* classId = pending.back().get();
    const auto  type =
        v8::FunctionTemplate::New(isolate_, Dispatch, MakeExternal(isolate_, pending.back().get()));
    type->SetClassName(key);
    const auto instance = type->InstanceTemplate();
    instance->SetInternalFieldCount(1);

    /** @brief Signature limiting callbacks to receivers of this registered class. */
    const auto signature = v8::Signature::New(isolate_, type);
    for (const auto& method : methods) {
        pending.push_back(
            std::make_unique<Callback>([this, classId, invoke = method.invoke_](
                                           const CallInfo& info) {
                /** @brief Receiver and internal field populated only by the native constructor. */
                const auto receiver = info.This();
                if (receiver->InternalFieldCount() != 1) {
                    throw std::invalid_argument("invalid receiver for native method");
                }
                const auto field = receiver->GetInternalField(0);
                if (field.IsEmpty() || !field->IsValue() ||
                    !field.template As<v8::Value>()->IsExternal()) {
                    throw std::invalid_argument("invalid receiver for native method");
                }

                /** @brief Native instance kept alive by the active JavaScript receiver. */
                const auto* instance =
                    static_cast<NativeInstance*>(ReadExternal(field.template As<v8::External>()));
                if (instance->class_id_ != classId) {
                    throw std::invalid_argument("invalid receiver for native method");
                }
                ReturnValue(info, WithArguments(info, [&](const NativeArguments& arguments) {
                                return invoke(instance->object_.get(), arguments);
                            }));
            }));

        /** @brief Non-constructible prototype method tied to this class. */
        const auto function = v8::FunctionTemplate::New(
            isolate_,
            Dispatch,
            MakeExternal(isolate_, pending.back().get()),
            signature,
            0,
            v8::ConstructorBehavior::kThrow);
        type->PrototypeTemplate()->Set(MakeString(isolate_, method.name_), function, v8::DontEnum);
    }
    /**
     * @brief Stage the first registration for this native type before publishing the constructor.
     */
    const auto function          = RequireLocal(type->GetFunction(scope.context_));
    const auto [entry, inserted] = registered_classes_.try_emplace(nativeType);
    if (inserted) {
        entry->second.class_id_ = classId;
        entry->second.instance_.Reset(isolate_, instance);
    }
    try {
        DefineBinding(scope.context_, scope.context_->Global(), key, function);
    } catch (...) {
        if (inserted) {
            registered_classes_.erase(entry);
        }
        throw;
    }
    callbacks_.splice(callbacks_.end(), pending);
}

/**
 * @brief Attach the returned C++ instance directly to a receiver of its registered type.
 * @param context Entered V8 context.
 * @param result Native instance ownership to move into its weakly tracked wrapper.
 * @return New JavaScript wrapper, or null if the native pointer was empty.
 */
v8::Local<v8::Value> Runtime::WrapNativeObject(
    v8::Local<v8::Context> context,
    NativeObject&&         result) {
    if (!result.object_) {
        return v8::Null(isolate_);
    }

    /**
     * @brief Instance template and receiver identity from the per-interpreter class registry.
     */
    const auto entry = registered_classes_.find(result.type_);
    if (entry == registered_classes_.end()) {
        throw std::invalid_argument(
            "returned C++ class is not registered in this interpreter; bind it with BindClass or "
            "ExposeClass");
    }
    const auto wrapper = RequireLocal(entry->second.instance_.Get(isolate_)->NewInstance(context));
    AttachInstance(wrapper, std::move(result.object_), entry->second.class_id_);
    return wrapper;
}

/**
 * @brief Translate C++ failures to JavaScript while preserving exceptions from property reads.
 * @param info Borrowed V8 call information.
 */
void Runtime::Dispatch(const CallInfo& info) {
    /** @brief Current isolate and the callback retained by the runtime. */
    auto* isolate  = info.GetIsolate();
    auto* callback = static_cast<Callback*>(ReadExternal(info.Data().As<v8::External>()));

    /** @brief Error returned to JavaScript after the conversion catcher exits. */
    v8::Local<v8::Value> error;
    {
        /** @brief Captures exceptions raised by JavaScript during argument or result conversion. */
        v8::TryCatch conversionError(isolate);
        try {
            callback->function_(info);
            return;
        } catch (const std::exception& nativeError) {
            if (conversionError.HasCaught()) {
                conversionError.ReThrow();
                return;
            }

            // Exception translation must never unwind C++ through V8.
            try {
                error = v8::Exception::Error(MakeString(isolate, nativeError.what()));
            } catch (...) {
                error = v8::Exception::Error(
                    v8::String::NewFromUtf8Literal(isolate, "native callback failed"));
            }
        } catch (...) {
            error = v8::Exception::Error(
                v8::String::NewFromUtf8Literal(isolate, "native callback failed"));
        }
    }
    isolate->ThrowException(error);
}

/**
 * @brief Store a native receiver and watch its wrapper for collection.
 * @param receiver Newly created JavaScript wrapper.
 * @param object Instance returned by the native constructor.
 * @param classId Stable identity of the registered constructor.
 */
void Runtime::AttachInstance(
    v8::Local<v8::Object>   receiver,
    std::shared_ptr<void>&& object,
    const void*             classId) {
    if (!object) {
        throw std::runtime_error("native class factory did not return an object");
    }

    /** @brief Instance storage and stable address used by the JavaScript wrapper. */
    const auto entry = instances_.emplace(
        instances_.end(),
        this,
        classId,
        std::move(object),
        v8::Global<v8::Object>{},
        std::list<NativeInstance>::iterator{});
    entry->entry_ = entry;
    auto* address = std::addressof(*entry);

    receiver->SetInternalField(0, MakeExternal(isolate_, address));
    address->wrapper_.Reset(isolate_, receiver);
    address->wrapper_.SetWeak(
        address, NativeInstance::ResetHandle, v8::WeakCallbackType::kParameter);
}

}  // namespace XOS::Interpreter::Detail
