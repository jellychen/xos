/**
 * @file runtime.cc
 * @brief QuickJS implementation of context, binding and object operations.
 */

#include "runtime.h"

#include "callback.h"
#include "native.h"
#include "object-handle.h"
#include "scope.h"
#include "state.h"
#ifdef XOS_QUICKJS_INSPECTOR
#include "debugger.h"
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <system_error>

#ifdef XOS_QUICKJS_BUNDLED
/**
 * @brief Allocate a dense array of initialized slots in the bundled engine.
 * @param context Target realm.
 * @param count Number of elements.
 * @param slots Receives a borrowed range valid until the array is modified.
 * @return Owned array or exception sentinel.
 */
extern "C" JSValue PetNewDenseArray(JSContext* context, int count, JSValue** slots);

/**
 * @brief Share fixed backing memory without retaining the QuickJS context.
 * @param context Current context.
 * @param obj Borrowed candidate buffer.
 * @param size Output byte count on success.
 * @param adopt Called once for storage originally allocated by QuickJS.
 * @param release Called when JS relinquishes its reference.
 * @return Pointer to the engine's shared owner, or null if the buffer cannot be pinned.
 */
extern "C" void* PetPinArrayBuffer(
    JSContext*   context,
    JSValueConst obj,
    std::size_t* size,
    void* (*adopt)(void*),
    JSFreeArrayBufferDataFunc* release);

/**
 * @brief Drop unexecuted jobs before closing their realm.
 * @param context Context whose jobs should be removed.
 */
extern "C" void PetDiscardContextJobs(JSContext* context);
#endif

namespace XOS::Interpreter::Detail {

namespace {

/**
 * @brief Drop the JS reference to an allocation on collection or detachment.
 * @param runtime Unused engine heap.
 * @param payload Shared owner installed by ShareBuffer or PinBuffer.
 * @param data Address already held by the owner.
 */
void ReleaseBuffer(
    [[maybe_unused]] JSRuntime* runtime,
    void*                       payload,
    [[maybe_unused]] void*      data) noexcept {
    delete static_cast<std::shared_ptr<void>*>(payload);
}

#ifdef XOS_QUICKJS_BUNDLED
/**
 * @brief Adopt a default-allocator block without freeing it if either allocation fails.
 * @param data Writable storage still owned by QuickJS until this operation succeeds.
 * @return Engine-owned reference to the bytes, or null on allocation failure.
 */
void* AdoptBuffer(void* data) noexcept {
    using Allocation = std::unique_ptr<void, decltype(&std::free)>;
    try {
        /**
         * @brief Allocate the JS owner first. Only the final nonthrowing steps adopt the bytes.
         */
        auto owner  = std::make_unique<std::shared_ptr<void>>();
        auto memory = std::make_shared<Allocation>(data, &std::free);
        *owner      = std::shared_ptr<void>(std::move(memory), data);
        return owner.release();
    } catch (...) {
        return nullptr;
    }
}
#endif

#if !defined(XOS_QUICKJS_BUNDLED) && QJS_VERSION_MAJOR == 0 && QJS_VERSION_MINOR == 15 && \
    QJS_VERSION_PATCH == 1
/**
 * @brief Preserve array holes in the external 0.15.1 SDK when appending to a sparse array.
 * @param context Calling realm.
 * @param receiver Array or array-like receiver, converted once using ToObject.
 * @param count Number of arguments to append.
 * @param values Borrowed elements in argument order.
 * @return Updated length or a pending JavaScript exception.
 * @details The bundled engine guards the dense fast path internally. An unmodified external
 *          library does not expose the initialized element count, so use ordinary property sets.
 */
JSValue AppendElements(JSContext* context, JSValueConst receiver, int count, JSValueConst* values) {
    /**
     * @brief Array-like receiver and the original length before appending arguments.
     */
    const JsValue object(context, JS_ToObject(context, receiver));
    std::int64_t  length = 0;
    if (JS_IsException(object.Get()) || JS_GetLength(context, object.Get(), &length) < 0) {
        return JS_EXCEPTION;
    }

    /**
     * @brief Largest exactly representable JavaScript array-like length.
     */
    constexpr std::int64_t kMaxLength = (std::int64_t{1} << 53) - 1;
    if (length > kMaxLength - count) {
        return JS_ThrowTypeError(context, "array length exceeds the safe integer range");
    }
    for (int i = 0; i < count; ++i) {
        if (JS_SetPropertyInt64(
                context, object.Get(), length + i, JS_DupValue(context, values[i])) < 0) {
            return JS_EXCEPTION;
        }
    }
    length += count;
    if (JS_SetLength(context, object.Get(), length) < 0) {
        return JS_EXCEPTION;
    }
    return JS_NewInt64(context, length);
}
#endif

/**
 * @brief Provide quiet console methods until a host installs its own observer.
 * @param context Calling context, unused.
 * @param receiver Console object, unused.
 * @param count Argument count, unused.
 * @param values Borrowed arguments, intentionally ignored.
 * @return JavaScript undefined.
 */
JSValue IgnoreConsole(
    [[maybe_unused]] JSContext*    context,
    [[maybe_unused]] JSValueConst  receiver,
    [[maybe_unused]] int           count,
    [[maybe_unused]] JSValueConst* values) noexcept {
    return JS_UNDEFINED;
}

/**
 * @brief Default console methods available before extension installation.
 */
constexpr JSCFunctionListEntry kConsoleMethods[] = {
    JS_CFUNC_DEF("debug", 0, IgnoreConsole),
    JS_CFUNC_DEF("info", 0, IgnoreConsole),
    JS_CFUNC_DEF("log", 0, IgnoreConsole),
    JS_CFUNC_DEF("warn", 0, IgnoreConsole),
    JS_CFUNC_DEF("error", 0, IgnoreConsole),
    JS_CFUNC_DEF("time", 0, IgnoreConsole),
    JS_CFUNC_DEF("timeEnd", 0, IgnoreConsole),
    JS_CFUNC_DEF("timeLog", 0, IgnoreConsole),
};

/**
 * @brief Keep a property atom valid through one engine operation.
 */
class Atom final {
public:

    /**
     * @brief Intern a property name in the current realm.
     * @param context Context that outlives the atom.
     * @param key UTF-8 name borrowed for interning.
     */
    Atom(JSContext* context, std::string_view key)
        : context_(context),
          atom_(JS_NewAtomLen(context, key.empty() ? "" : key.data(), key.size())) {
    }

    /**
     * @brief Forbid copying the resource owned by this scope.
     * @param other Owner whose lifetime must remain unique.
     */
    Atom(const Atom& other) = delete;

    /**
     * @brief Prevent assignment from bypassing resource cleanup.
     * @param other Owner whose lifetime must remain unique.
     * @return Assignment is unavailable.
     */
    Atom& operator=(const Atom& other) = delete;

    /**
     * @brief Release the temporary atom on the owner thread.
     */
    ~Atom() {
        JS_FreeAtom(context_, atom_);
    }

    /**
     * @brief Borrow the interned identifier.
     * @return Atom valid for this scope, or JS_ATOM_NULL on allocation failure.
     */
    [[nodiscard]] JSAtom Get() const noexcept {
        return atom_;
    }

private:

