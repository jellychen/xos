/**
 * @file quickjs-session.cc
 * @brief Implements statement debugging and scoped evaluation for Chrome DevTools.
 */

#include "quickjs-session.h"
#include "websocket.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Interpreter::Inspector {

namespace {

using Detail::JsValue;

/**
 * @brief Bound JavaScript executed by the debugger, including proxy and serialization hooks.
 * @details The session owns the interrupt handler only while servicing a command.
 */
class EvaluationScope final {
    using Clock = std::chrono::steady_clock;

public:

    /**
     * @brief Limit a command to one second or the remaining pause time.
     * @param context Debuggee on the current interpreter thread.
     * @param deadline Absolute pause deadline when stopped at a statement.
     */
    explicit EvaluationScope(
        JSContext*        context,
        Clock::time_point deadline = Clock::time_point::max())
        : engine_(JS_GetRuntime(context)),
          deadline_(std::min(deadline, Clock::now() + std::chrono::seconds(1))) {
        JS_SetInterruptHandler(
            engine_,
            [](JSRuntime*, void* data) -> int {
                return Clock::now() >= static_cast<EvaluationScope*>(data)->deadline_;
            },
            this);
    }

    /**
     * @brief Resume application code without a debugger time limit.
     */
    ~EvaluationScope() {
        JS_SetInterruptHandler(engine_, nullptr, nullptr);
    }

private:

    /**
     * @brief Borrowed runtime and deadline for this command.
     */
    JSRuntime*        engine_;
    Clock::time_point deadline_;
};

/**
 * @brief Escape protocol text without invoking user-defined JavaScript conversion hooks.
 * @param text Borrowed UTF-8 text.
 * @return A quoted JSON string.
 */
std::string Quote(std::string_view text) {
    /**
     * @brief Hexadecimal characters for escaped control bytes.
     */
    constexpr char kDigits[] = "0123456789abcdef";
    std::string    result;
    result.reserve(text.size() + 2);
    result += '"';
    for (const unsigned char c : text) {
        if (c == '"' || c == '\\') {
            result += '\\';
        } else if (c < 32) {
            result += "\\u00";
            result += kDigits[c >> 4];
            result += kDigits[c & 15];
            continue;
        }
        result += static_cast<char>(c);
    }
    result += '"';
    return result;
}

/**
 * @brief Read a string parameter, treating omitted fields as empty.
 * @param object Decoded request.
 * @param key Property name.
 * @return Text borrowed from the request or an empty view.
 */
std::string_view Text(const Value& object, std::string_view key) {
    const auto* field = object.Find(key);
    return field ? field->GetString().value_or("") : std::string_view{};
}

/**
 * @brief Read a scalar parameter with its protocol default.
 * @param object Decoded parameters.
 * @param key Property name.
 * @param fallback Default for absent fields.
 * @return Converted scalar or the fallback.
 */
template <class T>
T Number(const Value& object, std::string_view key, T fallback = {}) {
    const auto* field = object.Find(key);
    return field ? field->As<T>().value_or(fallback) : fallback;
}

/**
 * @brief Read one string-encoded index without accepting trailing characters.
 * @param text Decimal identifier.
 * @return Validated index.
 * @throws std::invalid_argument For invalid text.
 */
std::uint32_t Index(std::string_view text) {
    std::uint32_t value = 0;
    if (text.empty()) {
        throw std::invalid_argument("missing index");
    }

    /**
     * @brief Require complete consumption so a stale or malformed ID cannot resolve by prefix.
     */
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) {
        throw std::invalid_argument("invalid index");
    }
    return value;
}

/**
 * @brief Append one serialized element to an array under construction.
 * @param array Partially encoded JSON array.
 * @param item Serialized element to append.
 */
void Append(std::string& array, const std::string& item) {
    if (array.size() > 1) {
        array += ',';
    }
    array += item;
}

/**
 * @brief Encode the exact bytecode position in DevTools coordinates.
 * @param id Script ID.
 * @param line Zero-based source line.
 * @param column Zero-based column.
 * @return Serialized source location.
 */
std::string Location(std::uint32_t id, int line, int column) {
    return R"({"scriptId":")" + std::to_string(id) + R"(","lineNumber":)" + std::to_string(line) +
           R"(,"columnNumber":)" + std::to_string(column) + '}';
}

