/**
 * @file runtime.cc
 * @brief Implements per-isolate evaluation, binding and V8 process initialization.
 */

#include "runtime.h"

#include "isolate-state.h"
#include "native-instance.h"
#include "object-handle.h"
#include "value-conversion.h"

#include <libplatform/libplatform.h>

#include <algorithm>
#include <array>
#include <cassert>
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
        /**
         * @brief Process-wide platform with lifetime independent of any one interpreter.
         */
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
        ++runtime_.isolate_state_->scope_depth_;
    }

    /**
     * @brief Finish pending GC work before leaving the outermost native entry.
     */
    ~ContextScope() {
        runtime_.FinishJavaScript();
        --runtime_.isolate_state_->scope_depth_;
    }

    /**
     * @brief Format the caught error and notify the context's observer when applicable.
     * @param sourceName Fallback name used when V8 reports no script origin.
     * @param fallback Native diagnostic used when V8 reports no message.
     * @return Formatted error preserving the existing C++ exception text.
     */
    [[nodiscard]] std::string DescribeError(std::string_view sourceName, const char* fallback);

    /**
     * @brief Runtime kept alive by the parent operation.
     */
    Runtime& runtime_;

    /**
     * @brief Acquires access until all inner scopes have exited.
     */
    v8::Locker lock_;

    /**
     * @brief Sets the current isolate on the calling thread.
     */
    v8::Isolate::Scope isolate_scope_;

    /**
     * @brief Releases local handles when the operation returns.
     */
    v8::HandleScope handles_;

    /**
     * @brief Context handle borrowed within this scope.
     */
    v8::Local<v8::Context> context_;

    /**
     * @brief Sets the runtime's context as current.
     */
    v8::Context::Scope context_scope_;

    /**
     * @brief Retains JavaScript exceptions raised inside the operation.
     */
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
 * @brief Read an instance from an object that passed a registered V8 template check.
 * @param receiver Object independently validated by a template or method signature.
 * @return Native instance record, or nullptr if no native constructor attached it.
 */