    /**
     * @brief Context paired with this owned atom until scope exit.
     */
    JSContext* context_;
    JSAtom     atom_;
};

/**
 * @brief Free the descriptor snapshot from the engine without releasing live properties.
 * @param context Realm owning the descriptor references.
 * @param descriptor Snapshot whose references are consumed exactly once.
 */
void FreeDescriptor(JSContext* context, const JSPropertyDescriptor& descriptor) {
    JS_FreeValue(context, descriptor.value);
    JS_FreeValue(context, descriptor.getter);
    JS_FreeValue(context, descriptor.setter);
}

/**
 * @brief Read the first source location recorded in a QuickJS error stack.
 * @param report Diagnostic updated in place when a complete location is available.
 */
void ReadLocation(ScriptException& report) {
    /**
     * @brief Remaining stack text. Each iteration consumes one line without copying it.
     */
    std::string_view stack(report.stack_);
    while (!stack.empty()) {
        const auto newline = stack.find('\n');
        auto       frame   = stack.substr(0, newline);
        stack.remove_prefix(newline == stack.npos ? stack.size() : newline + 1);
        const auto prefix = frame.find("at ");
        if (prefix == frame.npos) {
            continue;
        }
        frame.remove_prefix(prefix + 3);
        if (frame.ends_with(')')) {
            const auto location = frame.rfind(" (");
            if (location == frame.npos) {
                continue;
            }
            frame = frame.substr(location + 2, frame.size() - location - 3);
        }

        /**
         * @brief Parse the two rightmost separators so drive prefixes and URL schemes survive.
         */
        const auto column = frame.rfind(':');
        const auto line =
            column == frame.npos || column == 0 ? frame.npos : frame.rfind(':', column - 1);
        if (line == frame.npos) {
            continue;
        }
        const auto* end         = frame.data() + frame.size();
        const auto* columnStart = frame.data() + column + 1;
        const auto  lineResult =
            std::from_chars(frame.data() + line + 1, columnStart - 1, report.line_);
        const auto columnResult = std::from_chars(columnStart, end, report.column_);
        if (lineResult.ec == std::errc{} && lineResult.ptr == columnStart - 1 &&
            columnResult.ec == std::errc{} && columnResult.ptr == end) {
            report.source_name_ = frame.substr(0, line);
            return;
        }
        report.line_   = 0;
        report.column_ = 0;
    }
}

}  // namespace

/**
 * @brief Create a runtime and its persistent global context.
 */
Runtime::Runtime() : Runtime(std::make_shared<QuickJsState>()) {
}

/**
 * @brief Open another realm on an existing QuickJS heap.
 * @param state Heap retained until all sibling contexts close.
 * @throws std::bad_alloc If the engine cannot allocate the realm.
 */
Runtime::Runtime(std::shared_ptr<QuickJsState> state)
    : state_(std::move(state)), instances_(std::make_shared<QuickJsNative::Registry>()) {
    if (!state_->instances_) {
        JS_NewClassID(state_->engine_, &state_->instances_);

        /**
         * @brief Wrapper class descriptor copied by QuickJS once per heap.
         */
        JSClassDef definition{};
        definition.class_name = "Native";
        definition.finalizer  = [](JSRuntime*, JSValueConst object) {
            auto* item = static_cast<QuickJsNative*>(JS_GetOpaque(object, JS_GetClassID(object)));
            if (!item) {
                return;
            }
            if (const auto registry = item->registry_.lock()) {
                const auto [first, last] = registry->equal_range(item->address_);
                const auto found         = std::find_if(
                    first, last, [item](const auto& entry) { return entry.second == item; });
                if (found != last) {
                    registry->erase(found);
                }
            }
            item->state_->Retire(item);
        };
        if (JS_NewClass(state_->engine_, state_->instances_, &definition) < 0) {
            throw std::bad_alloc();
        }
        JS_NewClassID(state_->engine_, &state_->constructors_);

        /**
         * @brief Native constructors own their callback until the engine finalizes the function.
         */
        JSClassDef constructor{};
        constructor.class_name = "NativeConstructor";
        constructor.finalizer  = [](JSRuntime*, JSValueConst value) {
            if (auto* callback =
                    static_cast<QuickJsCallback*>(JS_GetOpaque(value, JS_GetClassID(value)))) {
                callback->state_->Retire(callback);
            }
        };
        constructor.call = [](JSContext*    context,
                              JSValueConst  function,
                              JSValueConst  target,
                              int           count,
                              JSValueConst* values,
                              int           flags) {
            if (!(flags & JS_CALL_FLAG_CONSTRUCTOR)) {
                return JS_ThrowTypeError(context, "native class constructor requires new");
            }
            const auto derived =
                JS_VALUE_GET_PTR(function) == JS_VALUE_GET_PTR(target) ? JS_UNDEFINED : target;
            return Dispatch(
                context,
                derived,
                count,
                values,
                0,
                JS_GetOpaque(function, JS_GetClassID(function)));
        };
        if (JS_NewClass(state_->engine_, state_->constructors_, &constructor) < 0) {
            throw std::bad_alloc();
        }
    }
    context_ = JS_NewContext(state_->engine_);
    if (!context_) {
        throw std::bad_alloc();
    }

    /**
     * @brief Protect the partially initialized realm until its globals are installed.
     */
    const auto release = [](JSContext* context) { JS_FreeContext(context); };
    std::unique_ptr<JSContext, decltype(release)> owned(context_, release);
    auto                                          global = Target(nullptr);
#if !defined(XOS_QUICKJS_BUNDLED) && QJS_VERSION_MAJOR == 0 && QJS_VERSION_MINOR == 15 && \
    QJS_VERSION_PATCH == 1
    /**
     * @brief Replace only the affected external SDK method, preserving its attributes.
     */
    const auto array     = Property(global.Get(), "Array");
    const auto prototype = Property(array.Get(), "prototype");
    auto push = Check(JS_NewCFunction(context_, AppendElements, "push", 1), "Array.prototype.push");
    Check(
        JS_DefinePropertyValueStr(
            context_,
            prototype.Get(),
            "push",
            push.Release(),
            JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | JS_PROP_THROW),
        "Array.prototype.push");
#endif
    /**
     * @brief Keep the default console configurable until the host installs its extensions.
     */
    const Atom performance(context_, "performance");
    const auto console = Check(JS_NewObject(context_), "console");
    Check(
        JS_SetPropertyFunctionList(
            context_, console.Get(), kConsoleMethods, std::size(kConsoleMethods)),
        "console");
    Check(
        JS_DefinePropertyValueStr(
            context_,
            global.Get(),
            "console",
            JS_DupValue(context_, console.Get()),
            JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE | JS_PROP_THROW),
        "console");
    if (performance.Get() == JS_ATOM_NULL) {
        Fail("performance");
    }
    Check(
        JS_DeleteProperty(context_, global.Get(), performance.Get(), JS_PROP_THROW), "performance");

    /**
     * @brief Retain the original String intrinsic before user code can replace it.
     */
    auto string       = Property(global.Get(), "String");
    stringify_symbol_ = string.Release();
    JS_SetContextOpaque(context_, this);
    ++state_->contexts_;
    owned.release();
}

/**
 * @brief Reset persistent handles and dispose the runtime.
 */
Runtime::~Runtime() {
    for (auto* handle : handles_) {
        JS_FreeValue(context_, std::exchange(handle->value_, JS_UNDEFINED));
    }
    prototypes_.clear();
    recent_script_.reset();
    JS_FreeValue(context_, stringify_symbol_);
    JS_SetContextOpaque(context_, nullptr);
#ifdef XOS_QUICKJS_BUNDLED
    PetDiscardContextJobs(context_);
#endif
    JS_FreeContext(context_);
    --state_->contexts_;
    JS_RunGC(state_->engine_);
    state_->Drain();
}

/**
 * @brief Create an independent global environment on the same heap.
 * @return New context, with independent lifetime and native bindings.
 */
std::shared_ptr<Runtime> Runtime::CreateContext() const {
    return std::shared_ptr<Runtime>(new Runtime(state_));
}

/**
 * @brief Request collection and dispatch completed weak callbacks.
 */
void Runtime::CollectGarbage() {
    QuickJsScope scope(*this);
    recent_script_.reset();
    JS_RunGC(state_->engine_);
}

/**
 * @brief Serialize a global script without running it.
 * @param script Borrowed UTF-8 source.
 * @param sourceName Resource name retained in the bytecode.
 * @return Owned bytes for this engine version.
 * @throws std::runtime_error On compilation or serialization failure.
 */
Bytecode Runtime::CompileBytecode(std::string_view script, std::string_view sourceName) {
    QuickJsScope      scope(*this);
    const std::string text(script);
    const std::string name(sourceName);
    const auto        code = Check(
        JS_Eval(
            context_,
            text.c_str(),
            text.size(),
            name.c_str(),
            JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY),
        sourceName);
    std::size_t size    = 0;
    const auto  release = [this](std::uint8_t* data) { js_free(context_, data); };
    const std::unique_ptr<std::uint8_t, decltype(release)> encoded(
        JS_WriteObject(context_, &size, code.Get(), JS_WRITE_OBJ_BYTECODE), release);
    if (!encoded) {
        Fail(sourceName);
    }

    /**
     * @brief Copy once from the engine allocator into the public byte vector.
     */
    const auto* first = reinterpret_cast<const std::byte*>(encoded.get());
    return Bytecode(first, first + size);
}

/**
 * @brief Decode trusted bytecode and require a global function body.
 * @param bytes Borrowed version-matched bytes.
 * @return Owned engine function bytecode.
 * @throws std::runtime_error If the script is empty, invalid or incompatible.
 */
JsValue Runtime::ReadBytecode(std::span<const std::byte> bytes) {
    if (bytes.empty()) {
        JS_ThrowSyntaxError(context_, "empty bytecode");
        Fail("<bytecode>");
    }
    auto code = Check(
        JS_ReadObject(
            context_,
            reinterpret_cast<const std::uint8_t*>(bytes.data()),
            bytes.size(),
            JS_READ_OBJ_BYTECODE),
        "<bytecode>");
    if (JS_VALUE_GET_TAG(code.Get()) != JS_TAG_FUNCTION_BYTECODE) {
        JS_ThrowTypeError(context_, "expected global script bytecode");
        Fail("<bytecode>");
    }
    return code;
}

/**
 * @brief Read a trusted script once and retain its callable wrapper.
 * @param bytes Trusted version-matched bytecode borrowed during decoding.
 * @return Retained function tied to this context.
 * @throws std::runtime_error If the script cannot be decoded.
 */
Object Runtime::LoadBytecode(std::span<const std::byte> bytes) {
    QuickJsScope scope(*this);
    auto         code   = ReadBytecode(bytes);
    JSValue      data[] = {code.Get()};
    const auto   execute =
        [](JSContext* context, JSValueConst, int, JSValueConst*, int, JSValueConst* values) {
            return JS_EvalFunction(context, JS_DupValue(context, values[0]));
        };
    auto function = Check(JS_NewCFunctionData(context_, execute, 0, 0, 1, data), "<bytecode>");
    return Retain(function.Get());
}

/**
 * @brief Execute serialized code directly, creating no persistent handle.
 * @param bytes Trusted version-matched bytecode borrowed during execution.
 * @param result Optional completion value, left untouched on failure.
 * @throws std::runtime_error If decoding or execution fails.
 */
void Runtime::RunBytecode(std::span<const std::byte> bytes, Value* result) {
    QuickJsScope scope(*this);
    auto         code = ReadBytecode(bytes);
#ifdef XOS_QUICKJS_INSPECTOR
    PetBeforeExecution(context_);
#endif
    auto value = Check(JS_EvalFunction(context_, code.Release()), "<bytecode>");
    RunJobs();
    if (result) {
        *result = FromJs(value.Get(), nullptr);
    }
}

/**
 * @brief Read the current heap and binding statistics.
 * @return Per-runtime snapshot without starting a GC.
 */
MemoryStats Runtime::GetMemoryStats() const {
    /**
     * @brief Snapshot of the shared heap. Handle and instance counts below are per context.
     */
    JSMemoryUsage usage{};
    JS_ComputeMemoryUsage(state_->engine_, &usage);

    /**
     * @brief The engine's logical footprint includes external buffers and estimated object
     * sizes. Retain the separate allocator measurement even when it is smaller.
     */
    const auto used      = static_cast<std::size_t>(usage.memory_used_size);
    const auto allocated = static_cast<std::size_t>(usage.malloc_size);
    return {
        .used_heap_bytes_  = used,
        .total_heap_bytes_ = std::max(used, allocated),
        .heap_limit_bytes_ =
            usage.malloc_limit > 0 ? static_cast<std::size_t>(usage.malloc_limit) : 0,
        .malloced_bytes_          = allocated,
        .native_contexts_         = state_->contexts_,
        .retained_object_handles_ = handles_.size(),
        .native_instances_        = instances_->size(),
    };
}

/**
 * @brief Replace the exception observer for this context.
 * @param handler New callback, or empty to remove the current callback.
 */
void Runtime::SetExceptionHandler(Interpreter::ExceptionHandler handler) {
    handler_ =
        handler ? std::make_shared<Interpreter::ExceptionHandler>(std::move(handler)) : nullptr;
}

/**
 * @brief Copy the UTF-8 representation, preserving embedded zero bytes.
 * @param value Borrowed value to stringify.
 * @return Owned string or an empty string if conversion failed.
 */
std::string Runtime::ReadString(JSValueConst value) {
    std::size_t size = 0;
    const auto* text = JS_ToCStringLen(context_, &size, value);
    if (!text) {
        return {};
    }
    const auto release = [this](const char* data) { JS_FreeCString(context_, data); };
    const std::unique_ptr<const char, decltype(release)> borrowed(text, release);
    return std::string(text, size);
}

/**
 * @brief Report a pending exception at the correct host boundary.
 * @param source Fallback origin when no stack location is available.
 * @throws std::runtime_error Always, after notifying the exception observer.
 */
[[noreturn]] void Runtime::Fail(std::string_view source) {
    if (state_->callback_entry_ != 0 && state_->callback_entry_ == state_->depth_) {
        throw std::runtime_error("JavaScript callback argument or result failed");
    }

    /**
     * @brief Save the original exception while the message and stack are inspected.
     */
    JsValue         exception(context_, JS_GetException(context_));
    ScriptException report;
    report.source_name_    = source;
    const auto nativeError = JS_IsError(exception.Get());
    report.message_ = nativeError || JS_IsString(exception.Get()) || !JS_IsObject(exception.Get())
                          ? ReadString(exception.Get())
                          : "JavaScript threw an object";
    if (JS_HasException(context_)) {
        JsValue discarded(context_, JS_GetException(context_));
    }
    if (nativeError) {
        Atom                 stackKey(context_, "stack");
        JSPropertyDescriptor stack{};
        const int found = JS_GetOwnProperty(context_, &stack, exception.Get(), stackKey.Get());
        if (found > 0) {
            JsValue value(context_, stack.value);
            JsValue getter(context_, stack.getter);
            JsValue setter(context_, stack.setter);
            if (JS_IsString(value.Get())) {
                report.stack_ = ReadString(value.Get());
                ReadLocation(report);
            }
        }
        if (JS_HasException(context_)) {
            JsValue discarded(context_, JS_GetException(context_));
        }
    }
    if (!report.message_.empty()) {
        report.message_.insert(0, "Uncaught ");
    }
    const auto log = handler_;
    if (log && state_->depth_ == 1) {
        try {
            (*log)(report);
        } catch (...) {
            // Preserve the original exception when the observer fails.
        }
    }
    auto location = report.source_name_;
    if (report.line_ > 0) {
        location += ':' + std::to_string(report.line_);
    }
    throw std::runtime_error(location + ": " + report.message_);
}

/**
 * @brief Adopt an engine result and forward any pending exception.
 * @param value Owned result or exception sentinel.
 * @param source Fallback diagnostic origin.
 * @return Owned value on success.
 * @throws std::runtime_error For a pending JavaScript exception.
 */
JsValue Runtime::Check(JSValue value, std::string_view source) {
    if (JS_IsException(value)) {
        Fail(source);
    }
    return JsValue(context_, value);
}

/**
 * @brief Check a status returned by the QuickJS C API.
 * @param result Negative for a pending exception.
 * @param source Fallback diagnostic origin.
 * @throws std::runtime_error On a negative status.
 */
void Runtime::Check(int result, std::string_view source) {
    if (result < 0) {
        Fail(source);
    }
}

/**
 * @brief Run global code and flush pending jobs at the outer host boundary.
 * @param script Borrowed source bytes.
 * @param source Name for errors and the source cache key.
 * @return Owned completion value.
 * @throws std::runtime_error On a script or job failure.
 */
JsValue Runtime::EvaluateScript(std::string_view script, std::string_view source) {
    /**
     * @brief Bound both cache keys. Debug sessions require compilation with statement hooks.
     */
    bool cacheable = script.size() <= 65536 && source.size() <= 1024;
#ifdef XOS_QUICKJS_INSPECTOR
    if (PetBeforeExecution(context_)) {
        cacheable = false;
    }
#endif
    /**
     * @brief Owned completion value kept alive across the microtask checkpoint.
     */
    JsValue result(context_, JS_UNDEFINED);
    if (cacheable && recent_script_ && recent_script_->source_ == source &&
        recent_script_->script_ == script) {
        // A reentrant host call may replace the cache while this code is executing.
        auto program = JS_DupValue(context_, recent_script_->bytecode_.Get());
        result       = Check(JS_EvalFunction(context_, program), source);
    } else {
        // QuickJS requires a terminated source range, including for borrowed substrings.
        std::string name(source);
        std::string text(script);
        // Tagged templates have per-compilation identity in the constant pool.
        if (cacheable && script.find('`') == script.npos) {
            auto program = Check(
                JS_Eval(
                    context_,
                    text.c_str(),
                    text.size(),
                    name.c_str(),
                    JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY),
                source);
            recent_script_.emplace(std::move(text), std::move(name), std::move(program));
            auto bytecode = JS_DupValue(context_, recent_script_->bytecode_.Get());
            result        = Check(JS_EvalFunction(context_, bytecode), source);
        } else {
            result = Check(
                JS_Eval(context_, text.c_str(), text.size(), name.c_str(), JS_EVAL_TYPE_GLOBAL),
                source);
        }
    }
    RunJobs();
    return result;
}

/**
 * @brief Run pending jobs once control returns from the outermost script.
 * @throws std::runtime_error If an active context reports a rejected job.
 */
void Runtime::RunJobs() {
    if (state_->depth_ != 1) {
        return;
    }
    while (auto* context = JS_GetPendingJobContext(state_->engine_)) {
        /**
         * @brief Protect the originating realm while a pending job removes itself from the queue.
         */
        const auto release = [](JSContext* retained) { JS_FreeContext(retained); };
        const std::unique_ptr<JSContext, decltype(release)> retained(
            JS_DupContext(context), release);
        const int result = JS_ExecutePendingJob(state_->engine_, &context);
        if (result < 0) {
            if (auto* runtime = static_cast<Runtime*>(JS_GetContextOpaque(context))) {
                runtime->Fail("<promise job>");
            }
            JsValue discarded(context, JS_GetException(context));
        }
    }
}

/**
 * @brief Unregister a handle before releasing its engine reference.
 * @param handle Registered handle being destroyed.
 */
void Runtime::ReleaseHandle(ObjectHandle& handle) noexcept {
    handles_.erase(&handle);
    JS_FreeValue(context_, std::exchange(handle.value_, JS_UNDEFINED));
    if (!state_->depth_ && state_->retired_) {
        state_->Drain();
    }
}

/**
 * @brief Root a JavaScript object and register it for context shutdown.
 * @param value Borrowed engine reference.
 * @return Shared handle that does not extend the context lifetime.
 * @throws std::runtime_error If the value is a primitive.
 */
std::shared_ptr<ObjectHandle> Runtime::RetainHandle(JSValueConst value) {
    if (!JS_IsObject(value)) {
        throw std::runtime_error("JavaScript value is not an object");
    }

    /**
     * @brief Hold the duplicate until registration succeeds, including on allocation failure.
     */
    JsValue retained(context_, JS_DupValue(context_, value));
    auto    handle = std::make_shared<ObjectHandle>(weak_from_this(), JS_UNDEFINED);
    handles_.insert(handle.get());
    handle->value_ = retained.Release();
    return handle;
}

/**
 * @brief Expose a persistent handle through the public object API.
 * @param value Borrowed object reference.
 * @return Handle scoped to this context.
 */
Object Runtime::Retain(JSValueConst value) {
    return Object(RetainHandle(value));
}

/**
 * @brief Hold a receiver through a possibly reentrant operation.
 * @param target Valid handle in this context, or null for the global object.
 * @return Owned receiver reference.
 */
JsValue Runtime::Target(const ObjectHandle* target) {
    return target ? JsValue(context_, JS_DupValue(context_, target->value_))
                  : Check(JS_GetGlobalObject(context_), "<global>");
}

/**
 * @brief Convert borrowed binding data into an engine argument.
 * @param value Native data, object or buffer borrowed for conversion.
 * @return Owned JavaScript reference.
 */
JsValue Runtime::Open(const std::shared_ptr<ObjectHandle>& handle) {
    if (!handles_.contains(handle.get())) {
        throw std::invalid_argument("JavaScript object belongs to another or expired interpreter");
    }
    return Target(handle.get());
}

/**
 * @brief Read a named property, including inherited accessors.
 * @param object Borrowed receiver.
 * @param name UTF-8 property key.
 * @return Owned property value.
 */
JsValue Runtime::Property(JSValueConst object, std::string_view name) {
    /**
     * @brief Temporary property key retained until the getter has completed.
     */
    const Atom key(context_, name);
    if (key.Get() == JS_ATOM_NULL) {
        Fail(name);
    }
    return Check(JS_GetProperty(context_, object, key.Get()), name);
}

/**
 * @brief Check whether a global name is already an own property.
 * @param name Global property name.
 * @return True for an own property, including one whose value is undefined.
 */
bool Runtime::HasOwnGlobal(std::string_view name) {
    QuickJsScope scope(*this);
    auto         global = Target(nullptr);
    const Atom   key(context_, name);
    if (key.Get() == JS_ATOM_NULL) {
        Fail(name);
    }
    const int found = JS_GetOwnProperty(context_, nullptr, global.Get(), key.Get());
    Check(found, name);
    return found > 0;
}

/**
 * @brief Compile and run source in the persistent context.
 * @param script Borrowed UTF-8 source.
 * @param sourceName Resource name used for diagnostics.
 * @param copyResult Whether to translate the completion value.
 * @param fields Optional selection of top-level result properties.
 * @return Owned result or null when discarded.
 */
Value Runtime::Evaluate(
    std::string_view script,
    std::string_view sourceName,
    bool             copyResult,
    FieldSelection   fields) {
    QuickJsScope scope(*this);
    auto         result = EvaluateScript(script, sourceName);
    return copyResult ? FromJs(result.Get(), fields) : Value{};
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
    QuickJsScope scope(*this);
    return PinBuffer(EvaluateScript(script, sourceName).Get());
}

/**
 * @brief Execute source and retain the object returned by QuickJS.
 * @param script Borrowed JavaScript source.
 * @param sourceName Resource name used for diagnostics.
 * @return Handle to the result object.
 */
Object Runtime::EvaluateObject(std::string_view script, std::string_view sourceName) {
    QuickJsScope scope(*this);
    return Retain(EvaluateScript(script, sourceName).Get());
}

/**
 * @brief Execute source and read the native instance carried by its result.
 * @param script Borrowed source.
 * @param sourceName Resource name used for diagnostics.
 * @param nativeType Exact registered native type expected by the caller.
 * @return Shared native ownership, empty for null or undefined.
 */
std::shared_ptr<void> Runtime::EvaluateNative(
    std::string_view script,
    std::string_view sourceName,
    const void*      nativeType) {
    QuickJsScope scope(*this);
    return Unwrap(EvaluateScript(script, sourceName).Get(), nativeType);
}

/**
 * @brief Resolve an object from a property and retain it by identity.
 * @param name Property name.
 * @param target Parent object, or null for the global object.
 * @return Persistent handle to the resolved object.
 */
Object Runtime::ResolveObject(std::string_view name, const ObjectHandle* target) {
    QuickJsScope scope(*this);
    return Retain(Property(Target(target).Get(), name).Get());
}

/**
 * @brief Copy a property into a transfer value.
 * @param name Property name.
 * @param target Parent object, or null for the global object.
 * @param fields Optional selection of top-level result properties.
 * @return Owned data.
 */
Value Runtime::ReadProperty(
    std::string_view    name,
    const ObjectHandle* target,
    FieldSelection      fields) {
    QuickJsScope scope(*this);
    return FromJs(Property(Target(target).Get(), name).Get(), fields);
}

/**
 * @brief Copy a retained JavaScript object into native data.
 * @param target Object to copy.
 * @param fields Optional selection of top-level result properties.
 * @return Owned data.
 */
Value Runtime::ReadObject(const ObjectHandle& target, FieldSelection fields) {
    QuickJsScope scope(*this);
    return FromJs(target.value_, fields);
}

/**
 * @brief Read native ownership from a retained object or a selected property.
 * @param target Retained object, or null for globalThis.
 * @param property Property name, or no name to read the object itself.
 * @param nativeType Exact registered native type expected by the caller.
 * @return Shared native ownership, empty for null or undefined.
 */
std::shared_ptr<void> Runtime::ReadNative(
    const ObjectHandle*             target,
    std::optional<std::string_view> property,
    const void*                     nativeType) {
    QuickJsScope scope(*this);
    auto         receiver = Target(target);
    return property ? Unwrap(Property(receiver.Get(), *property).Get(), nativeType)
                    : Unwrap(receiver.Get(), nativeType);
}

/**
 * @brief Convert native data recursively within the transfer depth limit.
 * @param value Borrowed data tree.
 * @param depth Zero-based nesting level.
 * @return Owned JavaScript value.
 */
inline JsValue Runtime::ToJs(const Value& value, std::size_t depth) {
    /**
     * @brief Largest magnitude to transfer as a Number without losing integer precision.
     */
    constexpr std::uint64_t kSafeInteger = (std::uint64_t{1} << 53) - 1;
    if (depth >= kMaxTransferDepth) {
        throw std::runtime_error("native data exceeds the JavaScript transfer depth");
    }
    switch (value.GetType()) {
    case Val::Type::NULL_VALUE: return JsValue(context_, JS_NULL);
    case Val::Type::BOOL:       return JsValue(context_, JS_NewBool(context_, *value.As<bool>()));
    case Val::Type::INT64:      {
        /**
         * @brief Keep large integers exact and write common Numbers directly into the slot.
         */
        const auto number = *value.As<std::int64_t>();
        if (number >= -static_cast<std::int64_t>(kSafeInteger) &&
            number <= static_cast<std::int64_t>(kSafeInteger)) {
            return JsValue(context_, JS_NewInt64(context_, number));
        }
        return Check(JS_NewBigInt64(context_, number), "<bigint>");
    }
    case Val::Type::UINT64: {
        /**
         * @brief Narrow only after checking the unsigned value against the exact Number range.
         */
        const auto number = *value.As<std::uint64_t>();
        if (number <= kSafeInteger) {
            return JsValue(context_, JS_NewInt64(context_, static_cast<std::int64_t>(number)));
        }
        return Check(JS_NewBigUint64(context_, number), "<bigint>");
    }
    case Val::Type::DOUBLE: return JsValue(context_, JS_NewFloat64(context_, *value.As<double>()));
    default:                return ToJsPayload(value, depth);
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
    QuickJsScope scope(*this);
    return Retain(Open(value).Get());
}

/**
 * @brief Convert native data into a new, retained JavaScript object.
 * @param data Transfer value borrowed until conversion finishes.
 * @return Persistent handle to the new object.
 */
Object Runtime::CreateObject(const Value& data) {
    QuickJsScope scope(*this);
    return Retain(ToJs(data).Get());
}

/**
 * @brief Pin the receiver or read a property once and pin its buffer.
 * @param target Existing object, or null for globalThis.
 * @param property Optional property to resolve.
 * @return Shared access to the original bytes.
 * @throws std::runtime_error If lookup or validation fails.
 */
ArrayBuffer Runtime::ReadBuffer(
    const ObjectHandle*             target,
    std::optional<std::string_view> property) {
    /**
     * @brief Keep the receiver alive through getter execution and pinning.
     */
    QuickJsScope scope(*this);
    if (!property && target) {
        return PinBuffer(target->value_);
    }
    auto receiver = Target(target);
    return property ? PinBuffer(Property(receiver.Get(), *property).Get())
                    : PinBuffer(receiver.Get());
}

/**
 * @brief Acquire the existing shared owner or install one on the first native access.
 * @param value Borrowed JavaScript argument or property.
 * @return Writable allocation independent of the QuickJS heap.
 * @throws std::runtime_error For incompatible inputs or an external SDK without pinning.
 */
ArrayBuffer Runtime::PinBuffer(JSValueConst value) {
#ifdef XOS_QUICKJS_BUNDLED
    /**
     * @brief The allocation remains charged to QuickJS until JS releases its reference.
     */
    std::size_t size  = 0;
    const auto* owner = static_cast<const std::shared_ptr<void>*>(
        PetPinArrayBuffer(context_, value, &size, AdoptBuffer, ReleaseBuffer));
    if (!owner) {
        throw std::runtime_error("expected a live, fixed, writable ArrayBuffer");
    }
    return ArrayBuffer(*owner, owner->get(), size);
#else
    static_cast<void>(value);
    throw std::runtime_error("ArrayBuffer pinning is unsupported by this QuickJS SDK");
#endif
}

/**
 * @brief Keep native storage alive until QuickJS detaches or collects the ArrayBuffer.
 * @param data Fixed writable native allocation.
 * @param size Length in bytes.
 * @return Retained ArrayBuffer sharing the allocation.
 * @throws std::runtime_error If QuickJS rejects the requested length or allocation.
 */
Object Runtime::ShareBuffer(std::shared_ptr<void> data, std::size_t size) {
    /**
     * @brief Keep ownership local until QuickJS successfully installs its finalizer.
     */
    QuickJsScope scope(*this);
    auto*        address = data.get();
    return Retain(OpenBuffer(ArrayBuffer(std::move(data), address, size)).Get());
}

/**
 * @brief Make QuickJS share the bytes of a native buffer without copying them.
 * @param buffer Pinned allocation or an empty native buffer.
 * @return Owned wrapper in the current realm.
 * @throws std::runtime_error If creating the buffer fails.
 */
JsValue Runtime::OpenBuffer(const ArrayBuffer& buffer) {
    if (buffer.Size() == 0) {
        return Check(JS_NewArrayBufferCopy(context_, nullptr, 0), "<buffer>");
    }

    /**
     * @brief Transfer the reference only when QuickJS has installed its finalizer.
     */
    auto owner = std::make_unique<std::shared_ptr<void>>(buffer.storage_);
    auto value = Check(
        JS_NewArrayBuffer(
            context_, buffer.Data(), buffer.Size(), ReleaseBuffer, owner.get(), false),
        "<buffer>");
    owner.release();
    return value;
}

/**
 * @brief Create an unbound object with writable fields and staged native callbacks.
 * @param fields Named data, existing objects and native functions to install.
 * @return Handle to the new JavaScript object.
 */
Object Runtime::CreateObject(std::span<const Binding> fields) {
    QuickJsScope scope(*this);
    return Retain(MakeObject(fields, JS_PROP_C_W_E).Get());
}

/**
 * @brief Create a native wrapper and retain it for use from C++.
 * @param object Nonempty native instance of a class registered in this runtime.
 * @return Handle that can be reused in callbacks and property bindings.
 */
Object Runtime::RetainNativeObject(NativeObject&& object) {
    QuickJsScope scope(*this);
    if (!object.object_) {
        throw std::invalid_argument("cannot retain an empty C++ object");
    }
    return Retain(Wrap(std::move(object)).Get());
}

/**
 * @brief Determine whether a retained JavaScript object is callable.
 * @param target Object to inspect.
 * @return True if the object can be called.
 */
bool Runtime::IsCallable(const ObjectHandle& target) const noexcept {
    return JS_IsFunction(context_, target.value_);
}

/**
 * @brief Serialize a retained object using QuickJS's JSON implementation.
 * @param target Object to serialize.
 * @param indentation Spaces per level, clamped to ten.
 * @return UTF-8 JSON document.
 */
std::string Runtime::StringifyObject(const ObjectHandle& target, unsigned indentation) {
    QuickJsScope scope(*this);

    /**
     * @brief Match the JSON.stringify indentation limit and keep the gap alive for the call.
     */
    const auto spacing = std::string(std::min(indentation, 10u), ' ');
    auto       gap     = Check(JS_NewStringLen(context_, spacing.data(), spacing.size()), "<json>");
    auto       encoded =
        Check(JS_JSONStringify(context_, target.value_, JS_UNDEFINED, gap.Get()), "<json>");
    if (!JS_IsString(encoded.Get())) {
        throw std::runtime_error("JavaScript value has no JSON representation");
    }
    return ReadString(encoded.Get());
}

/**
 * @brief Call a function or constructor in this context.
 * @param target Borrowed receiver, or null for the global object.
 * @param name Optional method name, omitted for a direct call.
 * @param arguments Arguments borrowed until the synchronous call returns.
 * @param construct Select constructor invocation.
 * @return Owned JavaScript result.
 * @throws std::runtime_error For an invalid target or JavaScript exception.
 */
JsValue Runtime::Invoke(
    const ObjectHandle*             target,
    std::optional<std::string_view> name,
    std::span<const NativeValue>    arguments,
    bool                            construct) {
    if (arguments.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("too many JavaScript call arguments");
    }

    /**
     * @brief Inline argument slots with a heap fallback for longer calls.
     */
    std::array<JSValue, 8> inlineValues;
    std::vector<JSValue>   heapValues;
    std::span<JSValue>     values(inlineValues);
    if (arguments.size() > values.size()) {
        heapValues.resize(arguments.size());
        values = heapValues;
    }

    /**
     * @brief Release only the arguments whose conversions have completed.
     */
    std::size_t initialized = 0;
    const auto  cleanup     = [&](JSValue*) {
        for (std::size_t i = 0; i < initialized; ++i) {
            JS_FreeValue(context_, values[i]);
        }
    };
    const std::unique_ptr<JSValue, decltype(cleanup)> owned(values.data(), cleanup);
    try {
        for (const auto& argument : arguments) {
            values[initialized++] = Open(argument).Release();
        }
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(error.what());
    }

    /*
     * Finish reading all borrowed inputs before debugger hooks or JS getters can reenter C++.
     */
    auto object = Target(target);
#ifdef XOS_QUICKJS_INSPECTOR
    PetBeforeExecution(context_);
#endif

    /**
     * @brief Keep the receiver for method calls and transfer it directly for plain functions.
     */
    auto       callable  = name ? Property(object.Get(), *name) : std::move(object);
    const auto operation = name.value_or(construct ? "<new>" : "<call>");
    if (!(construct ? JS_IsConstructor(context_, callable.Get())
                    : JS_IsFunction(context_, callable.Get()))) {
        throw std::runtime_error(
            construct ? "JavaScript value is not a constructor"
                      : "JavaScript value is not callable");
    }

    const auto count  = static_cast<int>(arguments.size());
    auto       result = Check(
        construct ? JS_CallConstructor(context_, callable.Get(), count, values.data())
                  : JS_Call(
                        context_,
                        callable.Get(),
                        name ? object.Get() : JS_UNDEFINED,
                        count,
                        values.data()),
        operation);
    RunJobs();
    return result;
}

/**
 * @brief Call a JavaScript function and optionally copy its result.
 * @param target Function or method receiver, or null for a named global call.
 * @param method Property to invoke, or no name for a direct call.
 * @param arguments Borrowed native arguments.
 * @param copyResult Whether to convert the completion value.
 * @param fields Optional selection of top-level result properties.
 * @return Owned completion value or null when discarded.
 */
Value Runtime::CallValue(
    const ObjectHandle*             target,
    std::optional<std::string_view> method,
    std::span<const NativeValue>    arguments,
    bool                            copyResult,
    FieldSelection                  fields) {
    QuickJsScope scope(*this);
    auto         result = Invoke(target, method, arguments, false);
    return copyResult ? FromJs(result.Get(), fields) : Value{};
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
    QuickJsScope scope(*this);
    return PinBuffer(Invoke(target, method, arguments, false).Get());
}

/**
 * @brief Call a JavaScript function and retain the result's identity.
 * @param target Function or method receiver, or null for a named global call.
 * @param method Property to invoke, or no name for a direct call.
 * @param arguments Borrowed native arguments.
 * @param construct Whether to invoke the target as a constructor.
 * @return Persistent object handle.
 */
Object Runtime::CallObject(
    const ObjectHandle*             target,
    std::optional<std::string_view> method,
    std::span<const NativeValue>    arguments,
    bool                            construct) {
    QuickJsScope scope(*this);
    return Retain(Invoke(target, method, arguments, construct).Get());
}

/**
 * @brief Call a JavaScript function and extract native ownership from the result.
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
    QuickJsScope scope(*this);
    return Unwrap(Invoke(target, method, arguments, false).Get(), nativeType);
}

/**
 * @brief Convert an input while the caller still owns all borrowed spans and strings.
 * @param value Host argument prepared for a synchronous operation.
 * @return Owned reference for the current call.
 * @throws std::invalid_argument For a foreign or expired handle.
 */
JsValue Runtime::Open(const NativeValue& value) {
    if (const auto* data = std::get_if<Value>(&value)) {
        return ToJs(*data);
    }
    if (const auto* handle = std::get_if<std::shared_ptr<ObjectHandle>>(&value)) {
        return Open(*handle);
    }
    if (const auto* bytes = std::get_if<std::span<const std::byte>>(&value)) {
        return Check(
            JS_NewArrayBufferCopy(
                context_, reinterpret_cast<const std::uint8_t*>(bytes->data()), bytes->size()),
            "<buffer>");
    }
    if (const auto* text = std::get_if<std::string_view>(&value)) {
        return Check(
            JS_NewStringLen(context_, text->empty() ? "" : text->data(), text->size()), "<string>");
    }
    if (const auto* buffer = std::get_if<ArrayBuffer>(&value)) {
        return OpenBuffer(*buffer);
    }
    if (std::holds_alternative<Undefined>(value)) {
        return JsValue(context_, JS_UNDEFINED);
    }
    return Wrap(std::get<NativeObject>(value));
}

/**
 * @brief Transfer a native callback result into the active call frame.
 * @param value Callback result moved from the host.
 * @return Owned reference for the QuickJS caller.
 */
JsValue Runtime::Return(NativeResult&& value) {
    if (const auto* data = std::get_if<Value>(&value)) {
        return ToJs(*data);
    }
    if (auto* native = std::get_if<NativeObject>(&value)) {
        return Wrap(std::move(*native));
    }
    if (const auto* buffer = std::get_if<ArrayBuffer>(&value)) {
        return OpenBuffer(*buffer);
    }
    if (std::holds_alternative<Undefined>(value)) {
        return JsValue(context_, JS_UNDEFINED);
    }
    return Open(std::get<std::shared_ptr<ObjectHandle>>(value));
}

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
JSValue Runtime::Dispatch(
    JSContext*           context,
    JSValueConst         receiver,
    int                  count,
    JSValueConst*        values,
    [[maybe_unused]] int magic,
    void*                opaque) noexcept {
    /**
     * @brief Realm and callback payload borrowed until this native invocation returns.
     */
    auto* runtime = static_cast<Runtime*>(JS_GetContextOpaque(context));
    auto* payload = static_cast<QuickJsCallback*>(opaque);
    if (!runtime) {
        return JS_ThrowTypeError(context, "native callback belongs to a closed interpreter");
    }

    /**
     * @brief Preserve the outer callback depth across synchronous calls back into JavaScript.
     */
    auto&      entry    = runtime->state_->callback_entry_;
    const auto original = std::exchange(entry, runtime->state_->depth_);
    const auto restore  = [&](std::size_t*) { entry = original; };
    const std::unique_ptr<std::size_t, decltype(restore)> active(&entry, restore);
    try {
        return payload->function_(*runtime, receiver, count, values).Release();
    } catch (const std::exception& error) {
        if (JS_HasException(context)) {
            return JS_EXCEPTION;
        }
        return JS_ThrowInternalError(context, "%s", error.what());
    } catch (...) {
        return JS_ThrowInternalError(context, "unknown native callback error");
    }
}

/**
 * @brief Create a callable with deferred native destruction.
 * @param name Diagnostic name copied into the function.
 * @param callback Callable transferred to the closure.
 * @param constructor Require construction with new.
 * @return Owned function reference.
 */
JsValue Runtime::MakeFunction(std::string_view name, Callback callback, bool constructor) {
    auto body      = std::make_unique<QuickJsCallback>();
    body->destroy_ = [](QuickJsRetired* item) noexcept {
        delete static_cast<QuickJsCallback*>(item);
    };
    body->state_    = state_.get();
    body->function_ = std::move(callback);
    JsValue function(context_, JS_UNDEFINED);
    if (constructor) {
        const JsValue prototype(context_, JS_GetFunctionProto(context_));
        function =
            Check(JS_NewObjectProtoClass(context_, prototype.Get(), state_->constructors_), name);
        JS_SetConstructorBit(context_, function.Get(), true);
        if (JS_SetOpaque(function.Get(), body.get()) < 0) {
            throw std::runtime_error("could not attach native constructor");
        }
    } else {
        function = Check(
            JS_NewCClosure(
                context_,
                Dispatch,
                nullptr,
                [](void* payload) {
                    auto* item = static_cast<QuickJsCallback*>(payload);
                    item->state_->Retire(item);
                },
                0,
                0,
                body.get()),
            name);
    }
    body.release();
    auto label = Check(JS_NewStringLen(context_, name.data(), name.size()), name);
    Check(
        JS_DefinePropertyValueStr(
            context_,
            function.Get(),
            "name",
            label.Release(),
            JS_PROP_CONFIGURABLE | JS_PROP_THROW),
        name);
    return function;
}

/**
 * @brief Assign native data or a persistent object using JavaScript property semantics.
 * @param name Property name.
 * @param value Prepared data or object from this interpreter.
 * @param target Destination object, or null for the global object.
 */
void Runtime::AssignValue(
    std::string_view    name,
    const NativeValue&  value,
    const ObjectHandle* target) {
    QuickJsScope scope(*this);
    auto         receiver = Target(target);
    const Atom   atom(context_, name);
    if (atom.Get() == JS_ATOM_NULL) {
        Fail(name);
    }
    JsValue opened(context_, JS_UNDEFINED);
    try {
        opened = Open(value);
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(error.what());
    }
    Check(JS_SetProperty(context_, receiver.Get(), atom.Get(), opened.Release()), name);
}

/**
 * @brief Define a property and report any rejected definition.
 * @param receiver Borrowed object being initialized.
 * @param name UTF-8 property key.
 * @param value Owned value transferred to the property.
 * @param flags QuickJS property attributes.
 */
void Runtime::Define(JSValueConst receiver, std::string_view name, JsValue value, int flags) {
    if (name.empty() || JS_IsProxy(receiver)) {
        throw std::invalid_argument("invalid JavaScript binding name or target");
    }
    const Atom atom(context_, name);
    if (atom.Get() == JS_ATOM_NULL) {
        Fail(name);
    }
    const auto found = JS_GetOwnProperty(context_, nullptr, receiver, atom.Get());
    Check(found, name);
    if (found > 0) {
        throw std::invalid_argument("JavaScript binding already exists: " + std::string(name));
    }
    Check(
        JS_DefinePropertyValue(
            context_, receiver, atom.Get(), value.Release(), flags | JS_PROP_THROW),
        name);
}

/**
 * @brief Install a data or persistent object binding.
 * @param name Nonempty unused global name.
 * @param value Native data or an existing object in the context.
 * @param target Destination object, or null for the global object.
 */
void Runtime::PublishValue(
    std::string_view    name,
    const NativeValue&  value,
    const ObjectHandle* target) {
    QuickJsScope scope(*this);
    auto         receiver = Target(target);
    Define(receiver.Get(), name, Open(value), JS_PROP_ENUMERABLE);
}

/**
 * @brief Install a global function.
 * @param name Nonempty unused global name.
 * @param function Native callback transferred to the runtime.
 * @param target Destination object, or null for the global object.
 */
void Runtime::PublishFunction(
    std::string_view    name,
    NativeFunction&&    function,
    const ObjectHandle* target) {
    QuickJsScope scope(*this);
    auto         receiver = Target(target);
    Define(
        receiver.Get(),
        name,
        MakeFunction(
            name,
            [function = std::move(function)](
                Runtime& runtime, JSValueConst, int count, const JSValue* values) {
                return runtime.Return(function(NativeArguments(runtime, values, count)));
            }),
        JS_PROP_ENUMERABLE);
}

/**
 * @brief Stage a namespace before publishing any of its members.
 * @param fields Borrowed data and callable descriptors.
 * @param flags Attributes for every data or function property.
 * @return Owned namespace object.
 */
JsValue Runtime::MakeObject(std::span<const Binding> fields, int flags) {
    auto object = Check(JS_NewObject(context_), "<object>");
    for (const auto& field : fields) {
        const auto* callback = std::get_if<NativeFunction>(&field.item_);
        auto        value =
            callback
                       ? MakeFunction(
                      field.name_,
                      [function = *callback](
                          Runtime& runtime, JSValueConst, int count, const JSValue* values) {
                          return runtime.Return(function(NativeArguments(runtime, values, count)));
                      })
                       : Open(std::get<NativeValue>(field.item_));
        Define(object.Get(), field.name_, std::move(value), flags);
    }
    return object;
}

/**
 * @brief Publish a populated object after all field registrations succeed.
 * @param name Nonempty unused property name.
 * @param fields Named data and functions copied into the new object.
 * @param target Destination object, or null for the global object.
 */
void Runtime::PublishBindings(
    std::string_view         name,
    std::span<const Binding> fields,
    const ObjectHandle*      target) {
    QuickJsScope scope(*this);
    auto         receiver = Target(target);
    Define(receiver.Get(), name, MakeObject(fields, JS_PROP_ENUMERABLE), JS_PROP_ENUMERABLE);
}

/**
 * @brief Choose method or accessor semantics once while publishing a native member.
 * @param receiver Private destination object with names validated by the descriptor.
 * @param method Member name and native operations.
 * @param flags Attributes for the property.
 * @param make Creates an owned QuickJS callback bound to the correct receiver.
 * @throws std::runtime_error If QuickJS cannot install the property.
 */
template <class Make>
void Runtime::DefineMember(
    JSValueConst        receiver,
    const NativeMethod& method,
    int                 flags,
    Make&&              make) {
    /**
     * @brief Non-constructible function used as the method or the getter.
     */
    auto function = make(method.invoke_);
    if (!method.setter_) {
        Define(receiver, method.name_, std::move(function), flags);
        return;
    }

    /**
     * @brief Accessor key and optional setter, consumed only after both functions exist.
     */
    const Atom key(context_, method.name_);
    if (key.Get() == JS_ATOM_NULL) {
        Fail(method.name_);
    }
    auto setter = *method.setter_ ? make(*method.setter_) : JsValue(context_, JS_UNDEFINED);
    Check(
        JS_DefinePropertyGetSet(
            context_,
            receiver,
            key.Get(),
            function.Release(),
            setter.Release(),
            flags | JS_PROP_THROW),
        method.name_);
}

/**
 * @brief Install methods bound to one native instance.
 * @param name Nonempty unused global name.
 * @param object Shared instance retained by the exposed methods.
 * @param methods Borrowed method descriptors.
 */
void Runtime::PublishObject(
    std::string_view              name,
    const std::shared_ptr<void>&  object,
    std::span<const NativeMethod> methods) {
    QuickJsScope scope(*this);
    if (!object) {
        throw std::invalid_argument("native object is empty");
    }
    auto wrapper = Check(JS_NewObject(context_), name);
    for (const auto& method : methods) {
        DefineMember(
            wrapper.Get(), method, JS_PROP_ENUMERABLE, [&](const NativeMethod::Invoker& body) {
                return MakeFunction(
                    method.name_,
                    [object, body](
                        Runtime& runtime, JSValueConst, int count, const JSValue* values) {
                        return runtime.Return(
                            body(object.get(), NativeArguments(runtime, values, count)));
                    });
            });
    }
    Define(Target(nullptr).Get(), name, std::move(wrapper), JS_PROP_ENUMERABLE);
}

/**
 * @brief Reuse a live native wrapper or create one with an engine finalizer.
 * @param object Instance descriptor transferred into the wrapper.
 * @param prototype Borrowed constructor prototype, or undefined for registry lookup.
 * @param binding Matching class identity, or null for registry lookup.
 * @return Owned wrapper or JavaScript null for an empty instance.
 */
JsValue Runtime::Wrap(NativeObject object, JSValueConst prototype, const void* binding) {
    if (!object.object_) {
        return JsValue(context_, JS_NULL);
    }

    /**
     * @brief An address alone cannot distinguish a recycled allocation from the prior owner.
     */
    const auto address = object.object_.get();
    if (!object.fresh_) {
        const auto [first, last] = instances_->equal_range(address);
        for (auto entry = first; entry != last; ++entry) {
            auto& instance = *entry->second;
            if (instance.type_ == object.type_ && !instance.weak_.owner_before(object.object_) &&
                !object.object_.owner_before(instance.weak_)) {
                if (!object.borrowed_ && !instance.strong_) {
                    instance.strong_ = std::move(object.object_);
                }
                return JsValue(context_, JS_DupValue(context_, instance.wrapper_));
            }
        }
    }
    if (!JS_IsObject(prototype)) {
        const auto type = prototypes_.find(object.type_);
        if (type == prototypes_.end()) {
            throw std::invalid_argument("C++ class is not registered in this interpreter");
        }
        prototype = type->second.Get();
        binding   = JS_VALUE_GET_PTR(prototype);
    }
    auto wrapper =
        Check(JS_NewObjectProtoClass(context_, prototype, state_->instances_), "<native>");

    /**
     * @brief Keep native ownership local until both the index and JS opaque slot are installed.
     */
    auto instance      = std::make_unique<QuickJsNative>();
    instance->destroy_ = [](QuickJsRetired* item) noexcept {
        delete static_cast<QuickJsNative*>(item);
    };
    instance->state_    = state_.get();
    instance->registry_ = instances_;
    instance->weak_     = object.object_;
    if (!object.borrowed_) {
        instance->strong_ = std::move(object.object_);
    }
    instance->type_    = object.type_;
    instance->binding_ = binding;
    instance->address_ = address;
    instance->wrapper_ = wrapper.Get();
    const auto entry   = instances_->emplace(address, instance.get());
    if (JS_SetOpaque(wrapper.Get(), instance.get()) < 0) {
        instances_->erase(entry);
        throw std::runtime_error("could not attach native instance");
    }
    instance.release();

    // In long scripts, native allocation gives prior JS finalizers a safe release point.
    if (state_->retired_) {
        state_->Drain();
    }
    return wrapper;
}

/**
 * @brief Check exact native class identity and acquire shared ownership.
 * @param value Borrowed wrapper or nullish value.
 * @param type Expected class token.
 * @return Shared instance, empty for null or undefined.
 * @throws std::runtime_error For a type mismatch or expired borrowed instance.
 */
std::shared_ptr<void> Runtime::Unwrap(JSValueConst value, const void* type) {
    if (JS_IsUndefined(value) || JS_IsNull(value)) {
        return {};
    }

    /**
     * @brief Borrow the payload while the caller holds the original JavaScript object.
     */
    const auto* instance = static_cast<QuickJsNative*>(JS_GetOpaque(value, state_->instances_));
    if (!instance || instance->type_ != type) {
        throw std::runtime_error("JavaScript object does not wrap the expected C++ class");
    }
    auto result = instance->weak_.lock();
    if (!result) {
        throw std::runtime_error("native C++ object has expired");
    }
    return result;
}

/**
 * @brief Install a constructor and prototype methods.
 * @param name Nonempty unused property name.
 * @param nativeType Identity of the C++ type produced by this class.
 * @param constructor Native factory.
 * @param methods Borrowed method descriptors.
 * @param target Optional namespace in this context, null for global publication.
 */
void Runtime::PublishClass(
    std::string_view              name,
    const void*                   nativeType,
    const NativeConstructor&      constructor,
    std::span<const NativeMethod> methods,
    const ObjectHandle* target) {
    QuickJsScope scope(*this);
    if (!constructor) {
        throw std::invalid_argument("native class has no constructor");
    }
    auto        prototype = Check(JS_NewObject(context_), name);
    const auto* binding   = JS_VALUE_GET_PTR(prototype.Get());
    auto        function  = MakeFunction(
        name,
        [nativeType, constructor, base = prototype.Get(), binding](
            Runtime& runtime, JSValueConst derived, int count, const JSValue* values) {
            const auto prototype = JS_IsUndefined(derived) ? JsValue(runtime.context_, JS_UNDEFINED)
                                                                   : runtime.Property(derived, "prototype");
            auto       object = constructor(NativeArguments(runtime, values, count));
            if (!object.object_) {
                throw std::runtime_error("native class factory did not return an object");
            }
            object.type_ = nativeType;
            return runtime.Wrap(
                std::move(object), JS_IsObject(prototype.Get()) ? prototype.Get() : base, binding);
        },
        true);

    for (const auto& method : methods) {
        DefineMember(prototype.Get(), method, 0, [&](const NativeMethod::Invoker& body) {
            return MakeFunction(
                method.name_,
                [binding, body](
                    Runtime& runtime, JSValueConst receiver, int count, const JSValue* values) {
                    auto* instance = static_cast<QuickJsNative*>(
                        JS_GetOpaque(receiver, runtime.state_->instances_));
                    if (!instance || instance->binding_ != binding) {
                        throw std::invalid_argument("invalid receiver for native method");
                    }
                    // Strong wrappers need no refcount update for the duration of a JS method call.
                    const auto borrowed =
                        instance->strong_ ? std::shared_ptr<void>{} : instance->weak_.lock();
                    void* native = instance->strong_ ? instance->strong_.get() : borrowed.get();
                    if (!native) {
                        throw std::runtime_error("native C++ object has expired");
                    }
                    return runtime.Return(body(native, NativeArguments(runtime, values, count)));
                });
        });
    }
    Check(JS_SetConstructor(context_, function.Get(), prototype.Get()), name);

    /**
     * @brief Publish the class after staging its prototype. Roll back the index if publication
     * fails.
     */
    auto saved                = JsValue(context_, JS_DupValue(context_, prototype.Get()));
    const auto [entry, added] = prototypes_.try_emplace(nativeType, std::move(saved));
    try {
        Define(Target(target).Get(), name, std::move(function), JS_PROP_ENUMERABLE);
    } catch (...) {
        if (added) {
            prototypes_.erase(entry);
        }
        throw;
    }
}

/**
 * @brief Materialize variable-sized values separately from the scalar conversion path.
 * @param value Transfer payload requiring an allocation or a traversal.
 * @param depth Current validated nesting depth.
 * @return Owned JavaScript value.
 */
JsValue Runtime::ToJsPayload(const Value& value, std::size_t depth) {
    switch (value.GetType()) {
    case Val::Type::STRING: {
        const auto text = *value.GetString();
        return Check(JS_NewStringLen(context_, text.data(), text.size()), "<string>");
    }
    case Val::Type::BUFFER: {
        const auto bytes = *value.GetBuffer();
        return Check(JS_NewArrayBufferCopy(context_, bytes.data(), bytes.size()), "<buffer>");
    }
    case Val::Type::ARRAY: {
        const auto items = value.GetArray();
        if (items.size() > kMaxTransferNodes) {
            throw std::runtime_error("native array exceeds JavaScript transfer size");
        }
#ifdef XOS_QUICKJS_BUNDLED
        JSValue* slots = nullptr;
        auto     array =
            Check(PetNewDenseArray(context_, static_cast<int>(items.size()), &slots), "<array>");
        for (std::size_t i = 0; i < items.size(); ++i) {
            slots[i] = ToJs(items[i], depth + 1).Release();
        }
#else
        auto array = Check(JS_NewArray(context_), "<array>");
        for (std::uint32_t i = 0; i < items.size(); ++i) {
            auto item = ToJs(items[i], depth + 1);
            Check(
                JS_DefinePropertyValueUint32(
                    context_, array.Get(), i, item.Release(), JS_PROP_C_W_E | JS_PROP_THROW),
                "<array>");
        }
#endif
        return array;
    }
    case Val::Type::OBJECT: {
        auto object = Check(JS_NewObject(context_), "<object>");
        for (const auto& item : value.GetObject()) {
            const Atom key(context_, item.key_);
            if (key.Get() == JS_ATOM_NULL) {
                Fail(item.key_);
            }
            auto property = ToJs(item.value_, depth + 1);
            Check(
                JS_DefinePropertyValue(
                    context_,
                    object.Get(),
                    key.Get(),
                    property.Release(),
                    JS_PROP_C_W_E | JS_PROP_THROW),
                item.key_);
        }
        return object;
    }
    default: throw std::runtime_error("unsupported native transfer type");
    }
}

/**
 * @brief Start a bounded transfer with a fresh cycle detection stack.
 * @param value Borrowed JavaScript value.
 * @param fields Optional top-level property selection.
 * @return Owned native data tree.
 */
Value Runtime::FromJs(JSValueConst value, FieldSelection fields) {
    /*
     * Small integer results do not need a traversal stack or a node budget.
     */
    if (JS_VALUE_GET_TAG(value) == JS_TAG_INT) {
        return JS_VALUE_GET_INT(value);
    }

    // Store only ancestors, in a bounded array shared by the entire traversal.
    std::array<const void*, kMaxTransferDepth> ancestors;
    auto                                       remaining = kMaxTransferNodes;
    return CopyValue(value, fields, 0, remaining, ancestors);
}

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
Value Runtime::CopyValue(
    JSValueConst                                value,
    FieldSelection                              fields,
    std::size_t                                 depth,
    std::size_t&                                remaining,
    std::array<const void*, kMaxTransferDepth>& ancestors) {
    if (remaining == 0 || depth >= ancestors.size()) {
        throw std::runtime_error("JavaScript value exceeds the transfer size or depth limit");
    }
    --remaining;
    if (JS_IsNull(value) || JS_IsUndefined(value)) {
        return {};
    }
    if (JS_IsBool(value)) {
        return JS_ToBool(context_, value) != 0;
    }
    if (JS_VALUE_GET_TAG(value) == JS_TAG_INT) {
        return JS_VALUE_GET_INT(value);
    }
    if (JS_IsNumber(value)) {
        double number = 0;
        Check(JS_ToFloat64(context_, &number, value), "<number>");
        if (!std::isfinite(number)) {
            throw std::runtime_error("non-finite JavaScript number cannot be transferred");
        }
        return number;
    }
    if (JS_IsString(value)) {
        return ReadString(value);
    }
    if (JS_IsBigInt(value)) {
        /**
         * @brief Retain the full decimal expansion to reject BigInts that exceed both 64-bit
         * ranges.
         */
        const auto   digits      = ReadString(value);
        const auto*  end         = digits.data() + digits.size();
        std::int64_t signedValue = 0;
        if (const auto result = std::from_chars(digits.data(), end, signedValue);
            result.ec == std::errc{} && result.ptr == end) {
            return signedValue;
        }
        std::uint64_t unsignedValue = 0;
        if (const auto result = std::from_chars(digits.data(), end, unsignedValue);
            result.ec == std::errc{} && result.ptr == end) {
            return unsignedValue;
        }
        throw std::runtime_error("JavaScript BigInt exceeds 64-bit transfer range");
    }
    if (!JS_IsObject(value) || JS_IsFunction(context_, value)) {
        throw std::runtime_error("unsupported JavaScript transfer type");
    }

    /**
     * @brief Only an ancestor on the active path is a cycle. Sibling aliases remain transferable.
     */
    const void* identity = JS_VALUE_GET_PTR(value);
    const auto  path     = std::span(ancestors).first(depth);
    if (std::ranges::find(path, identity) != path.end()) {
        throw std::runtime_error("cyclic JavaScript value cannot be transferred");
    }
    ancestors[depth] = identity;

    /**
     * @brief Use the view bounds for byte data and copy other typed arrays element by element.
     */
    const int typed = JS_GetTypedArrayType(value);
    if (JS_IsArrayBuffer(value) || JS_IsDataView(value) || typed == JS_TYPED_ARRAY_INT8 ||
        typed == JS_TYPED_ARRAY_UINT8 || typed == JS_TYPED_ARRAY_UINT8C) {
        /**
         * @brief Offset and length of the view, plus total bytes available in the backing buffer.
         */
        std::size_t offset = 0;
        std::size_t length = 0;
        std::size_t total  = 0;
        auto        buffer = JsValue(context_, JS_DupValue(context_, value));
        if (JS_IsDataView(value)) {
            buffer                   = Property(value, "buffer");
            std::uint64_t byteOffset = 0;
            std::uint64_t byteLength = 0;
            Check(
                JS_ToIndex(context_, &byteOffset, Property(value, "byteOffset").Get()), "<buffer>");
            Check(
                JS_ToIndex(context_, &byteLength, Property(value, "byteLength").Get()), "<buffer>");
            if (byteOffset > std::numeric_limits<std::size_t>::max() ||
                byteLength > std::numeric_limits<std::size_t>::max()) {
                throw std::runtime_error("invalid JavaScript buffer bounds");
            }
            offset = static_cast<std::size_t>(byteOffset);
            length = static_cast<std::size_t>(byteLength);
        } else if (typed >= 0) {
            buffer = Check(
                JS_GetTypedArrayBuffer(context_, value, &offset, &length, nullptr), "<buffer>");
        }
        const auto* bytes = JS_GetArrayBuffer(context_, &total, buffer.Get());
        if (JS_HasException(context_)) {
            Fail("<buffer>");
        }
        if (JS_IsArrayBuffer(value)) {
            length = total;
        }
        if (offset > total || length > total - offset) {
            throw std::runtime_error("invalid JavaScript buffer bounds");
        }
        return length == 0 ? Value::Buffer(std::span<const std::byte>{})
                           : Value::Buffer(std::span(bytes + offset, length));
    }

    if (JS_IsArray(value) || typed >= 0) {
        std::int64_t length = 0;
        Check(JS_GetLength(context_, value, &length), "<array>");
        if (length < 0 || static_cast<std::uint64_t>(length) > remaining) {
            throw std::runtime_error("JavaScript array exceeds the transfer size limit");
        }
        std::vector<Value> items;
        items.reserve(static_cast<std::size_t>(length));
        for (std::uint32_t i = 0; i < length; ++i) {
            auto item = Check(JS_GetPropertyUint32(context_, value, i), "<array>");
            items.push_back(CopyValue(item.Get(), nullptr, depth + 1, remaining, ancestors));
        }
        return Value::TakeArray(std::move(items));
    }

    std::vector<std::string> names;
    std::vector<Val::Member> members;
    if (JS_IsMap(value) || JS_IsSet(value)) {
        const bool map    = JS_IsMap(value);
        auto       method = Property(value, map ? "entries" : "values");
        auto iterator = Check(JS_Call(context_, method.Get(), value, 0, nullptr), "<collection>");
        auto next     = Property(iterator.Get(), "next");
        std::vector<Value> items;
        for (;;) {
            auto step =
                Check(JS_Call(context_, next.Get(), iterator.Get(), 0, nullptr), "<collection>");
            if (JS_ToBool(context_, Property(step.Get(), "done").Get()) != 0) {
                break;
            }
            if (remaining == 0) {
                throw std::runtime_error("JavaScript collection exceeds the transfer size limit");
            }
            auto item = Property(step.Get(), "value");
            if (!map) {
                items.push_back(CopyValue(item.Get(), nullptr, depth + 1, remaining, ancestors));
            } else {
                auto key = Check(JS_GetPropertyUint32(context_, item.Get(), 0), "<map>");
                if (!JS_IsString(key.Get())) {
                    throw std::runtime_error("JavaScript Map keys must be strings");
                }
                auto element = Check(JS_GetPropertyUint32(context_, item.Get(), 1), "<map>");
                names.push_back(ReadString(key.Get()));
                members.push_back(
                    {{}, CopyValue(element.Get(), nullptr, depth + 1, remaining, ancestors)});
            }
        }
        if (!map) {
            return Value::TakeArray(std::move(items));
        }
        for (std::size_t i = 0; i < members.size(); ++i) {
            members[i].key_ = names[i];
        }
        return Value::TakeObject(std::move(members));
    }
    if (fields) {
        members.reserve(fields->size());
        for (const auto name : *fields) {
            auto item = Property(value, name);
            if (!JS_IsUndefined(item.Get())) {
                members.push_back(
                    {name, CopyValue(item.Get(), nullptr, depth + 1, remaining, ancestors)});
            }
        }
        return Value::TakeObject(std::move(members));
    }

    JSPropertyEnum* entries = nullptr;
    std::uint32_t   size    = 0;
    Check(
        JS_GetOwnPropertyNames(
            context_, &entries, &size, value, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY),
        "<object>");
    const auto cleanup = [&](JSPropertyEnum* data) { JS_FreePropertyEnum(context_, data, size); };
    const std::unique_ptr<JSPropertyEnum, decltype(cleanup)> properties(entries, cleanup);
    if (size > remaining) {
        throw std::runtime_error("JavaScript object exceeds the transfer size limit");
    }
    names.reserve(size);
    members.reserve(size);
    for (std::uint32_t i = 0; i < size; ++i) {
        auto key  = Check(JS_AtomToValue(context_, entries[i].atom), "<object>");
        auto item = Check(JS_GetProperty(context_, value, entries[i].atom), "<object>");
        names.push_back(ReadString(key.Get()));
        members.push_back(
            {names.back(), CopyValue(item.Get(), nullptr, depth + 1, remaining, ancestors)});
    }
    return Value::TakeObject(std::move(members));
}

/**
 * @brief Publish a replacement for a configurable global object with observed methods.
 * @param name Global object name. An absent or nullish value starts with an empty object.
 * @param methods Method names copied into their callbacks.
 * @param observer Native callback moved into shared storage for the methods.
 * @throws std::runtime_error If the replacement cannot be published.
 */
void Runtime::ObserveGlobalMethods(
    std::string_view                  name,
    std::span<const std::string_view> methods,
    MethodObserver                    observer) {
    QuickJsScope scope(*this);
    auto         global = Target(nullptr);
    const Atom   key(context_, name);
    if (key.Get() == JS_ATOM_NULL) {
        Fail(name);
    }
    JSPropertyDescriptor descriptor{};
    const int            found = JS_GetOwnProperty(context_, &descriptor, global.Get(), key.Get());
    Check(found, name);

    /**
     * @brief Keep a hidden global such as console hidden after registration.
     */
    const int visibility = found ? descriptor.flags & JS_PROP_ENUMERABLE : JS_PROP_ENUMERABLE;
    if (found > 0) {
        const bool configurable = (descriptor.flags & JS_PROP_CONFIGURABLE) != 0;
        FreeDescriptor(context_, descriptor);
        if (!configurable) {
            throw std::runtime_error(
                "JavaScript global is already installed or reserved: " + std::string(name));
        }
    }
    auto receiver = Property(global.Get(), name);
    if (JS_IsNull(receiver.Get()) || JS_IsUndefined(receiver.Get())) {
        receiver = Check(JS_NewObject(context_), name);
    }
    if (!JS_IsObject(receiver.Get()) || JS_IsProxy(receiver.Get()) || JS_IsArray(receiver.Get()) ||
        JS_IsFunction(context_, receiver.Get()) ||
        JS_GetClassID(receiver.Get()) == state_->instances_ ||
        JS_IsStrictEqual(context_, receiver.Get(), global.Get())) {
        throw std::runtime_error(
            "expected an ordinary JavaScript global object: " + std::string(name));
    }
    auto            parent      = Check(JS_GetPrototype(context_, receiver.Get()), name);
    auto            replacement = Check(JS_NewObjectProto(context_, parent.Get()), name);
    JSPropertyEnum* entries     = nullptr;
    std::uint32_t   size        = 0;
    Check(
        JS_GetOwnPropertyNames(
            context_, &entries, &size, receiver.Get(), JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK),
        name);
    const auto releaseEntries = [&](JSPropertyEnum* data) {
        JS_FreePropertyEnum(context_, data, size);
    };
    const std::unique_ptr<JSPropertyEnum, decltype(releaseEntries)> properties(
        entries, releaseEntries);
    const auto retained = RetainHandle(receiver.Get());

    for (std::uint32_t i = 0; i < size; ++i) {
        JSPropertyDescriptor entry{};
        const auto present = JS_GetOwnProperty(context_, &entry, receiver.Get(), entries[i].atom);
        Check(present, name);
        if (!present) {
            continue;
        }
        const JsValue value(context_, entry.value);
        const JsValue getter(context_, entry.getter);
        const JsValue setter(context_, entry.setter);
        auto          property = Check(JS_AtomToValue(context_, entries[i].atom), name);
        if (JS_IsString(property.Get()) &&
            std::ranges::find(methods, ReadString(property.Get())) != methods.end()) {
            /*
             * A locked method cannot be replaced by an ordinary writable adapter.
             */
            if (!(entry.flags & JS_PROP_CONFIGURABLE)) {
                throw std::runtime_error("cannot replace a non-configurable logging method");
            }
            continue;
        }
        const int flags =
            entry.flags | JS_PROP_THROW | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE;
        Check(
            JS_DefineProperty(
                context_,
                replacement.Get(),
                entries[i].atom,
                value.Get(),
                getter.Get(),
                setter.Get(),
                flags |
                    ((entry.flags & JS_PROP_GETSET) ? JS_PROP_HAS_GET | JS_PROP_HAS_SET
                                                    : JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE)),
            name);
    }

    /**
     * @brief Share one observer across all methods of this console object.
     */
    const auto notify = std::make_shared<MethodObserver>(std::move(observer));
    for (auto method : methods) {
        auto original = Property(receiver.Get(), method);
        auto callable =
            JS_IsFunction(context_, original.Get()) ? RetainHandle(original.Get()) : nullptr;
        Define(
            replacement.Get(),
            method,
            MakeFunction(
                method,
                [notify, retained, callable, label = std::string(method)](
                    Runtime& runtime, JSValueConst, int count, const JSValue* values) {
                    if (callable) {
                        auto original = runtime.Open(callable);
                        auto receiver = runtime.Open(retained);
                        static_cast<void>(runtime.Check(
                            JS_Call(
                                runtime.context_,
                                original.Get(),
                                receiver.Get(),
                                count,
                                const_cast<JSValue*>(values)),
                            label));
                    }
                    std::string text;
                    for (int i = 0; i < count; ++i) {
                        if (i != 0) {
                            text += ' ';
                        }
                        std::size_t length    = 0;
                        const auto  converted = JS_IsSymbol(values[i])
                                                    ? JsValue(
                                                         runtime.context_,
                                                         JS_Call(
                                                             runtime.context_,
                                                             runtime.stringify_symbol_,
                                                             JS_UNDEFINED,
                                                             1,
                                                             const_cast<JSValue*>(values + i)))
                                                    : JsValue(runtime.context_, JS_UNDEFINED);
                        const auto  value = JS_IsSymbol(values[i]) ? converted.Get() : values[i];
                        const auto* string =
                            JS_IsException(value)
                                ? nullptr
                                : JS_ToCStringLen(runtime.context_, &length, value);
                        if (string) {
                            const auto release = [&](const char* data) {
                                JS_FreeCString(runtime.context_, data);
                            };
                            const std::unique_ptr<const char, decltype(release)> borrowed(
                                string, release);
                            text.append(string, length);
                        } else {
                            JsValue error(runtime.context_, JS_GetException(runtime.context_));
                            text += "<unprintable>";
                        }
                    }
                    (*notify)(label, text);
                    return JsValue(runtime.context_, JS_UNDEFINED);
                }),
            JS_PROP_C_W_E);
    }
    Check(
        JS_DefinePropertyValue(
            context_,
            global.Get(),
            key.Get(),
            replacement.Release(),
            visibility | JS_PROP_THROW),
        name);
}

}  // namespace XOS::Interpreter::Detail
