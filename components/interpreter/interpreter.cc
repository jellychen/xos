/**
 * @file interpreter.cc
 * @brief Implements the public API for a persistent JavaScript environment.
 */

#include "interpreter.h"

#include "runtime.h"

#include <algorithm>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace XOS::Interpreter {

/**
 * @brief Start one runtime and its global context.
 */
Interpreter::Interpreter() : runtime_(std::make_shared<Detail::Runtime>()) {
}

/**
 * @brief Adopt the new context and its shared heap.
 * @param runtime Runtime for the new global environment.
 */
Interpreter::Interpreter(std::shared_ptr<Detail::Runtime> runtime) : runtime_(std::move(runtime)) {
}

/**
 * @brief Create an independent context without allocating a second engine heap.
 * @return Interpreter sharing this runtime.
 */
Interpreter Interpreter::CreateContext() const {
    return Interpreter(runtime_->CreateContext());
}

/**
 * @brief Dispose the runtime and release the bindings it owns.
 */
Interpreter::~Interpreter() = default;

/**
 * @brief Acquire shared access to the original buffer storage.
 * @param name Global ArrayBuffer property.
 * @return Shared native access independent of the JS handle lifetime.
 * @throws std::runtime_error If the value cannot be pinned safely.
 */
ArrayBuffer Interpreter::GetBuffer(std::string_view name) {
    return runtime_->ReadBuffer(nullptr, name);
}

/**
 * @brief Request garbage collection in this interpreter.
 */
void Interpreter::CollectGarbage() {
    runtime_->CollectGarbage();
}

/**
 * @brief Read current heap and binding statistics.
 * @return Snapshot of engine accounting for this interpreter.
 */
MemoryStats Interpreter::GetMemoryStats() const {
    return runtime_->GetMemoryStats();
}

/**
 * @brief Set the observer for JavaScript exceptions escaping this context.
 * @param handler Callback moved into the context, or empty to stop observing.
 * @return This interpreter for chaining.
 */
Interpreter& Interpreter::SetExceptionHandler(ExceptionHandler handler) {
    runtime_->SetExceptionHandler(std::move(handler));
    return *this;
}

/**
 * @brief Run JavaScript within this instance.
 * @param script Borrowed UTF-8 source.
 * @param sourceName Borrowed name displayed in script errors.
 * @return Owned script result.
 */
Value Interpreter::Evaluate(std::string_view script, std::string_view sourceName) {
    return EvaluateValue(script, sourceName, true, nullptr);
}

/**
 * @brief Read a regular file through EOF and keep its native path for script diagnostics.
 * @param path File to open using the operating system's native path type.
 * @return Owned source bytes and source name encoded as UTF-8.
 * @throws std::filesystem::filesystem_error If the path or the complete file cannot be read.
 */
std::pair<std::string, std::string> Interpreter::ReadScriptFile(const std::filesystem::path& path) {
    namespace fs = std::filesystem;
    if (path.empty() || path.native().find(fs::path::value_type{}) != fs::path::string_type::npos) {
        throw fs::filesystem_error(
            "invalid script path", path, std::make_error_code(std::errc::invalid_argument));
    }

    /**
     * @brief Filesystem status and expected byte count before opening the file.
     */
    const auto status = fs::status(path);
    if (!fs::exists(status)) {
        throw fs::filesystem_error(
            "script file does not exist",
            path,
            std::make_error_code(std::errc::no_such_file_or_directory));
    }
    if (!fs::is_regular_file(status)) {
        throw fs::filesystem_error(
            "script path is not a regular file",
            path,
            std::make_error_code(std::errc::invalid_argument));
    }
    const auto size = fs::file_size(path);
    if (size > static_cast<std::uintmax_t>(std::numeric_limits<int>::max())) {
        throw fs::filesystem_error(
            "script file is too large", path, std::make_error_code(std::errc::file_too_large));
    }

    /**
     * @brief Binary stream and destination that preserves source bytes and line endings.
     */
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw fs::filesystem_error(
            "cannot open script file", path, std::make_error_code(std::errc::io_error));
    }
    std::string source(static_cast<std::size_t>(size), '\0');
    input.read(source.data(), static_cast<std::streamsize>(source.size()));
    if (!input || input.peek() != std::char_traits<char>::eof() || input.bad()) {
        throw fs::filesystem_error(
            "cannot read complete script file", path, std::make_error_code(std::errc::io_error));
    }

    /**
     * @brief UTF-8 path for the engine even on systems that use wide native paths.
     */
    const auto name = path.u8string();
    return {
        std::move(source), std::string(reinterpret_cast<const char*>(name.data()), name.size())};
}