const NativeInstance* ReadNativeInstance(v8::Local<v8::Object> receiver) {
    if (receiver->InternalFieldCount() != 1) {
        return nullptr;
    }
    const auto field = receiver->GetInternalField(0);
    if (field.IsEmpty() || !field->IsValue() || !field.As<v8::Value>()->IsExternal()) {
        return nullptr;
    }
    return static_cast<NativeInstance*>(ReadExternal(field.As<v8::External>()));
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

    /**
     * @brief Key checked against the target's existing own properties.
     */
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
 * @brief Read the exception's stack without executing script-defined formatting code.
 * @param scope Active V8 context and catcher that holds the original exception.
 * @param isolate Entered isolate.
 * @return Stack string, or empty if unavailable or reading it requires JS execution.
 */
std::string ReadExceptionStack(ContextScope& scope, v8::Isolate* isolate) noexcept {
    /**
     * @brief Keep any error raised while reading stack separate from the primary exception.
     */
    v8::TryCatch                                  stackError(isolate);
    v8::Isolate::DisallowJavascriptExecutionScope disallow(
        isolate, v8::Isolate::DisallowJavascriptExecutionScope::THROW_ON_FAILURE);
    v8::Local<v8::Value> stack;
    if (scope.errors_.StackTrace(scope.context_).ToLocal(&stack) && stack->IsString()) {
        try {
            return ReadString(isolate, stack.As<v8::String>());
        } catch (...) {
            // Stack text is optional. Keep the primary exception available to the observer.
        }
    }
    return {};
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
    /**
     * @brief Script origin and compiled source held in the current V8 handle scope.
     */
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
 * @brief Preserve V8 diagnostics and deliver each error once at the host boundary.
 * @param sourceName Fallback name used when V8 reports no script origin.
 * @param fallback Native diagnostic used when V8 reports no message.
 * @return Error text compatible with existing C++ callers.
 */
std::string ContextScope::DescribeError(std::string_view sourceName, const char* fallback) {
    /**
     * @brief Diagnostic copied while the V8 handles are still alive.
     */
    auto* const     isolate = runtime_.isolate_;
    const auto      message = errors_.Message();
    ScriptException report{
        .message_ = message.IsEmpty() ? std::string(fallback) : ReadString(isolate, message->Get()),
        .source_name_ = std::string(sourceName),
    };
    if (!message.IsEmpty()) {
        const auto resource = message->GetScriptResourceName();
        if (!resource.IsEmpty() && resource->IsString()) {
            report.source_name_ = ReadString(isolate, resource.As<v8::String>());
        }
        report.line_      = message->GetLineNumber(context_).FromMaybe(0);
        const auto column = message->GetStartColumn(context_).FromMaybe(-1);
        if (report.line_ > 0 && column >= 0 && column < std::numeric_limits<int>::max()) {
            report.column_ = column + 1;
        }
    }

    /**
     * @brief Maintain the existing source:line: message layout for C++ exceptions.
     */
    auto diagnostic = report.source_name_;
    if (report.line_ > 0) {
        diagnostic += ":" + std::to_string(report.line_);
    }
    diagnostic += ": " + report.message_;

    // A nested call may fail inside a native callback and still be caught by JavaScript.
    if (runtime_.isolate_state_->scope_depth_ == 1 && errors_.HasCaught() &&
        errors_.CanContinue()) {
        if (const auto handler = runtime_.exception_handler_) {
            report.stack_ = ReadExceptionStack(*this, isolate);
            errors_.Reset();
            try {
                (*handler)(report);
            } catch (...) {
                // Reporting must preserve the original exception even if a host handler fails.
            }
        }
    }
    return diagnostic;
}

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
    if (const auto* data = std::get_if<Value>(&result)) {
        /*
         * V8 can write primitive results directly into the callback's return slot.
         * Larger integers still go through the exact Number or BigInt conversion.
         */
        switch (data->GetType()) {
        case Val::Type::INT64: {
            /**
             * @brief Signed payload tested before narrowing.
             */
            const auto number = *data->As<std::int64_t>();
            if (std::in_range<std::int32_t>(number)) {
                info.GetReturnValue().Set(static_cast<std::int32_t>(number));
                return;
            }
            break;
        }
        case Val::Type::DOUBLE:     info.GetReturnValue().Set(*data->As<double>()); return;
        case Val::Type::BOOL:       info.GetReturnValue().Set(*data->As<bool>()); return;
        case Val::Type::NULL_VALUE: info.GetReturnValue().SetNull(); return;
        default:                    break;
        }
        info.GetReturnValue().Set(ToJavaScript(isolate_, isolate_->GetCurrentContext(), *data));
    } else if (const auto* buffer = std::get_if<ArrayBuffer>(&result)) {
        info.GetReturnValue().Set(OpenBuffer(*buffer));
    } else if (auto* object = std::get_if<NativeObject>(&result)) {
        info.GetReturnValue().Set(
            WrapNativeObject(isolate_->GetCurrentContext(), std::move(*object)));
    } else if (std::holds_alternative<Undefined>(result)) {
        info.GetReturnValue().SetUndefined();
    } else {
        info.GetReturnValue().Set(OpenObject(std::get<std::shared_ptr<ObjectHandle>>(result)));
    }
}

/**
 * @brief Create the shareable V8 heap and its backing-store allocator.
 */
IsolateState::IsolateState() {
    Platform::Get();

    /**
     * @brief Each backing store shares its allocator so a pinned buffer can outlive the isolate.
     */
    v8::Isolate::CreateParams parameters;
    parameters.array_buffer_allocator_shared.reset(
        v8::ArrayBuffer::Allocator::NewDefaultAllocator());
    isolate_                          = v8::Isolate::New(parameters);
    if (!isolate_) {
        throw std::runtime_error("could not create V8 isolate");
    }
}

/**
 * @brief Dispose V8 when the last interpreter context releases the heap.
 */
IsolateState::~IsolateState() {
    DisposeIsolate(isolate_);
}

/**
 * @brief Create a context backed by a new isolate.
 */
Runtime::Runtime() : Runtime(std::make_shared<IsolateState>()) {
}

/**
 * @brief Create a global environment and microtask queue in the supplied isolate.
 * @param isolate Shared isolate that will back this context.
 */
Runtime::Runtime(std::shared_ptr<IsolateState> isolate)
    : isolate_state_(std::move(isolate)), isolate_(isolate_state_->isolate_) {
    /**
     * @brief Scopes necessary while creating a context.
     */
    v8::Locker         lock(isolate_);
    v8::Isolate::Scope isolateScope(isolate_);
    v8::HandleScope    handles(isolate_);

    /**
     * @brief Separate microtasks keep asynchronous JS local to its context.
     */
    microtasks_        = v8::MicrotaskQueue::New(isolate_, v8::MicrotasksPolicy::kAuto);
    const auto context = v8::Context::New(isolate_, nullptr, {}, {}, {}, microtasks_.get());
    if (context.IsEmpty()) {
        throw std::runtime_error("could not create V8 context");
    }

    try {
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
        context->DetachGlobal();
        throw;
    }
}

/**
 * @brief Create a sibling context with independent global state.
 * @return Runtime that retains the shared heap independently of this context.
 */
std::shared_ptr<Runtime> Runtime::CreateContext() const {
    return std::make_shared<Runtime>(isolate_state_);
}

/**
 * @brief Detach this context and clear its handles before releasing any native state.
 */
Runtime::~Runtime() {
    {
        /**
         * @brief Isolate access while the runtime resets its persistent handles.
         */
        v8::Locker         lock(isolate_);
        v8::Isolate::Scope isolateScope(isolate_);
        v8::HandleScope    handles(isolate_);
        UnqueueCollected();
        for (auto& entry : instances_) {
            entry.second.wrapper_.Reset();
        }
        for (auto* handle : handles_) {
            handle->object_.Reset();
        }
        for (auto& callback : callbacks_) {
            callback->wrapper_.Reset();
        }
        registered_classes_.clear();
        reflect_set_.Reset();
        context_.Get(isolate_)->DetachGlobal();
        context_.Reset();
        microtasks_.reset();
    }
}

/**
 * @brief Ask V8 to collect unreachable objects and flush completed release callbacks.
 */
void Runtime::CollectGarbage() {
    /**
     * @brief Holds the isolate during collection and processes deferred releases on exit.
     */
    ContextScope scope(*this);
    isolate_->LowMemoryNotification();
}

/**
 * @brief Replace this context's observer while keeping any active notification valid.
 * @param handler Callback owned by this runtime, or empty to unregister it.
 */
void Runtime::SetExceptionHandler(Interpreter::ExceptionHandler handler) {
    exception_handler_ =
        handler ? std::make_shared<Interpreter::ExceptionHandler>(std::move(handler)) : nullptr;
}

/**
 * @brief Capture V8 heap accounting and native binding counts without running a collection.
 * @return Per-isolate memory snapshot.
 */
MemoryStats Runtime::GetMemoryStats() const {
    /**
     * @brief Enters the isolate long enough to query the counters.
     */
    v8::Locker         lock(isolate_);
    v8::Isolate::Scope scope(isolate_);

    /**
     * @brief Counters as reported by the V8 heap.
     */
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
        .native_instances_           = live_instances_,
    };
}

/**
 * @brief Dispatch through the optional Inspector at an outermost entry.
 */
void Runtime::DispatchDebugger() {
    // Inspector commands can call back into the runtime. The outer scope owns dispatch.
    if (inspector_ && isolate_state_->scope_depth_ == 1) {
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
    /**
     * @brief Context access and exception capture for compilation, execution and conversion.
     */
    ContextScope scope(*this);
    try {
        DispatchDebugger();

        /**
         * @brief Completion value inspected only for callers requesting data.
         */
        const auto result = RunScript(isolate_, scope.context_, script, sourceName);
        return copyResult ? FromJavaScript(isolate_, scope.context_, result, fields) : Value{};
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(sourceName, error.what()));
    }
}