/**
 * @brief Read a primitive value without losing embedded zero bytes.
 * @param context Current realm.
 * @param value Borrowed primitive.
 * @return Owned UTF-8 bytes.
 * @throws std::runtime_error If conversion fails.
 */
std::string String(JSContext* context, JSValueConst value) {
    std::size_t length = 0;
    const auto* bytes  = JS_ToCStringLen(context, &length, value);
    if (!bytes) {
        throw std::runtime_error("could not read debugger value");
    }
    const auto free = [context](const char* data) { JS_FreeCString(context, data); };
    const std::unique_ptr<const char, decltype(free)> retained(bytes, free);
    return {bytes, length};
}

/**
 * @brief Suppress nested pauses and polling during debugger commands.
 */
struct CommandScope final {
    /**
     * @brief Suppress reentrant servicing of a command.
     * @param hooks Session hooks valid for this dispatch.
     */
    explicit CommandScope(PetDebugHooks& hooks) : hooks_(hooks) {
        hooks_.busy_ = true;
    }

    /**
     * @brief Restore statement callbacks even when a command throws.
     */
    ~CommandScope() {
        hooks_.busy_ = false;
    }

    /**
     * @brief Borrowed hooks protected from reentrant dispatch.
     */
    PetDebugHooks& hooks_;
};

}  // namespace

/**
 * @brief Install callbacks only for the context that owns the server.
 * @param runtime Context retained until detach.
 * @param transport Borrowed server transport.
 * @param options Startup and pause settings copied by the session.
 * @throws std::invalid_argument For invalid timeouts.
 * @throws std::runtime_error If a session is active or the heap is executing.
 */
Session::Session(
    const std::shared_ptr<Detail::Runtime>& runtime,
    WebSocket&                              transport,
    const ServerOptions&                    options)
    : runtime_(runtime), context_(runtime->context_), transport_(transport), options_(options) {
    if (options.pause_timeout_.count() <= 0 || options.break_on_start_timeout_.count() < 0) {
        throw std::invalid_argument("invalid Inspector timeouts");
    }
    hooks_.owner_            = this;
    hooks_.before_execution_ = [](void* owner) noexcept {
        auto& session = *static_cast<Session*>(owner);
        try {
            session.BeforeExecution();
        } catch (...) {
            session.ClearException();
        }
    };
    hooks_.parsed_ = [](void*         owner,
                        std::uint32_t id,
                        const char*   name,
                        const char*   source,
                        std::size_t   length,
                        JSValueConst  function) noexcept {
        auto& session = *static_cast<Session*>(owner);
        try {
            session.Parsed(id, name, {source, length}, function);
        } catch (...) {
            session.ClearException();
        }
    };
    hooks_.statement_ =
        [](void* owner, std::uint32_t id, int line, int column, bool forced) noexcept {
            auto& session = *static_cast<Session*>(owner);
            try {
                session.Statement(id, {line, column}, forced);
            } catch (...) {
                session.paused_     = false;
                session.step_depth_ = -1;
                session.ClearException();
            }
        };
    if (!PetSetDebugger(context_, &hooks_)) {
        throw std::runtime_error("an Inspector is already attached or the runtime is executing");
    }
}

/**
 * @brief Stop callbacks before any captured handles are destroyed.
 */
Session::~Session() {
    PetSetDebugger(context_, nullptr);
}

/**
 * @brief Discard only exceptions produced by a debugger operation.
 */
void Session::ClearException() noexcept {
    if (JS_HasException(context_)) {
        JS_ResetUncatchableError(context_);
        JsValue error(context_, JS_GetException(context_));
    }
}

/**
 * @brief Consume the optional startup gate once, before running application code.
 */
void Session::BeforeExecution() {
    /**
     * @brief Consume the one-shot startup timeout before entering the nested command loop.
     */
    const auto timeout =
        std::exchange(options_.break_on_start_timeout_, std::chrono::milliseconds{});
    if (timeout.count() > 0) {
        if (WaitForDebugger(timeout)) {
            step_depth_ = std::numeric_limits<int>::max();
        }
    } else {
        Poll();
    }
}