/**
 * @brief Run JavaScript with optional conversion of the result.
 * @param script Borrowed UTF-8 source.
 * @param sourceName Borrowed name displayed in script errors.
 * @param copyResult Whether to translate the completion value.
 * @param fields Optional selection of top-level result properties.
 * @return Owned script result or null if discarded.
 */
Value Interpreter::EvaluateValue(
    std::string_view       script,
    std::string_view       sourceName,
    bool                   copyResult,
    Detail::FieldSelection fields) {
    return runtime_->Evaluate(script, sourceName, copyResult, fields);
}

/**
 * @brief Read a global property as data.
 * @param name Global property name.
 * @param fields Optional selection of top-level result properties.
 * @return Owned transfer value.
 */
Value Interpreter::ReadGlobal(std::string_view name, Detail::FieldSelection fields) {
    return runtime_->ReadProperty(name, nullptr, fields);
}

/**
 * @brief Read a global property's original C++ instance.
 * @param name Global property name.
 * @param nativeType Exact registered type expected by the caller.
 * @return Shared native ownership, empty for null or undefined.
 */
std::shared_ptr<void> Interpreter::ReadGlobalNative(std::string_view name, const void* nativeType) {
    return runtime_->ReadNative(nullptr, name, nativeType);
}

/**
 * @brief Run source and read the native ownership represented by its result.
 * @param script Borrowed JavaScript source.
 * @param sourceName Borrowed name used in diagnostics.
 * @param nativeType Exact registered type expected by the caller.
 * @return Shared native ownership, empty for null or undefined.
 */
std::shared_ptr<void> Interpreter::EvaluateNative(
    std::string_view script,
    std::string_view sourceName,
    const void*      nativeType) {
    return runtime_->EvaluateNative(script, sourceName, nativeType);
}

/**
 * @brief Call a global JS function and read the original C++ instance from its result.
 * @param name Global property name.
 * @param arguments Prepared native arguments.
 * @param nativeType Exact registered type expected by the caller.
 * @return Shared native ownership, empty for null or undefined.
 */
std::shared_ptr<void> Interpreter::InvokeNative(
    std::string_view                     name,
    std::span<const Detail::NativeValue> arguments,
    const void*                          nativeType) {
    return runtime_->CallNative(nullptr, name, arguments, nativeType);
}

/**
 * @brief Invoke a global function with optional result conversion.
 * @param name Global property name.
 * @param arguments Prepared native arguments.
 * @param copyResult Whether to translate the completion value.
 * @param fields Optional selection of top-level result properties.
 * @return Owned result or null if discarded.
 */
Value Interpreter::InvokeValue(
    std::string_view                     name,
    std::span<const Detail::NativeValue> arguments,
    bool                                 copyResult,
    Detail::FieldSelection               fields) {
    return runtime_->CallValue(nullptr, name, arguments, copyResult, fields);
}

/**
 * @brief Invoke a function and acquire its buffer without a temporary persistent handle.
 * @param name Global function name.
 * @param arguments Prepared arguments for the synchronous call.
 * @return Original fixed ArrayBuffer storage.
 */
ArrayBuffer Interpreter::InvokeBuffer(
    std::string_view                     name,
    std::span<const Detail::NativeValue> arguments) {
    return runtime_->CallBuffer(nullptr, name, arguments);
}

/**
 * @brief Invoke a global function or constructor and retain the resulting object.
 * @param name Global property name.
 * @param arguments Prepared native arguments.
 * @param construct Whether to invoke the target as a constructor.
 * @return Persistent handle to the completion object.
 */
Object Interpreter::InvokeObject(
    std::string_view                     name,
    std::span<const Detail::NativeValue> arguments,
    bool                                 construct) {
    return runtime_->CallObject(nullptr, name, arguments, construct);
}