/**
 * @brief Evaluate a script and directly pin the resulting ArrayBuffer.
 * @param script Borrowed script source.
 * @param sourceName Name for diagnostics.
 * @return Shared access to the original allocation.
 * @throws std::runtime_error If execution or pinning fails.
 */
ArrayBuffer Runtime::EvaluateBuffer(std::string_view script, std::string_view sourceName) {
    /**
     * @brief Keep the completion value live until its memory has a native owner.
     */
    ContextScope scope(*this);
    try {
        DispatchDebugger();
        return PinBuffer(RunScript(isolate_, scope.context_, script, sourceName));
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(sourceName, error.what()));
    }
}

/**
 * @brief Run a script and preserve the identity of its resulting object.
 * @param script Borrowed JavaScript source.
 * @param sourceName Borrowed origin name.
 * @return Persistent C++ handle to the script result.
 */
Object Runtime::EvaluateObject(std::string_view script, std::string_view sourceName) {
    /**
     * @brief Context access and exception capture for compilation and execution.
     */
    ContextScope scope(*this);
    try {
        DispatchDebugger();
        auto object = RetainObject(RunScript(isolate_, scope.context_, script, sourceName));
        return object;
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(sourceName, error.what()));
    }
}

/**
 * @brief Execute and unwrap the completion value inside the same context scope.
 * @param script Borrowed JavaScript source.
 * @param sourceName Borrowed source name used in reports.
 * @param nativeType Exact registered native type expected by the caller.
 * @return Shared native ownership, empty for a nullish completion value.
 */
std::shared_ptr<void> Runtime::EvaluateNative(
    std::string_view script,
    std::string_view sourceName,
    const void*      nativeType) {
    /**
     * @brief Entered isolate and context for script execution and native type validation.
     */
    ContextScope scope(*this);
    try {
        DispatchDebugger();
        return UnwrapNativeObject(
            RunScript(isolate_, scope.context_, script, sourceName), nativeType);
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(sourceName, error.what()));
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
    /**
     * @brief Holds isolate access until the persistent handle is cleared.
     */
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
    /**
     * @brief Enters the context and retains exceptions from property access.
     */
    ContextScope scope(*this);
    try {
        /**
         * @brief Property selected on the parent object or global object.
         */
        return RetainObject(RequireLocal(ResolveTarget(scope.context_, target)
                                             ->Get(scope.context_, MakeString(isolate_, name))));
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(name, error.what()));
    }
}

/**
 * @brief Check a global name without reading its value or invoking a getter.
 * @param name Global property name.
 * @return True if the current global owns the property.
 */
bool Runtime::HasOwnGlobal(std::string_view name) {
    /**
     * @brief Context and result of V8's own-property check.
     */
    ContextScope scope(*this);
    bool         found;
    if (!scope.context_->Global()
             ->HasOwnProperty(scope.context_, MakeString(isolate_, name))
             .To(&found)) {
        throw std::runtime_error(scope.DescribeError(name, "could not inspect JavaScript global"));
    }
    return found;
}

namespace {

/**
 * @brief Append UTF-8 bytes directly to the current line, preserving embedded zeroes.
 * @param isolate Entered V8 isolate.
 * @param text Converted JavaScript string.
 * @param message Output line owned by this call.
 * @throws std::runtime_error If V8 cannot provide a UTF-8 representation.
 */
void AppendString(v8::Isolate* isolate, v8::Local<v8::String> text, std::string& message) {
    /**
     * @brief UTF-8 storage borrowed until the append completes.
     */
    const v8::String::Utf8Value bytes(isolate, text);
    if (!*bytes) {
        throw std::runtime_error("could not read JavaScript string");
    }
    message.append(*bytes, bytes.length());
}

/**
 * @brief Append one JavaScript argument as UTF-8 using JavaScript string conversion.
 * @param isolate Entered V8 isolate.
 * @param context Entered V8 context.
 * @param value Borrowed argument in the current handle scope.
 * @param message Destination for the converted text.
 */
void AppendArgument(
    v8::Isolate*           isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Value>   value,
    std::string&           message) {
    if (value->IsString()) {
        AppendString(isolate, value.As<v8::String>(), message);
        return;
    }
    if (value->IsBoolean()) {
        message += value->IsTrue() ? "true" : "false";
        return;
    }
    if (value->IsNullOrUndefined()) {
        message += value->IsNull() ? "null" : "undefined";
        return;
    }
    if (value->IsSymbol()) {
        /**
         * @brief Description is a string when present, including a valid empty string.
         */
        const auto description = value.As<v8::Symbol>()->Description(isolate);
        message += "Symbol(";
        if (description->IsString()) {
            AppendString(isolate, description.As<v8::String>(), message);
        }
        message += ')';
        return;
    }

    /**
     * @brief Isolate formatting failures from user-defined string conversion methods.
     */
    v8::TryCatch          error(isolate);
    v8::Local<v8::String> text;
    if (value->ToString(context).ToLocal(&text)) {
        AppendString(isolate, text, message);
    } else if (error.HasTerminated()) {
        error.ReThrow();
        throw std::runtime_error("console argument conversion was terminated");
    } else {
        message += "<unprintable>";
    }
}

}  // namespace

/**
 * @brief Stage method adapters on a shallow copy and publish it as a single binding.
 * @param name Configurable global object to replace.
 * @param methods Borrowed method names to observe.
 * @param observer Native callback moved into the staged adapters.
 */