/**
 * @brief Reset all client-owned state on a reconnect and dispatch a bounded batch.
 */
void Session::Poll() {
    if (hooks_.busy_ || paused_) {
        return;
    }

    /**
     * @brief Reconcile the active connection without recursively polling during evaluation.
     */
    CommandScope scope(hooks_);
    const auto   current = transport_.GetClient();
    if (client_ != current) {
        client_ = current;
        objects_.clear();
        breakpoints_.clear();
        ready_              = false;
        enabled_            = false;
        skip_pauses_        = false;
        breakpoints_active_ = true;
        step_depth_         = -1;
    }

    /**
     * @brief Maximum messages processed before yielding to application work.
     */
    constexpr int kMaxBatch = 64;
    for (int i = 0; client_ && i < kMaxBatch; ++i) {
        auto message = transport_.TakeMessage(client_);
        if (!message) {
            break;
        }
        Dispatch(*message);
    }
}

/**
 * @brief Wait for a complete client handshake, using one deadline across reconnects.
 * @param timeout Maximum wait in milliseconds.
 * @return True after the client releases the startup gate.
 */
bool Session::WaitForDebugger(std::chrono::milliseconds timeout) {
    /**
     * @brief Use one monotonic deadline across wakeups and client changes.
     */
    const auto deadline = Clock::now() + timeout;
    Poll();
    while (!ready_ && Clock::now() < deadline) {
        transport_.Wait(client_, deadline);
        Poll();
    }
    return ready_;
}

/**
 * @brief Schedule an unconditional pause at the next statement.
 * @throws std::runtime_error If the debugger is disabled.
 */
void Session::BreakOnNextStatement() {
    Poll();
    if (!enabled_) {
        throw std::runtime_error("Chrome DevTools has not attached");
    }
    step_depth_ = std::numeric_limits<int>::max();
}

/**
 * @brief Send a CDP event through the existing asynchronous writer.
 * @param method Event name.
 * @param params Serialized parameter object.
 */
void Session::Notify(std::string_view method, const std::string& params) {
    transport_.Send(client_, R"({"method":)" + Quote(method) + R"(,"params":)" + params + '}');
}

/**
 * @brief Save only a bounded set of recent sources, including nested function locations.
 * @param id Script ID.
 * @param url Diagnostic file name.
 * @param source UTF-8 text borrowed for copying.
 * @param function Compiled body borrowed for statement enumeration.
 */
void Session::Parsed(
    std::uint32_t    id,
    std::string_view url,
    std::string_view source,
    JSValueConst     function) {
    /**
     * @brief Maximum retained bytes for names, text and statement locations.
     */
    constexpr std::size_t kSourceLimit = 8 * 1024 * 1024;
    if (source.size() + url.size() > kSourceLimit) {
        return;
    }

    /**
     * @brief Retained source and its executable positions, including nested functions.
     */
    Script script{id, std::string(url), std::string(source), {}};
    PetVisitLocations(
        function,
        [](void* data, int line, int column) noexcept {
            auto& points = static_cast<Script*>(data)->locations_;
            try {
                if (points.size() < 250000) {
                    points.push_back({line, column});
                }
            } catch (...) {
                // A missing location must never prevent the user's script from running.
            }
        },
        &script);

    /**
     * @brief Deduplicate positions before resolving a breakpoint by binary search.
     */
    auto& points = script.locations_;
    std::ranges::sort(points);
    points.erase(std::unique(points.begin(), points.end()), points.end());

    /**
     * @brief Count reserved position storage as well as the two source strings.
     */
    const auto size = [](const Script& entry) {
        return entry.source_.size() + entry.url_.size() +
               entry.locations_.capacity() * sizeof(Position);
    };
    if (size(script) > kSourceLimit) {
        return;
    }
    while (!scripts_.empty() &&
           (scripts_.size() >= 256 || source_bytes_ + size(script) > kSourceLimit)) {
        for (auto& breakpoint : breakpoints_) {
            breakpoint.resolved_.erase(scripts_.front().id_);
        }
        source_bytes_ -= size(scripts_.front());
        scripts_.pop_front();
    }
    scripts_.push_back(std::move(script));
    source_bytes_ += size(scripts_.back());
    if (enabled_) {
        Announce(scripts_.back());
    }
}