/**
 * @brief Resolve a global property to a retained JavaScript object handle.
 * @param name Global property name.
 * @return Handle to the object currently stored at the property.
 */
Object Interpreter::GetGlobalObject(std::string_view name) {
    return runtime_->ResolveObject(name);
}

/**
 * @brief Pin the result of a script without retaining the JavaScript wrapper.
 * @param script Borrowed JavaScript source.
 * @param sourceName Name for script diagnostics.
 * @return Original fixed ArrayBuffer storage.
 */
ArrayBuffer Interpreter::EvaluateBuffer(std::string_view script, std::string_view sourceName) {
    return runtime_->EvaluateBuffer(script, sourceName);
}

/**
 * @brief Run a script and retain the resulting JavaScript object.
 * @param script Borrowed JavaScript source.
 * @param sourceName Borrowed origin used in diagnostics.
 * @return Handle to the result object.
 */
Object Interpreter::EvaluateObject(std::string_view script, std::string_view sourceName) {
    return runtime_->EvaluateObject(script, sourceName);
}

/**
 * @brief Assemble a writable object without assigning it a global name.
 * @param fields Initial data, retained objects and native callbacks.
 * @return Handle to the assembled object.
 */
Object Interpreter::NewObject(std::initializer_list<Binding> fields) {
    return runtime_->CreateObject(fields);
}

/**
 * @brief Create and retain a JS wrapper for an existing C++ instance.
 * @param object Instance ownership and type used for class lookup.
 * @return Retained wrapper in this interpreter.
 */
Object Interpreter::WrapInstance(Detail::NativeObject&& object) {
    return runtime_->RetainNativeObject(std::move(object));
}

/**
 * @brief Validate a host allocation and transfer one owner to its ArrayBuffer.
 * @param data Storage pinned until JavaScript releases its backing store.
 * @param size Length of the fixed allocation in bytes.
 * @return A reusable handle to the new buffer.
 * @throws std::invalid_argument If a nonempty buffer lacks a valid owner.
 * @throws std::runtime_error If the selected engine cannot share external memory.
 */
Object Interpreter::ShareStorage(std::shared_ptr<void> data, std::size_t size) {
    if (!SupportsSharedBuffer()) {
        throw std::runtime_error("shared ArrayBuffer storage is unsupported by this build");
    }
    if (size && (!data || data.use_count() == 0)) {
        throw std::invalid_argument("nonempty ArrayBuffer requires shared storage");
    }
    if (!size) {
        return ToObject(Value::Buffer(std::span<const std::byte>{}));
    }
    return runtime_->ShareBuffer(std::move(data), size);
}

/**
 * @brief Open a binary argument without an intermediate Value snapshot.
 * @param value Borrowed byte range or pinned backing store.
 * @return Retained JS ArrayBuffer.
 */
Object Interpreter::CreateBuffer(const Detail::NativeValue& value) {
    return runtime_->CreateBuffer(value);
}

/**
 * @brief Create and retain a JavaScript object from a snapshot of the native data.
 * @param data Transfer value borrowed during conversion.
 * @return Handle to the independent JavaScript object.
 */
Object Interpreter::ToObject(const Value& data) {
    return runtime_->CreateObject(data);
}

/**
 * @brief Publish a new object with its data and functions.
 * @param name Nonempty unused global name.
 * @param fields Borrowed field descriptors.
 * @return This interpreter for chaining.
 */
Interpreter& Interpreter::Bind(std::string_view name, std::initializer_list<Binding> fields) {
    runtime_->PublishBindings(name, fields);
    return *this;
}

/**
 * @brief Assign prepared data or a retained object to a global property.
 * @param name Global property name.
 * @param value Prepared data or a persistent object from this interpreter.
 * @return This interpreter for chaining.
 */
Interpreter& Interpreter::SetValue(std::string_view name, const Detail::NativeValue& value) {
    runtime_->AssignValue(name, value);
    return *this;
}

/**
 * @brief Publish data or a persistent JavaScript object on globalThis.
 * @param name Nonempty unused global name.
 * @param value Data or a persistent object handle used during publication.
 * @return This interpreter for chaining.
 */