void Runtime::ObserveGlobalMethods(
    std::string_view                  name,
    std::span<const std::string_view> methods,
    MethodObserver                    observer) {
    /**
     * @brief Entered context, destination and current flags of the global property.
     */
    ContextScope scope(*this);
    const auto   context     = scope.context_;
    const auto   global      = context->Global();
    const auto   key         = MakeString(isolate_, name);
    const auto   globalFlags = global->GetPropertyAttributes(context, key);
    if (globalFlags.IsNothing() || (globalFlags.FromJust() & v8::DontDelete)) {
        throw std::runtime_error(
            "JavaScript global is already installed or reserved: " + std::string(name));
    }

    /**
     * @brief Original receiver and private copy with the same properties and prototype.
     */
    const auto value = RequireLocal(global->Get(context, key));
    if (!value->IsNullOrUndefined() &&
        (!value->IsObject() || value->IsProxy() || value->IsArray() || value->IsFunction() ||
         value->StrictEquals(global) || value.As<v8::Object>()->InternalFieldCount() != 0)) {
        throw std::runtime_error(
            "expected an ordinary JavaScript global object: " + std::string(name));
    }
    const auto original = value->IsObject() ? value.As<v8::Object>() : v8::Object::New(isolate_);
    const auto copy     = original->Clone();
    const auto receiver = RetainHandle(original);

    /**
     * @brief Callback storage stays private until the replacement is visible.
     */
    CallbackList pending;
    const auto   observe = std::make_shared<MethodObserver>(std::move(observer));
    for (const auto method : methods) {
        /**
         * @brief Original callable retained for forwarding this method's unconverted arguments.
         */
        const auto property = MakeString(isolate_, method);
        const auto item     = RequireLocal(original->Get(context, property));
        const auto callable = item->IsFunction() ? RetainHandle(item) : nullptr;
        const auto function = MakeFunction(
            context,
            property,
            pending,
            [this, receiver, callable, observe, method = std::string(method)](
                const CallInfo& info) {
                if (callable) {
                    /**
                     * @brief Keep short argument lists on the stack, including nested log calls.
                     */
                    std::array<v8::Local<v8::Value>, 8> inlineArguments;
                    std::vector<v8::Local<v8::Value>>   largeArguments;
                    std::span<v8::Local<v8::Value>>     arguments(inlineArguments);
                    if (static_cast<std::size_t>(info.Length()) > arguments.size()) {
                        largeArguments.resize(info.Length());
                        arguments = largeArguments;
                    }
                    for (int index = 0; index < info.Length(); ++index) {
                        arguments[index] = info[index];
                    }
                    RequireLocal(OpenObject(callable).As<v8::Function>()->Call(
                        isolate_->GetCurrentContext(),
                        OpenObject(receiver),
                        info.Length(),
                        arguments.data()));
                }
                // Build one log message after forwarding the original arguments.
                std::string message;
                for (int index = 0; index < info.Length(); ++index) {
                    if (index != 0) {
                        message += ' ';
                    }
                    AppendArgument(isolate_, isolate_->GetCurrentContext(), info[index], message);
                }
                (*observe)(method, message);
            });

        /*
         * Give adapters the same attributes as methods on an object literal.
         */
        DefineBinding(context, copy, property, function, v8::None);
    }
    DefineBinding(
        context,
        global,
        key,
        copy,
        static_cast<v8::PropertyAttribute>(
            kBindingAttributes | (globalFlags.FromJust() & v8::DontEnum)));
    callbacks_.splice(callbacks_.end(), pending);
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

    /**
     * @brief Strong JavaScript handle with weak ownership of its runtime.
     */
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
    /**
     * @brief Enters the context and retains exceptions from property access.
     */
    ContextScope scope(*this);
    try {
        return FromJavaScript(
            isolate_,
            scope.context_,
            RequireLocal(ResolveTarget(scope.context_, target)
                             ->Get(scope.context_, MakeString(isolate_, name))),
            fields);
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(name, error.what()));
    }
}

/**
 * @brief Extract the original native instance without creating a persistent JS handle.
 * @param target Retained object, or null for globalThis.
 * @param property Property name, or no name to read the object itself.
 * @param nativeType Exact registered native type expected by the caller.
 * @return Shared native ownership, empty for null or undefined.
 */
std::shared_ptr<void> Runtime::ReadNative(
    const ObjectHandle*             target,
    std::optional<std::string_view> property,
    const void*                     nativeType) {
    /**
     * @brief Context preserving errors from property getters and native type validation.
     */
    ContextScope scope(*this);
    try {
        const auto                 receiver = ResolveTarget(scope.context_, target);
        const v8::Local<v8::Value> value =
            property ? RequireLocal(receiver->Get(scope.context_, MakeString(isolate_, *property)))
                     : v8::Local<v8::Value>(receiver);
        return UnwrapNativeObject(value, nativeType);
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(property.value_or("<object>"), error.what()));
    }
}

/**
 * @brief Release native resources that V8 has finished collecting.
 */
void Runtime::DrainCollected() {
    if (retired_callbacks_.empty() && !retired_instances_) {
        return;
    }

    /**
     * @brief Detach pending releases first so destructors can safely reenter the runtime.
     */
    CallbackList retired;
    retired.splice(retired.end(), retired_callbacks_);
    DrainCollectedInstances();
}

/**
 * @brief Release native instances outside V8 GC without waiting for the script to finish.
 */
void Runtime::DrainCollectedInstances() {
    /**
     * @brief Detach records before running any destructor that can reenter the runtime.
     */
    auto* instance = std::exchange(retired_instances_, nullptr);
    while (instance) {
        const auto [first, last] = instances_.equal_range(instance->address_);
        const auto entry         = std::find_if(first, last, [instance](const auto& candidate) {
            return std::addressof(candidate.second) == instance;
        });
        assert(entry != last);
        instance = instance->next_retired_;
        // Extract before destroying native state because a user destructor can reenter V8.
        auto released = instances_.extract(entry);
    }
}

/**
 * @brief Drain resources retired by any context when the outermost call completes.
 */
void Runtime::FinishJavaScript() {
    if (isolate_state_->scope_depth_ == 1 && isolate_state_->pending_releases_) {
        DrainIsolateCollected();
    }
}

/**
 * @brief Register this context once in the isolate's pending release list.
 */
void Runtime::QueueCollected() noexcept {
    if (collected_link_) {
        return;
    }
    collected_link_ = &isolate_state_->pending_releases_;
    next_collected_ = *collected_link_;
    if (next_collected_) {
        next_collected_->collected_link_ = &next_collected_;
    }
    *collected_link_ = this;
}