/**
 * @brief Publish source metadata and bind any matching pending URL breakpoints.
 * @param script Retained source and executable locations.
 */
void Session::Announce(const Script& script) {
    /**
     * @brief Compute the script end in UTF-16 units, as required by DevTools.
     */
    int line   = 0;
    int column = 0;
    for (unsigned char c : script.source_) {
        if (c == '\n') {
            ++line;
            column = 0;
        } else if ((c & 0xc0) != 0x80) {
            column += c >= 0xf0 ? 2 : 1;
        }
    }
    const auto id = std::to_string(script.id_);
    Notify(
        "Debugger.scriptParsed",
        R"({"scriptId":")" + id + R"(","url":)" + Quote(script.url_) +
            R"(,"startLine":0,"startColumn":0,"endLine":)" + std::to_string(line) +
            R"(,"endColumn":)" + std::to_string(column) + R"(,"executionContextId":1,"hash":")" +
            std::to_string(std::hash<std::string>{}(script.source_)) + R"(","isModule":false})");
    for (auto& bp : breakpoints_) {
        const auto location = Resolve(bp, script);
        if (!location.empty()) {
            Notify(
                "Debugger.breakpointResolved",
                R"({"breakpointId":)" + Quote(bp.id_) + R"(,"location":)" + location + '}');
        }
    }
}

/**
 * @brief Look up a retained script from this session's history.
 * @param id Script identifier.
 * @return Record borrowed until eviction.
 * @throws std::invalid_argument If the source is unavailable.
 */
const Session::Script& Session::FindScript(std::uint32_t id) const {
    const auto it = std::ranges::find(scripts_, id, &Script::id_);
    if (it == scripts_.end()) {
        throw std::invalid_argument("script source unavailable");
    }
    return *it;
}

/**
 * @brief Resolve a breakpoint to the first executable statement at or after its request.
 * @param bp Breakpoint updated on a match.
 * @param script Candidate script.
 * @return Resolved location or an empty string.
 */
std::string Session::Resolve(Breakpoint& bp, const Script& script) {
    if (bp.script_ ? bp.script_ != script.id_ : bp.url_ != script.url_) {
        return {};
    }

    /**
     * @brief Advance a requested position to the nearest following executable statement.
     */
    const auto it = std::ranges::lower_bound(script.locations_, bp.requested_);
    if (it == script.locations_.end()) {
        return {};
    }
    bp.resolved_[script.id_] = *it;
    return Location(script.id_, it->line_, it->column_);
}

/**
 * @brief Create a breakpoint on an existing script or a pending URL.
 * @param params Location and optional condition.
 * @param byUrl Whether to match future scripts by URL.
 * @return Breakpoint ID and resolved locations.
 * @throws std::invalid_argument For an invalid request.
 */
std::string Session::SetBreakpoint(const Value& params, bool byUrl) {
    /**
     * @brief An exact breakpoint carries a nested location, while URL fields are top-level.
     */
    const Value* where = byUrl ? &params : params.Find("location");
    if (!where || (byUrl && !params.Find("url")) || breakpoints_.size() >= 1024) {
        throw std::invalid_argument("a script location or exact URL is required");
    }

    /**
     * @brief Stage the breakpoint until at least one valid location or a future URL is known.
     */
    Breakpoint bp{
        std::to_string(++sequence_),
        std::string(Text(params, "url")),
        byUrl ? 0 : Index(Text(*where, "scriptId")),
        {Number<int>(*where, "lineNumber"), Number<int>(*where, "columnNumber")},
        std::string(Text(params, "condition")),
        {}
    };
    std::string result = R"({"breakpointId":)" + Quote(bp.id_);
    if (byUrl) {
        std::string locations = "[";
        for (const auto& script : scripts_) {
            auto location = Resolve(bp, script);
            if (!location.empty()) {
                Append(locations, location);
            }
        }
        result += R"(,"locations":)" + locations + "]}";
    } else {
        const auto location = Resolve(bp, FindScript(bp.script_));
        if (location.empty()) {
            throw std::invalid_argument("no executable statement at this location");
        }
        result += R"(,"actualLocation":)" + location + '}';
    }
    breakpoints_.push_back(std::move(bp));
    return result;
}