Interpreter& Interpreter::BindValue(std::string_view name, const Detail::NativeValue& value) {
    runtime_->PublishValue(name, value);
    return *this;
}

/**
 * @brief Install a fixed global property containing native data.
 * @param name Nonempty unused global property name.
 * @param value Data to copy into JavaScript.
 */
void Interpreter::ExposeConstant(std::string_view name, const Value& value) {
    runtime_->PublishValue(name, value);
}

/**
 * @brief Build and publish a JavaScript data object from fields.
 * @param name Nonempty unused global property name.
 * @param fields Fields borrowed during construction.
 */
void Interpreter::ExposeObject(std::string_view name, std::initializer_list<Val::Member> fields) {
    ExposeObject(name, Value::Object(fields));
}

/**
 * @brief Publish an existing transfer object as JavaScript data.
 * @param name Nonempty unused global property name.
 * @param object Data object borrowed during conversion.
 */
void Interpreter::ExposeObject(std::string_view name, const Value& object) {
    if (object.GetType() != Val::Type::OBJECT) {
        throw std::invalid_argument("ExposeObject requires an object value");
    }
    runtime_->PublishValue(name, object);
}

/**
 * @brief Forward a typed binding's erased callable to the selected engine.
 * @param name Nonempty unused global property name.
 * @param function Callback moved into the runtime.
 */
void Interpreter::ExposeFunctionImpl(std::string_view name, Detail::NativeFunction&& function) {
    runtime_->PublishFunction(name, std::move(function));
}

/**
 * @brief Publish methods bound to an existing native object.
 * @param name Nonempty unused global property name.
 * @param object Shared instance.
 * @param methods Method descriptors borrowed during registration.
 */
void Interpreter::ExposeObjectImpl(
    std::string_view                      name,
    const std::shared_ptr<void>&          object,
    std::span<const Detail::NativeMethod> methods) {
    runtime_->PublishObject(name, object, methods);
}

/**
 * @brief Publish a constructor and its prototype methods.
 * @param name Nonempty unused global property name.
 * @param nativeType Identity of the C++ type produced by this class.
 * @param constructor Native factory borrowed during registration.
 * @param methods Method descriptors borrowed during registration.
 * @param destination Optional namespace in this context, null for global publication.
 */
void Interpreter::ExposeClassImpl(
    std::string_view                      name,
    const void*                           nativeType,
    const Detail::NativeConstructor&      constructor,
    std::span<const Detail::NativeMethod> methods,
    const Object* destination) {
    if (destination && destination->GetRuntime() != runtime_) {
        throw std::invalid_argument("Class destination belongs to another interpreter");
    }
    runtime_->PublishClass(name, nativeType, constructor, methods,
                           destination ? destination->handle_.get() : nullptr);
}

/**
 * @brief Inspect the global object's own properties without fetching the value.
 * @param name Borrowed property name.
 * @return True when this context owns the named property.
 * @throws std::runtime_error If the engine cannot inspect the global.
 */
bool Interpreter::HasOwnGlobal(std::string_view name) const {
    return runtime_->HasOwnGlobal(name);
}

/**
 * @brief Install a logging adapter after validating the entire registration.
 * @param name Global logging object to publish.
 * @param methods Method names borrowed until registration finishes.
 * @param sink Callback transferred to the adapters.
 * @return This interpreter for chaining.
 * @throws std::invalid_argument If the registration is empty or contains duplicate names.
 * @throws std::runtime_error If the logging object cannot be published.
 */
Interpreter& Interpreter::BindLogMethods(
    std::string_view                        name,
    std::initializer_list<std::string_view> methods,
    LogSink                                 sink) {
    if (name.empty() || methods.size() == 0 || !sink) {
        throw std::invalid_argument("logging requires a global name, methods and a sink");
    }

    /*
     * Check the short list before touching the global or allocating engine handles.
     */
    for (auto method = methods.begin(); method != methods.end(); ++method) {
        if (method->empty() || std::find(methods.begin(), method, *method) != method) {
            throw std::invalid_argument("logging method names must be nonempty and unique");
        }
    }
    runtime_->ObserveGlobalMethods(name, methods, std::move(sink));
    return *this;
}

}  // namespace XOS::Interpreter