/**
 * @brief Remove this context before processing or destroying its pending releases.
 */
void Runtime::UnqueueCollected() noexcept {
    if (!collected_link_) {
        return;
    }
    *collected_link_ = next_collected_;
    if (next_collected_) {
        next_collected_->collected_link_ = collected_link_;
    }
    collected_link_ = nullptr;
    next_collected_ = nullptr;
}

/**
 * @brief Drain retired resources across contexts without walking live contexts on hot paths.
 */
void Runtime::DrainIsolateCollected() {
    /**
     * @brief Shared queue remains valid when a native destructor closes a sibling context.
     */
    auto& state = *isolate_state_;
    if (state.draining_) {
        return;
    }
    state.draining_ = true;
    while (auto* pending = state.pending_releases_) {
        const auto owner = pending->weak_from_this().lock();
        pending->UnqueueCollected();
        if (owner) {
            owner->DrainCollected();
        }
    }
    state.draining_ = false;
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
    if (const auto* text = std::get_if<std::string_view>(&value)) {
        return MakeString(isolate_, *text);
    }
    if (const auto* object = std::get_if<std::shared_ptr<ObjectHandle>>(&value)) {
        return OpenObject(*object);
    }
    if (const auto* buffer = std::get_if<ArrayBuffer>(&value)) {
        return OpenBuffer(*buffer);
    }
    if (std::holds_alternative<Undefined>(value)) {
        return v8::Undefined(isolate_);
    }
    return WrapNativeObject(context, std::get<NativeObject>(value));
}

/**
 * @brief Validate a persistent handle before accessing the object it owns.
 * @param object Persistent JavaScript object.
 * @return Original object in the current isolate.
 */
v8::Local<v8::Object> Runtime::OpenObject(const std::shared_ptr<ObjectHandle>& object) {
    // The supplied shared handle stays alive while the isolate's handle registry is inspected.
    if (!handles_.contains(object.get())) {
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
    /**
     * @brief Context scope for reading the object's data and any JavaScript getters.
     */
    ContextScope scope(*this);
    try {
        return FromJavaScript(isolate_, scope.context_, target.object_.Get(isolate_), fields);
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError("<object>", error.what()));
    }
}

/**
 * @brief Open a binary argument without an intermediate Value snapshot.
 * @param value Borrowed byte range or pinned backing store.
 * @return Retained JS ArrayBuffer.
 */
Object Runtime::CreateBuffer(const NativeValue& value) {
    /**
     * @brief Handle scope for constructing and retaining the new wrapper.
     */
    ContextScope scope(*this);
    return RetainObject(OpenValue(scope.context_, value));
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
        throw std::runtime_error(scope.DescribeError("<to object>", error.what()));
    }
}

/**
 * @brief Resolve one buffer in the current context and pin its backing store.
 * @param target Receiver or null for globalThis.
 * @param property Optional property to read once.
 * @return Shared access to the original allocation.
 * @throws std::runtime_error If lookup or validation fails.
 */
ArrayBuffer Runtime::ReadBuffer(
    const ObjectHandle*             target,
    std::optional<std::string_view> property) {
    /**
     * @brief Protect the receiver and any exception thrown by a property getter.
     */
    ContextScope scope(*this);
    try {
        /**
         * @brief A direct handle needs no lookup or additional persistent reference.
         */
        const auto receiver = ResolveTarget(scope.context_, target);
        if (property) {
            return PinBuffer(
                RequireLocal(receiver->Get(scope.context_, MakeString(isolate_, *property))));
        }
        return PinBuffer(receiver);
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(property.value_or("<buffer>"), error.what()));
    }
}

/**
 * @brief Alias the shared backing store without copying bytes or retaining the isolate.
 * @param value Borrowed value in the current handle scope.
 * @return Writable storage whose address remains stable until the last owner is released.
 * @throws std::runtime_error If the input is not a writable fixed ArrayBuffer.
 */
ArrayBuffer Runtime::PinBuffer(v8::Local<v8::Value> value) {
    if (!value->IsArrayBuffer()) {
        throw std::runtime_error("expected an ArrayBuffer");
    }

    /**
     * @brief Older V8 releases predate immutable buffers and their query.
     */
    const auto buffer    = value.As<v8::ArrayBuffer>();
    const auto immutable = []<class B>(B* candidate) {
        if constexpr (requires { candidate->IsImmutable(); }) {
            return candidate->IsImmutable();
        } else {
            return false;
        }
    };
    if (buffer->WasDetached() || buffer->IsResizableByUserJavaScript() || immutable(*buffer)) {
        throw std::runtime_error("expected a live, fixed, writable ArrayBuffer");
    }

    /**
     * @brief Alias the original bytes, sharing V8's existing ownership record.
     */
    auto       store = buffer->GetBackingStore();
    auto*      data  = store->Data();
    const auto size  = store->ByteLength();
    return ArrayBuffer(std::move(store), data, size);
}

/**
 * @brief Reuse the V8 backing store without registering the raw address a second time.
 * @param buffer Previously pinned storage, or an empty native buffer.
 * @return New wrapper in the entered context.
 */
v8::Local<v8::ArrayBuffer> Runtime::OpenBuffer(const ArrayBuffer& buffer) {
    if (!buffer.storage_) {
        return v8::ArrayBuffer::New(isolate_, 0);
    }
    return v8::ArrayBuffer::New(
        isolate_, std::static_pointer_cast<v8::BackingStore>(buffer.storage_));
}

/**
 * @brief Give V8 one shared owner and release it on backing store destruction.
 * @param data Fixed writable native allocation.
 * @param size Length in bytes, checked before calling V8.
 * @return Retained ArrayBuffer sharing the allocation.
 * @throws std::length_error If the allocation is larger than V8 allows.
 */