/**
 * @brief Describe primitives by value and retain objects only while a client needs them.
 * @param value Borrowed JS value.
 * @param group Optional group copied to the remote handle.
 * @param byValue Whether to serialize instead of retaining an object.
 * @return Serialized remote object.
 */
std::string Session::Describe(JSValueConst value, std::string_view group, bool byValue) {
    if (JS_IsUndefined(value) || JS_IsUninitialized(value)) {
        return R"({"type":"undefined"})";
    }
    if (JS_IsNull(value)) {
        return R"({"type":"object","subtype":"null","value":null})";
    }
    if (JS_IsString(value)) {
        return R"({"type":"string","value":)" + Quote(String(context_, value)) + '}';
    }
    if (JS_IsBool(value)) {
        return JS_ToBool(context_, value) ? R"({"type":"boolean","value":true})"
                                          : R"({"type":"boolean","value":false})";
    }
    if (JS_IsNumber(value)) {
        double number = 0;
        JS_ToFloat64(context_, &number, value);
        auto text = String(context_, value);
        if (!std::isfinite(number) || (number == 0 && std::signbit(number))) {
            return R"({"type":"number","unserializableValue":)" + Quote(number == 0 ? "-0" : text) +
                   '}';
        }
        return R"({"type":"number","value":)" + text + '}';
    }
    if (JS_IsBigInt(value)) {
        return R"({"type":"bigint","unserializableValue":)" + Quote(String(context_, value) + 'n') +
               '}';
    }
    if (JS_IsSymbol(value)) {
        return R"({"type":"symbol","description":"Symbol"})";
    }
    if (byValue) {
        /**
         * @brief Serialize only when requested. A failed conversion is reported to the client.
         */
        JsValue json(context_, JS_JSONStringify(context_, value, JS_UNDEFINED, JS_UNDEFINED));
        if (!JS_IsString(json.Get())) {
            throw std::invalid_argument("result cannot be serialized by value");
        }
        return R"({"type":"object","value":)" + String(context_, json.Get()) + '}';
    }
    const bool  function = JS_IsFunction(context_, value);
    std::string description =
        function ? R"({"type":"function","className":"Function","description":"function")"
                 : R"({"type":"object","className":"Object","description":"Object")";
    if (JS_IsArray(value)) {
        description =
            R"({"type":"object","className":"Array","subtype":"array","description":"Array")";
    }
    if (objects_.size() < 4096) {
        const auto id = std::to_string(++sequence_);
        objects_.emplace(
            id,
            Remote{JsValue(context_, JS_DupValue(context_, value)), std::string(group), paused_});
        description += R"(,"objectId":)" + Quote(id);
    }
    return description + '}';
}

/**
 * @brief Report own descriptors without invoking user-defined accessors.
 * @param params Object ID and descriptor options.
 * @return Serialized descriptors.
 * @throws std::invalid_argument For an expired handle.
 */
std::string Session::Properties(const Value& params) {
    const auto entry = objects_.find(Text(params, "objectId"));
    if (entry == objects_.end()) {
        throw std::invalid_argument("expired object");
    }
    const auto object = entry->second.value_.Get();
    if (JS_IsProxy(object)) {
        return R"({"result":[]})";
    }

    /**
     * @brief Owned key snapshot released after descriptor enumeration.
     */
    JSPropertyEnum* keys  = nullptr;
    std::uint32_t   count = 0;
    if (JS_GetOwnPropertyNames(context_, &keys, &count, object, JS_GPN_STRING_MASK) < 0) {
        throw std::runtime_error("cannot enumerate properties");
    }
    const auto release = [&](JSPropertyEnum* data) { JS_FreePropertyEnum(context_, data, count); };
    const std::unique_ptr<JSPropertyEnum, decltype(release)> retained(keys, release);
    std::string                                              result = "[";
    for (std::uint32_t i = 0; i < count && i < 4096; ++i) {
        JSPropertyDescriptor descriptor{};
        const auto           found = JS_GetOwnProperty(context_, &descriptor, object, keys[i].atom);
        if (found < 0) {
            throw std::runtime_error("cannot inspect property");
        }
        if (!found) {
            continue;
        }
        const JsValue value(context_, descriptor.value);
        const JsValue getter(context_, descriptor.getter);
        const JsValue setter(context_, descriptor.setter);
        const JsValue name(context_, JS_AtomToString(context_, keys[i].atom));
        const auto&   group = entry->second.group_;
        const auto    flag  = [&](int bit) { return (descriptor.flags & bit) ? "true" : "false"; };
        auto          property = R"({"name":)" + Quote(String(context_, name.Get())) +
                                 R"(,"isOwn":true,"configurable":)" + flag(JS_PROP_CONFIGURABLE) +
                                 R"(,"enumerable":)" + flag(JS_PROP_ENUMERABLE);
        if (descriptor.flags & JS_PROP_GETSET) {
            property += R"(,"get":)" + Describe(getter.Get(), group) + R"(,"set":)" +
                        Describe(setter.Get(), group);
        } else {
            property += R"(,"value":)" + Describe(value.Get(), group) + R"(,"writable":)" +
                        flag(JS_PROP_WRITABLE);
        }
        Append(result, property + '}');
    }
    return R"({"result":)" + result + "]}";
}

/**
 * @brief Evaluate a console expression or a watch in a currently suspended call frame.
 * @param params Expression and result options.
 * @param frame Whether to evaluate in a paused frame.
 * @return Serialized result or JavaScript exception details.
 * @throws std::invalid_argument For expired frames or unsupported options.
 */
std::string Session::Evaluate(const Value& params, bool frame) {
    /**
     * @brief Keep terminated source alive through evaluation and validate the frame prefix.
     */
    const auto expression = std::string(Text(params, "expression"));
    const auto group      = Text(params, "objectGroup");
    const auto frameId    = Text(params, "callFrameId");
    if (frame && (!paused_ || !frameId.starts_with(frame_prefix_))) {
        throw std::invalid_argument("expired call frame");
    }
    if (Number<bool>(params, "throwOnSideEffect")) {
        throw std::invalid_argument("side-effect checks are unavailable");
    }
    const JsValue result(
        context_,
        frame ? PetFrameEval(
                    context_,
                    Index(frameId.substr(frame_prefix_.size())),
                    expression.c_str(),
                    expression.size())
              : JS_Eval(
                    context_,
                    expression.c_str(),
                    expression.size(),
                    "<inspector>",
                    JS_EVAL_TYPE_GLOBAL));
    if (JS_IsException(result.Get())) {
        JS_ResetUncatchableError(context_);
        JsValue    error(context_, JS_GetException(context_));
        const auto message = JS_IsError(error.Get()) || !JS_IsObject(error.Get())
                                 ? String(context_, error.Get())
                                 : "JavaScript exception";
        return R"({"result":)" + Describe(error.Get(), group) +
               R"(,"exceptionDetails":{"exceptionId":1,"lineNumber":0,"columnNumber":0,"text":)" +
               Quote(message) + "}}";
    }
    return R"({"result":)" + Describe(result.Get(), group, Number<bool>(params, "returnByValue")) +
           '}';
}

/**
 * @brief Snapshot frame locations and visible locals for the Sources panel.
 * @return Call frames whose handles remain valid until resume.
 */
std::string Session::Frames() {
    frame_prefix_      = std::to_string(++sequence_) + '.';
    std::string result = "[";
    JsValue     global(context_, JS_GetGlobalObject(context_));
    const auto  globals = Describe(global.Get());

    /**
     * @brief Borrow frame data only until the debugger resumes execution.
     */
    PetDebugFrame frame{};
    for (int index = 0; index < 128 && PetGetFrame(context_, index, &frame); ++index) {
        const auto script = std::ranges::find(scripts_, frame.script_, &Script::id_);
        const auto url =
            script == scripts_.end() ? std::string_view{} : std::string_view(script->url_);
        std::string name;
        if (frame.name_) {
            JsValue atom(context_, JS_AtomToString(context_, frame.name_));
            name = String(context_, atom.Get());
        }
        JsValue locals(context_, PetFrameLocals(context_, index));
        if (JS_IsException(locals.Get())) {
            throw std::runtime_error("cannot read call frame");
        }
        Append(
            result,
            R"({"callFrameId":)" + Quote(frame_prefix_ + std::to_string(index)) +
                R"(,"functionName":)" + Quote(name) + R"(,"url":)" + Quote(url) +
                R"(,"location":)" + Location(frame.script_, frame.line_, frame.column_) +
                R"(,"scopeChain":[{"type":"local","object":)" + Describe(locals.Get()) +
                R"(},{"type":"global","object":)" + globals + R"(}],"this":)" +
                Describe(frame.receiver_) + '}');
    }
    return result + ']';
}