Object Runtime::ShareBuffer(std::shared_ptr<void> data, std::size_t size) {
    if (size > v8::ArrayBuffer::kMaxByteLength) {
        throw std::length_error("shared buffer exceeds the V8 ArrayBuffer limit");
    }

    /**
     * @brief Owner outlives any one JS object, including after a buffer transfer.
     */
    ContextScope scope(*this);
    auto         owner = std::make_unique<std::shared_ptr<void>>(std::move(data));
    auto         store = v8::ArrayBuffer::NewBackingStore(
        owner->get(),
        size,
        [](void*, std::size_t, void* payload) noexcept {
            delete static_cast<std::shared_ptr<void>*>(payload);
        },
        owner.get());
    if (!store) {
        throw std::runtime_error("could not create shared ArrayBuffer storage");
    }
    owner.release();
    return RetainObject(v8::ArrayBuffer::New(isolate_, std::move(store)));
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
        throw std::runtime_error(scope.DescribeError("<to JSON>", error.what()));
    }
}

/**
 * @brief Check whether the retained object is callable.
 * @param target Persistent object to inspect.
 * @return True if V8 supports calling the object.
 */
bool Runtime::IsCallable(const ObjectHandle& target) {
    /**
     * @brief Context scope for accessing the persistent handle.
     */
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
    if (arguments.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("too many JavaScript call arguments");
    }

    /**
     * @brief Local handle array, using the stack for typical JavaScript calls.
     */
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

    /*
     * Materialize borrowed inputs before a debugger or property getter can reenter the host.
     */
    const auto object = ResolveTarget(context, target);
    DispatchDebugger();

    /**
     * @brief Receiver and callable. A direct function call uses an undefined receiver.
     */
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
    /**
     * @brief Context scope capturing JavaScript exceptions during lookup and execution.
     */
    ContextScope scope(*this);
    try {
        /**
         * @brief Completion data copied before V8 clears its handle scope.
         */
        const auto result = InvokeJavaScript(scope.context_, target, method, arguments);
        auto       value =
            copyResult ? FromJavaScript(isolate_, scope.context_, result, fields) : Value{};
        return value;
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(method.value_or("<call>"), error.what()));
    }
}

/**
 * @brief Call a function and pin the result inside the same context scope.
 * @param target Retained receiver, or null for a global call.
 * @param method Method name, or no name for a direct call.
 * @param arguments Host inputs valid through argument conversion.
 * @return Shared access to the original allocation.
 * @throws std::runtime_error If the call or pinning fails.
 */
ArrayBuffer Runtime::CallBuffer(
    const ObjectHandle*             target,
    std::optional<std::string_view> method,
    std::span<const NativeValue>    arguments) {
    /**
     * @brief Resolve and pin in one entry without allocating a persistent handle.
     */
    ContextScope scope(*this);
    try {
        return PinBuffer(InvokeJavaScript(scope.context_, target, method, arguments));
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(method.value_or("<call>"), error.what()));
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
    /**
     * @brief Context scope capturing JavaScript exceptions during lookup and execution.
     */
    ContextScope scope(*this);
    try {
        /**
         * @brief Object result pinned before releasing collected callbacks.
         */
        auto object =
            RetainObject(InvokeJavaScript(scope.context_, target, method, arguments, construct));
        return object;
    } catch (const std::exception& error) {
        throw std::runtime_error(
            scope.DescribeError(method.value_or(construct ? "<new>" : "<call>"), error.what()));
    }
}

/**
 * @brief Invoke a JavaScript function and return a shared C++ instance from its result.
 * @param target Function or method receiver, or null for a named global call.
 * @param method Property to invoke, or no name for a direct call.
 * @param arguments Borrowed native arguments.
 * @param nativeType Exact registered native type expected by the caller.
 * @return Shared native ownership, empty for null or undefined.
 */