/**
 * @brief Test step depth and breakpoints only at actual statement boundaries.
 * @param id Executing script ID.
 * @param position Zero-based location.
 * @param forced Whether a debugger statement requested a pause.
 */
void Session::Statement(std::uint32_t id, Position position, bool forced) {
    if ((++tick_ & 1023) == 0) {
        Poll();
    }
    if (!enabled_ || skip_pauses_) {
        return;
    }

    /**
     * @brief A step completes when the stack unwinds to the requested depth.
     */
    const bool step = step_depth_ >= 0 && PetFrameCount(context_) <= step_depth_;
    if (!forced && !step && (!breakpoints_active_ || breakpoints_.empty())) {
        return;
    }
    CommandScope scope(hooks_);
    std::string  hits = "[";
    if (breakpoints_active_) {
        for (const auto& bp : breakpoints_) {
            const auto match = bp.resolved_.find(id);
            if (match == bp.resolved_.end() || match->second != position) {
                continue;
            }
            if (!bp.condition_.empty()) {
                EvaluationScope evaluation(context_);
                JsValue         value(
                    context_,
                    PetFrameEval(context_, 0, bp.condition_.c_str(), bp.condition_.size()));
                if (JS_IsException(value.Get())) {
                    ClearException();
                    continue;
                }
                if (!JS_ToBool(context_, value.Get())) {
                    continue;
                }
            }
            Append(hits, Quote(bp.id_));
        }
    }
    if (step || forced || hits.size() != 1) {
        Pause(hits + ']');
    }
}

/**
 * @brief Pump commands on the owning thread until resume, disconnect or timeout.
 * @param hits Borrowed JSON array of matching breakpoint IDs.
 */
void Session::Pause(const std::string& hits) {
    paused_         = true;
    step_depth_     = -1;
    pause_deadline_ = Clock::now() + options_.pause_timeout_;
    Notify(
        "Debugger.paused",
        R"({"reason":"other","hitBreakpoints":)" + hits + R"(,"callFrames":)" + Frames() + '}');
    while (paused_ && transport_.GetClient() == client_ && Clock::now() < pause_deadline_) {
        if (auto message = transport_.TakeMessage(client_)) {
            Dispatch(*message);
        } else {
            transport_.Wait(client_, pause_deadline_);
        }
    }
    if (paused_) {
        paused_      = false;
        skip_pauses_ = true;
    }
    std::erase_if(objects_, [](const auto& item) { return item.second.paused_; });
    Notify("Debugger.resumed", "{}");
}

/**
 * @brief Process one command, translating driver errors into CDP errors.
 * @param text Borrowed JSON command from the active client.
 */
void Session::Dispatch(std::string_view text) {
    /**
     * @brief Use the request ID for both successful replies and protocol errors.
     */
    std::int64_t id = 0;
    try {
        const auto request     = ParseJson(text);
        id                     = Number<std::int64_t>(request, "id");
        const auto*     params = request.Find("params");
        EvaluationScope evaluation(context_, paused_ ? pause_deadline_ : Clock::time_point::max());
        const auto      result = Command(Text(request, "method"), params ? *params : request);
        transport_.Send(client_, R"({"id":)" + std::to_string(id) + R"(,"result":)" + result + '}');
    } catch (const std::exception& error) {
        ClearException();
        transport_.Send(
            client_,
            R"({"id":)" + std::to_string(id) + R"(,"error":{"code":-32000,"message":)" +
                Quote(error.what()) + "}}");
    }
}

/**
 * @brief Handle execution control, source lookup and remote object commands.
 * @param method Protocol method name.
 * @param params Decoded command arguments.
 * @return Serialized command result.
 * @throws std::invalid_argument For unsupported commands or invalid arguments.
 */
std::string Session::Command(std::string_view method, const Value& params) {
    if (method == "Runtime.enable") {
        Notify(
            "Runtime.executionContextCreated",
            R"({"context":{"id":1,"origin":"","name":"QuickJS","uniqueId":"quickjs.1","auxData":{"isDefault":true}}})");
    } else if (method == "Runtime.runIfWaitingForDebugger") {
        ready_ = true;
    } else if (method == "Runtime.getIsolateId") {
        return R"({"id":"quickjs.1"})";
    } else if (method == "Runtime.evaluate" || method == "Debugger.evaluateOnCallFrame") {
        return Evaluate(params, method == "Debugger.evaluateOnCallFrame");
    } else if (method == "Runtime.getProperties") {
        return Properties(params);
    } else if (method == "Runtime.releaseObject") {
        objects_.erase(std::string(Text(params, "objectId")));
    } else if (method == "Runtime.releaseObjectGroup") {
        const auto group = Text(params, "objectGroup");
        std::erase_if(objects_, [&](const auto& entry) { return entry.second.group_ == group; });
    } else if (method == "Runtime.disable") {
        objects_.clear();
    } else if (method == "Debugger.enable") {
        enabled_ = true;
        for (const auto& script : scripts_) {
            Announce(script);
        }
        return R"({"debuggerId":"1.1"})";
    } else if (method == "Debugger.disable") {
        enabled_    = false;
        paused_     = false;
        step_depth_ = -1;
        breakpoints_.clear();
    } else if (method == "Debugger.setBreakpointsActive") {
        breakpoints_active_ = Number<bool>(params, "active");
    } else if (method == "Debugger.setSkipAllPauses") {
        skip_pauses_ = Number<bool>(params, "skip");
    } else if (method == "Debugger.getScriptSource") {
        return R"({"scriptSource":)" + Quote(FindScript(Index(Text(params, "scriptId"))).source_) +
               '}';
    } else if (method == "Debugger.getPossibleBreakpoints") {
        const auto* start = params.Find("start");
        if (!start) {
            throw std::invalid_argument("missing start location");
        }
        const auto&    script = FindScript(Index(Text(*start, "scriptId")));
        const auto*    end    = params.Find("end");
        const Position from{Number<int>(*start, "lineNumber"), Number<int>(*start, "columnNumber")};
        const Position to{
            end ? Number<int>(*end, "lineNumber") : std::numeric_limits<int>::max(),
            end ? Number<int>(*end, "columnNumber") : 0};
        std::string locations = "[";
        for (auto it = std::ranges::lower_bound(script.locations_, from);
             it != script.locations_.end() && *it < to;
             ++it) {
            Append(locations, Location(script.id_, it->line_, it->column_));
        }
        return R"({"locations":)" + locations + "]}";
    } else if (method == "Debugger.setBreakpointByUrl" || method == "Debugger.setBreakpoint") {
        return SetBreakpoint(params, method == "Debugger.setBreakpointByUrl");
    } else if (method == "Debugger.removeBreakpoint") {
        const auto id = Text(params, "breakpointId");
        std::erase_if(breakpoints_, [&](const auto& entry) { return entry.id_ == id; });
    } else if (method == "Debugger.pause") {
        skip_pauses_ = false;
        step_depth_  = std::numeric_limits<int>::max();
    } else if (
        method == "Debugger.resume" || method == "Debugger.stepInto" ||
        method == "Debugger.stepOver" || method == "Debugger.stepOut") {
        if (!paused_) {
            throw std::invalid_argument("debugger is not paused");
        }
        if (method == "Debugger.stepInto") {
            step_depth_ = std::numeric_limits<int>::max();
        } else if (method == "Debugger.stepOver" || method == "Debugger.stepOut") {
            step_depth_ = PetFrameCount(context_) - (method == "Debugger.stepOut" ? 1 : 0);
        }
        paused_ = false;
    } else if (method == "Debugger.setPauseOnExceptions" && Text(params, "state") == "none") {
        return "{}";
    } else if (
        method == "Debugger.setAsyncCallStackDepth" && Number<int>(params, "maxDepth") == 0) {
        return "{}";
    } else {
        throw std::invalid_argument("unsupported QuickJS inspector command");
    }
    return "{}";
}

}  // namespace XOS::Interpreter::Inspector