std::shared_ptr<void> Runtime::CallNative(
    const ObjectHandle*             target,
    std::optional<std::string_view> method,
    std::span<const NativeValue>    arguments,
    const void*                     nativeType) {
    /**
     * @brief Context that keeps the JS return value alive until native extraction completes.
     */
    ContextScope scope(*this);
    try {
        return UnwrapNativeObject(
            InvokeJavaScript(scope.context_, target, method, arguments), nativeType);
    } catch (const std::exception& error) {
        throw std::runtime_error(scope.DescribeError(method.value_or("<call>"), error.what()));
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
        throw std::runtime_error(scope.DescribeError(name, error.what()));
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
    /**
     * @brief Current context, destination and validated property key.
     */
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
    /**
     * @brief Stable staging entry that survives splice into the runtime's list.
     */
    auto entry = pending.insert(pending.end(), std::make_unique<Callback>(std::move(callback)));

    /**
     * @brief JavaScript function dispatching through the stable callback.
     */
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
 * @brief Clear the handle and queue the callback without running any captured destructors.
 * @param info Collected function's callback record.
 */
void Runtime::Callback::ResetHandle(const v8::WeakCallbackInfo<Callback>& info) {
    /**
     * @brief Callback being cleared before the deferred release may run.
     */
    auto* callback = info.GetParameter();
    callback->wrapper_.Reset();
    // A staged callback stays rooted by local handles until it is published.
    auto& runtime = *callback->owner_;
    runtime.retired_callbacks_.splice(
        runtime.retired_callbacks_.end(), runtime.callbacks_, callback->entry_);
    runtime.QueueCollected();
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
    /**
     * @brief Current context, destination and validated property key.
     */
    ContextScope scope(*this);
    const auto   destination = ResolveTarget(scope.context_, target);
    const auto   key         = CheckName(isolate_, scope.context_, destination, name);

    /**
     * @brief Staging entry kept only if the property is published successfully.
     */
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
    /**
     * @brief Current context, destination and validated property key.
     */
    ContextScope scope(*this);
    const auto   destination = ResolveTarget(scope.context_, target);
    const auto   key         = CheckName(isolate_, scope.context_, destination, name);

    /**
     * @brief Callback storage prepared privately before the binding becomes visible.
     */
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
 * @brief Retain one wrapper so subsequent uses can keep the object's JavaScript identity.
 * @param object Native instance and its class identity.
 * @return Persistent handle to the new wrapper.
 */
Object Runtime::RetainNativeObject(NativeObject&& object) {
    if (!object.object_) {
        throw std::invalid_argument("cannot wrap an empty C++ instance");
    }

    /**
     * @brief Enter this interpreter before creating the wrapper and persistent handle.
     */
    ContextScope scope(*this);
    return RetainObject(WrapNativeObject(scope.context_, std::move(object)));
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
        /**
         * @brief Field name checked on the newly assembled object.
         */
        const auto property = CheckName(isolate_, context, object, field.name_);
        if (const auto* data = std::get_if<NativeValue>(&field.item_)) {
            DefineBinding(context, object, property, OpenValue(context, *data), attributes);
        } else {
            /**
             * @brief V8 function retaining its native callable independently of the descriptor.
             */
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

    /**
     * @brief Current context and validated global key.
     */
    ContextScope scope(*this);
    const auto   key = CheckName(isolate_, scope.context_, scope.context_->Global(), name);

    /**
     * @brief Wrapper and callback storage staged until the global can be published.
     */
    const auto   wrapper = v8::Object::New(isolate_);
    CallbackList pending;
    for (const auto& method : methods) {
        /**
         * @brief Bind each method or accessor to the instance retained by this runtime.
         */
        const auto methodKey = MakeString(isolate_, method.name_);
        const auto make      = [&](const NativeMethod::Invoker& invoke) {
            return MakeFunction(
                scope.context_,
                methodKey,
                pending,
                [this, receiver = object.get(), invoke](const CallInfo& info) {
                    ReturnValue(info, WithArguments(info, [&](const NativeArguments& arguments) {
                                    return invoke(receiver, arguments);
                                }));
                });
        };
        const auto function = make(method.invoke_);
        if (method.setter_) {
            /**
             * @brief An empty setter creates a read-only accessor.
             */
            const auto setter = *method.setter_ ? make(*method.setter_) : v8::Local<v8::Function>{};
            wrapper->SetAccessorProperty(methodKey, function, setter, v8::None);
        } else {
            DefineBinding(scope.context_, wrapper, methodKey, function, v8::None);
        }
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
 * @param target Optional namespace in this context, null for global publication.
 */
void Runtime::PublishClass(
    std::string_view              name,
    const void*                   nativeType,
    const NativeConstructor&      constructor,
    std::span<const NativeMethod> methods,
    const ObjectHandle* target) {
    if (!constructor) {
        throw std::invalid_argument("native class needs a constructor");
    }

    /**
     * @brief Current context and validated global key.
     */
    ContextScope scope(*this);
    const auto   key = CheckName(isolate_, scope.context_, ResolveTarget(scope.context_, target), name);

    /**
     * @brief Staged constructor and methods retained once the class is published.
     */
    CallbackList pending;
    pending.push_back(std::make_unique<Callback>([this, constructor](const CallInfo& info) {
        if (!info.IsConstructCall()) {
            throw std::invalid_argument("native class constructor requires new");
        }
        auto object = WithArguments(info, constructor);
        if (!object.fresh_) {
            if (auto existing = FindNativeWrapper(object); !existing.IsEmpty()) {
                info.GetReturnValue().Set(existing);
                return;
            }
        }
        AttachInstance(
            info.This(), std::move(object), ReadExternal(info.Data().As<v8::External>()));
    }));

    /**
     * @brief Constructor template with one internal field for the instance pointer.
     */
    const auto* classId = pending.back().get();
    const auto  type =
        v8::FunctionTemplate::New(isolate_, Dispatch, MakeExternal(isolate_, pending.back().get()));
    type->SetClassName(key);
    const auto instance = type->InstanceTemplate();
    instance->SetInternalFieldCount(1);

    /**
     * @brief Signature limiting callbacks to receivers of this registered class.
     */
    const auto signature = v8::Signature::New(isolate_, type);
    const auto make      = [&](const NativeMethod::Invoker& invoke) {
        pending.push_back(std::make_unique<Callback>([this, classId, invoke](const CallInfo& info) {
            /**
             * @brief Native instance record kept alive by the active receiver.
             */
            const auto* instance = ReadNativeInstance(info.This());
            if (!instance || instance->class_id_ != classId) {
                throw std::invalid_argument("invalid receiver for native method");
            }

            /**
             * @brief Owned wrappers already keep the native object alive. Borrowed wrappers
             * pin it only for the duration of this call.
             */
            std::shared_ptr<void> pinned;
            const auto*           owned = std::get_if<std::shared_ptr<void>>(&instance->owner_);
            if (!owned) {
                pinned = instance->LockObject();
                if (!pinned) {
                    throw std::runtime_error("native C++ object has expired");
                }
                owned = &pinned;
            }
            ReturnValue(info, WithArguments(info, [&](const NativeArguments& arguments) {
                            return invoke(owned->get(), arguments);
                        }));
        }));

        /**
         * @brief Non-constructible prototype method tied to this class.
         */
        return v8::FunctionTemplate::New(
            isolate_,
            Dispatch,
            MakeExternal(isolate_, pending.back().get()),
            signature,
            0,
            v8::ConstructorBehavior::kThrow);
    };

    /*
     * Choose the descriptor at registration. Calls need no member-kind dispatch.
     */
    for (const auto& method : methods) {
        /**
         * @brief Prototype property and its receiver-checked method or getter.
         */
        const auto key      = MakeString(isolate_, method.name_);
        const auto function = make(method.invoke_);
        if (method.setter_) {
            /**
             * @brief Omit the setter entirely for read-only fields.
             */
            const auto setter =
                *method.setter_ ? make(*method.setter_) : v8::Local<v8::FunctionTemplate>{};
            type->PrototypeTemplate()->SetAccessorProperty(key, function, setter, v8::DontEnum);
        } else {
            type->PrototypeTemplate()->Set(key, function, v8::DontEnum);
        }
    }

    /**
     * @brief Stage the first registration for this native type before publishing the constructor.
     */
    const auto function          = RequireLocal(type->GetFunction(scope.context_));
    const auto [entry, inserted] = registered_classes_.try_emplace(nativeType);
    try {
        if (inserted) {
            entry->second.class_id_ = classId;
            entry->second.instance_.Reset(isolate_, instance);
        }
        entry->second.templates_.emplace_back(isolate_, type);
        try {
            DefineBinding(scope.context_, ResolveTarget(scope.context_, target), key, function);
        } catch (...) {
            entry->second.templates_.pop_back();
            throw;
        }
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
 * @tparam Native NativeObject reference type, which determines whether ownership can move.
 * @param context Entered V8 context.
 * @param result Native instance borrowed or moved when attaching a wrapper.
 * @return Existing or newly created JavaScript wrapper, or null for an empty pointer.
 */
template <class Native>
v8::Local<v8::Value> Runtime::WrapNativeObject(v8::Local<v8::Context> context, Native&& result) {
    if (!result.object_) {
        return v8::Null(isolate_);
    }
    if (!result.fresh_) {
        if (auto existing = FindNativeWrapper(result); !existing.IsEmpty()) {
            return existing;
        }
    }

    /**
     * @brief Instance template and receiver identity from the per-interpreter class registry.
     */
    const auto entry = registered_classes_.find(result.type_);
    if (entry == registered_classes_.end()) {
        throw std::invalid_argument(
            "C++ class is not registered in this interpreter; bind it with BindClass or "
            "ExposeClass");
    }
    const auto wrapper = RequireLocal(entry->second.instance_.Get(isolate_)->NewInstance(context));
    if constexpr (std::is_lvalue_reference_v<Native>) {
        AttachInstance(wrapper, NativeObject(result), entry->second.class_id_);
    } else {
        AttachInstance(wrapper, std::move(result), entry->second.class_id_);
    }
    return wrapper;
}

/**
 * @brief Reuse a weakly tracked wrapper for the same native instance while it is live.
 * @param object Incoming instance, whose ownership can be shared with a borrowed wrapper.
 * @return Existing JS object, or an empty handle.
 */
v8::Local<v8::Object> Runtime::FindNativeWrapper(const NativeObject& object) {
    const auto [first, last] = instances_.equal_range(object.object_.get());
    for (auto entry = first; entry != last; ++entry) {
        auto& instance = entry->second;
        if (instance.native_type_ == object.type_ && !instance.wrapper_.IsEmpty() &&
            instance.HasOwner(object.object_)) {
            // Honor incoming shared ownership without changing the JS object's identity.
            if (!object.borrowed_ && std::holds_alternative<std::weak_ptr<void>>(instance.owner_)) {
                instance.owner_ = object.object_;
            }
            return instance.wrapper_.Get(isolate_);
        }
    }
    return {};
}

/**
 * @brief Get native ownership from a genuine wrapper of the declared type.
 * @param value JavaScript argument to unwrap.
 * @param nativeType Expected C++ type identity.
 * @return Shared pointer to the native object, empty for null or undefined.
 */
std::shared_ptr<void> Runtime::UnwrapNativeObject(
    v8::Local<v8::Value> value,
    const void*          nativeType) {
    if (value->IsNullOrUndefined()) {
        return {};
    }
    const auto entry = registered_classes_.find(nativeType);
    if (!value->IsObject() || entry == registered_classes_.end() ||
        !std::ranges::any_of(entry->second.templates_, [&](const auto& type) {
            return type.Get(isolate_)->HasInstance(value);
        })) {
        throw std::invalid_argument("JavaScript object does not wrap the expected C++ class");
    }
    const auto* instance = ReadNativeInstance(value.As<v8::Object>());
    if (!instance || instance->native_type_ != nativeType) {
        throw std::invalid_argument("JavaScript object does not wrap the expected C++ class");
    }
    auto object = instance->LockObject();
    if (!object) {
        throw std::runtime_error("native C++ object has expired");
    }
    return object;
}

/**
 * @brief Translate C++ failures to JavaScript while preserving exceptions from property reads.
 * @param info Borrowed V8 call information.
 */
void Runtime::Dispatch(const CallInfo& info) {
    /**
     * @brief Current isolate and the callback retained by the runtime.
     */
    auto* isolate  = info.GetIsolate();
    auto* callback = static_cast<Callback*>(ReadExternal(info.Data().As<v8::External>()));

    /**
     * @brief Error returned to JavaScript after the conversion catcher exits.
     */
    v8::Local<v8::Value> error;
    {
        /**
         * @brief Captures exceptions raised by JavaScript during argument or result conversion.
         */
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
 * @param object Native type and ownership for this wrapper.
 * @param classId Stable identity of the registered constructor.
 */
void Runtime::AttachInstance(
    v8::Local<v8::Object> receiver,
    NativeObject&&        object,
    const void*           classId) {
    if (!object.object_) {
        throw std::runtime_error("native class factory did not return an object");
    }

    /**
     * @brief Native address and record kept stable until the deferred GC release pass.
     */
    const auto address = object.object_.get();
    auto       entry   = instances_.emplace(
        address, NativeInstance{this, classId, object.type_, address, {}, {}, nullptr});
    auto& instance = entry->second;
    if (object.borrowed_) {
        instance.owner_ = std::weak_ptr<void>(object.object_);
    } else {
        instance.owner_ = std::move(object.object_);
    }

    receiver->SetInternalField(0, MakeExternal(isolate_, std::addressof(instance)));
    instance.wrapper_.Reset(isolate_, receiver);
    instance.wrapper_.SetWeak(
        std::addressof(instance), NativeInstance::ResetHandle, v8::WeakCallbackType::kParameter);
    ++live_instances_;

    // Release earlier wrappers here so a long allocation loop cannot retain a whole script's worth.
    if (isolate_state_->pending_releases_) {
        DrainIsolateCollected();
    }
}

}  // namespace XOS::Interpreter::Detail
