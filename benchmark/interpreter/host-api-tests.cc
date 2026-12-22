/**
 * @file host-api-tests.cc
 * @brief Exercises live native properties, strict conversions and zero-copy buffer lifetimes.
 */

#include <components/interpreter/interpreter.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Interpreter::Test {
namespace {

/**
 * @brief Names exposed to JavaScript by the optional argument fixture.
 */
constexpr char kAbsent[]        = "absent";
constexpr char kAssigned[]      = "assigned";
constexpr char kDefaults[]      = "defaults";
constexpr char kMissing[]       = "missing";
constexpr char kEmpty[]         = "empty";
constexpr char kScale[]         = "scale";
constexpr char kMiddle[]        = "middle";
constexpr char kInvoke[]        = "invoke";
constexpr char kOptionalMeter[] = "OptionalMeter";
constexpr char kValueField[]    = "value";
constexpr char kReset[]         = "reset";
constexpr char kHint[]          = "hint";

/**
 * @brief Borrowed member defaults and callback input with static storage.
 */
constexpr char kMeterUnit[]    = "ms";
constexpr char kMeterHint[]    = "elapsed";
constexpr char kCallbackText[] = "abc";

/**
 * @brief Script and diagnostics for omitted inputs and explicit undefined values.
 */
constexpr char kDefaultFunction[] = "(value = 42) => value";
constexpr char kOptionalArgumentsError[] =
    "optional arguments, borrowed methods or undefined results";
constexpr char kUndefinedDefaultError[] = "undefined did not select a JS default";
constexpr char kNullDefaultError[]      = "null unexpectedly selected a JS default";
constexpr char kPlaceholderError[]      = "explicit optional placeholder";

/**
 * @brief Check optional arguments, default parameters and borrowed read-only fields.
 */
constexpr std::string_view kOptionalArgumentsScript = R"JS(
    (() => {
        if (absent !== undefined || assigned !== undefined ||
            !Object.hasOwn(defaults, 'missing') || defaults.missing !== undefined ||
            defaults.empty() !== undefined) return false;
        for (const bad of [() => scale(), () => scale(1, 2, 3, 4), () => scale(1, '2'),
                           () => middle(5), () => invoke(3)]) {
            try { bad(); return false; } catch {}
        }
        const m = new OptionalMeter();
        if (m.value !== 7 || m.hint !== 'elapsed' || Reflect.set(m, 'hint', 'stale') ||
            m.reset(4) !== undefined || m.value !== 4 || m.reset() !== undefined ||
            m.value !== 0) return false;
        const callback = text => text.length;
        callback.self = callback;
        return scale(21) === 42 && scale(10, 4) === 40 && scale(20, undefined, 2) === 42 &&
            scale(3, 0, null) === 0 && middle(null, 41) === 42 &&
            invoke() === 0 && invoke(null) === 0 && invoke(callback) === 3 &&
            invoke(callback, 'a\0bc') === 4;
    })()
)JS";

/**
 * @brief An immovable receiver to verify direct construction in shared storage.
 */
struct Meter final {
    /**
     * @brief Create a meter with its initial reading.
     * @param value Initial counter value.
     */
    explicit Meter(int value) : value_(value) {
    }

    /**
     * @brief Disallow copying or moving a live meter.
     * @param other Source instance.
     */
    Meter(const Meter& other) = delete;

    /**
     * @brief Add to the same member that JavaScript reads and writes.
     * @param delta Increment to apply.
     * @return Updated reading.
     */
    int Add(int delta) {
        return value_ += delta;
    }

    /**
     * @brief Exercise an optional method parameter and a JS undefined result.
     * @param value New reading or no value to reset the meter.
     * @return JavaScript undefined.
     */
    Undefined Reset(std::optional<int> value) {
        value_ = value.value_or(0);
        return {};
    }

    /**
     * @brief Live reading, immutable limit, writable label and borrowed unit name.
     */
    int                             value_;
    const int                       limit_ = 100;
    std::string                     label_;
    std::string_view                unit_ = kMeterUnit;
    std::optional<std::string_view> hint_ = kMeterHint;
};

/**
 * @brief Report an unexpected host API result.
 * @param success Observed invariant.
 * @param message Description of the failure.
 * @throws std::runtime_error If the invariant does not hold.
 */
void Check(bool success, const char* message) {
    if (!success) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Confirm rejection without relying on an engine's error wording.
 * @param operation Host operation expected to fail.
 * @param message Diagnostic for an unexpected success.
 * @throws std::runtime_error If no exception was raised.
 */
template <class F>
void ExpectError(F operation, const char* message) {
    try {
        operation();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

/**
 * @brief Check class registration, field permissions, object identity and factory deduction.
 * @param js Context for the public API checks.
 */
void CheckMembers(Interpreter& js) {
    /**
     * @brief One host instance and its class, containing both methods and fields.
     */
    const auto meter     = std::make_shared<Meter>(3);
    const auto makeMeter = [](int initial) { return Meter(initial); };
    js.BindClass(
          "Meter",
          makeMeter,
          {
              {"value", &Meter::value_},
              {"label", &Meter::label_},
              {"limit", &Meter::limit_},
              { "unit",  &Meter::unit_},
              {  "add",    &Meter::Add}
    })
        .Bind("meter", meter)
        .Bind("getMeter", [meter] { return meter; })
        .Bind("other", meter, {{"value", &Meter::value_}, {"add", &Meter::Add}})
        .BindClass("SharedMeter", [meter] { return meter; })
        .BindClass(
            "UniqueMeter",
            [] { return std::make_unique<Meter>(9); },
            {{"reading", &Meter::value_}});
    Check(
        js.Evaluate<bool>(R"JS(
        (() => {
            'use strict';
            const m = new Meter(5);
            if (m.value !== 5 || m.add(2) !== 7 || m.limit !== 100) return false;
            for (const [name, value] of [['limit', 2], ['unit', 's'], ['value', '12']]) {
                try { m[name] = value; return false; } catch {}
            }
            const descriptor = Object.getOwnPropertyDescriptor(Meter.prototype, 'value');
            try { descriptor.get.call({}); return false; } catch {}
            try { descriptor.set.call({}, 9); return false; } catch {}
            if (m.value !== 7 || m.unit !== 'ms' || m.limit !== 100) return false;
            meter.value = 39;
            meter.label = 'host';
            meter.extra = 42;
            other.value++;
            return meter.add(2) === 42 && meter === getMeter() && getMeter().extra === 42 &&
                   new UniqueMeter().reading === 9 && new SharedMeter() === meter;
        })()
    )JS"),
        "native property or factory semantics");
    Check(meter->value_ == 42 && meter->label_ == "host", "setter lost native state");
    meter->value_ = 54;
    js.CollectGarbage();
    Check(
        js.Evaluate<int>("getMeter().value + other.value") == 108,
        "field snapshot or stale wrapper");

    /**
     * @brief The builder and initializer syntax must share validation rules.
     */
    Class<Meter> descriptor;
    descriptor.Constructor<int>().Property("value", &Meter::value_);
    js.ExposeClass("BuiltMeter", descriptor);
    Check(js.New("BuiltMeter", 13).Get<int>("value") == 13, "builder property");
    ExpectError([&] { descriptor.Method("value", &Meter::Add); }, "duplicate member");
    ExpectError(
        [&] { descriptor.Property("bad", static_cast<int Meter::*>(nullptr)); }, "null member");
}

/**
 * @brief Verify named functions, primitive checks and safety when getters reenter the host.
 * @param js Context used by the callbacks.
 */
void CheckCalls(Interpreter& js) {
    js.Bind(
          "flag",
          [](bool value) {
              return value;
    })
        .Bind("number", [](double value) { return value; })
        .Bind("single", [](float value) { return value; })
        .Bind("options", {{"start", 40}, {"add", [](int a, int b) { return a + b; }}});
    js.Run("globalThis.sum = options.add");

    /**
     * @brief Retain the original callable independently of later global writes.
     */
    const auto sum = js.GetFunction<int>("sum");
    js.Run("sum = null");
    Check(sum(40, 2) == 42, "cached script function");
    ExpectError([&] { static_cast<void>(js.GetFunction<int>("options")); }, "uncallable handle");
    Check(
        js.Evaluate<bool>(R"JS(
        (() => {
            for (const bad of [() => flag(0), () => number(NaN), () => number(Infinity),
                               () => single(1e100), () => number('1')]) {
                try { bad(); return false; } catch {}
            }
            return !flag(false) && flag(true) && Object.is(number(-0), -0) &&
                   number(21n) === 21 && single(1.25) === 1.25 &&
                   !Reflect.set(options, 'start', 1) && !Reflect.deleteProperty(options, 'add');
        })()
    )JS"),
        "scalar conversion or grouped binding permissions");

    /**
     * @brief A getter invalidates both source allocations before the function is called.
     */
    std::vector<std::byte> bytes(4096, std::byte{42});
    std::string            text(4096, 'a');
    text[7] = '\0';
    js.Bind("releaseInput", [&] {
        std::vector<std::byte>().swap(bytes);
        std::string().swap(text);
    });
    const auto receiver = js.Evaluate<Object>(R"JS(
        ({ get read() {
            releaseInput();
            return (b, t) => b.byteLength === 4096 && new Uint8Array(b)[4095] === 42 &&
                             t.length === 4096 && t.charCodeAt(7) === 0 && t[4095] === 'a';
        } })
    )JS");
    Check(receiver.CallMethod<bool>("read", bytes, text), "reentrant getter invalidated inputs");
    Check(bytes.empty() && text.empty(), "missing getter side effect");
}

/**
 * @brief Test omitted parameters, explicit undefined and borrowed argument lifetimes.
 * @param js Context used by the native functions and their callers.
 */
void CheckOptionalArguments(Interpreter& js) {
    js.Bind(kAbsent, Undefined{}).Set(kAssigned, Undefined{});
    js.Bind(
        kDefaults,
        {
            {kMissing,                Undefined{}},
            {  kEmpty, [] { return Undefined{}; }}
    });
    js.Bind(
          kScale,
          [](int n, const std::optional<int>& factor, std::optional<int> offset) {
              return n * factor.value_or(2) + offset.value_or(0);
    })
        .Bind(kMiddle, [](std::optional<int> a, int b) { return a.value_or(1) + b; })
        .Bind(
            kInvoke,
            [](std::optional<Object> callback, std::optional<std::string_view> text) {
                return callback ? callback->Call<int>(text.value_or(kCallbackText)) : 0;
            })
        .BindClass(
            kOptionalMeter,
            [](std::optional<int> value) { return Meter(value.value_or(7)); },
            {{kValueField, &Meter::value_}, {kReset, &Meter::Reset}, {kHint, &Meter::hint_}});
    Check(js.Evaluate<bool>(kOptionalArgumentsScript), kOptionalArgumentsError);
    const auto useDefault = js.Evaluate<Object>(kDefaultFunction);
    Check(useDefault.Call<int>(Undefined{}) == 42, kUndefinedDefaultError);
    Check(useDefault.Call<Value>(nullptr).IsNull(), kNullDefaultError);
    Check(js.Call<int>(kScale, 20, Undefined{}, 2) == 42, kPlaceholderError);
}

/**
 * @brief Verify exact storage tags and category tests on owned snapshots.
 * @param js Context used for conversions.
 */
void CheckTypes(Interpreter& js) {
    /**
     * @brief Empty containers and false values still report their original types.
     */
    const auto items  = js.Evaluate<Value>("[null,false,1,'',[],{},new ArrayBuffer(0)]");
    const auto values = items.GetArray();
    Check(
        items.IsArray() && values.size() == 7 && values[0].IsNull() && values[1].IsBool() &&
            !values[1].IsNumber() && values[2].IsNumber() && values[3].IsString() &&
            values[4].IsArray() && values[5].IsObject() && values[6].IsBuffer() &&
            values[6].Is(ValueType::BUFFER) && values[6].GetTypeName() == "buffer" &&
            Value(-1).GetType() == ValueType::INT64 && Value(-1).GetTypeName() == "int64" &&
            Value(1U).GetTypeName() == "uint64" && Value(1.5).GetTypeName() == "double",
        "value type query");
}

/**
 * @brief Check pinning of JS memory across callbacks, collection, transfer and heap shutdown.
 */
void CheckPinnedMemory() {
    /**
     * @brief Native owners deliberately outlive the context that created the bytes.
     */
    ArrayBuffer retained;
    ArrayBuffer callback;
    {
        /**
         * @brief Context owning the original JavaScript allocation.
         */
        Interpreter js;
        js.Run("globalThis.data = new Uint8Array([7, 8, 9]).buffer");
        if (!Interpreter::SupportsBufferAccess()) {
            ExpectError([&] { static_cast<void>(js.GetBuffer("data")); }, "unsafe SDK pin");
            return;
        }

        /**
         * @brief A freshly returned allocation must survive collection without a JS root.
         */
        const auto transient = js.Evaluate<ArrayBuffer>("new Uint8Array([4,5,6]).buffer");
        js.CollectGarbage();
        Check(transient.Data()[2] == 6, "unrooted JS allocation was freed");
        retained = js.GetBuffer("data");
        Check(retained.Size() == 3 && retained.Data()[1] == 8, "buffer contents");
        retained.Bytes()[0] = 42;
        js.Bind("take", [&](ArrayBuffer input) { callback = std::move(input); });
        js.Run("take(data); new Uint8Array(data)[2] = 77");

        /**
         * @brief Direct and nested references to the same JS wrapper.
         */
        const auto object = js.Get<Object>("data");
        const auto holder = js.NewObject({
            {"buf", object}
        });

        /**
         * @brief Every entry point must retain the same bytes and accept the owner back.
         */
        const auto same = [&](const ArrayBuffer& view) { return view.Data() == retained.Data(); };
        js.Bind("again", retained).Bind("echo", [](ArrayBuffer input) { return input; });
        Check(
            js.Evaluate<int>("new Uint8Array(data)[0]") == 42 && retained.Data()[2] == 77 &&
                same(callback) && same(object.GetValue<ArrayBuffer>()) &&
                same(holder.GetBuffer("buf")) && same(js.Get<ArrayBuffer>("data")) &&
                same(js.Evaluate<ArrayBuffer>("data")) && same(js.GetBuffer("again")) &&
                same(js.Call<ArrayBuffer>("echo", retained)) &&
                same(js.ToObject(retained).GetBuffer()),
            "JS and host did not share the original allocation");
        Check(js.Evaluate<ArrayBuffer>("new ArrayBuffer(0)").Size() == 0, "empty JS buffer");
        ExpectError([&] { static_cast<void>(holder.GetBuffer()); }, "accepted plain object");
        ExpectError([&] { js.Run("take(new Uint8Array(5))"); }, "accepted non-buffer argument");
        if (js.Evaluate<bool>("typeof ArrayBuffer.prototype.resize === 'function'")) {
            ExpectError(
                [&] {
                    static_cast<void>(
                        js.Evaluate<ArrayBuffer>("new ArrayBuffer(2,{maxByteLength:8})"));
                },
                "accepted resizable memory");
        }
        if (js.Evaluate<bool>("typeof data.transfer === 'function'")) {
            js.Run("globalThis.grown = data.transfer(6)");
            Check(
                js.Evaluate<bool>("grown.byteLength === 6 && new Uint8Array(grown)[2] === 77"),
                "transferred contents");
            ExpectError([&] { static_cast<void>(object.GetBuffer()); }, "accepted detached buffer");
        }
        js.Run("data = null");
        js.CollectGarbage();
    }

    /**
     * @brief Read a retained backing store from a fresh heap after its creator has closed.
     */
    Interpreter next;
    next.Bind("saved", retained);
    next.Run("new Uint8Array(saved)[1] = 23");
    Check(
        next.Evaluate<int>("new Uint8Array(saved)[2]") == 77 && retained.Data()[1] == 23,
        "cross-heap buffer reuse");
    Check(retained.Bytes()[0] == 42 && callback.Bytes()[2] == 77, "storage died with the heap");
    retained = {};
    Check(callback.Data()[1] == 23, "dropping another owner invalidated storage");
}

/**
 * @brief Check original pointer identity, last-owner release and external buffer transfer.
 */
void CheckSharedMemory() {
    /**
     * @brief Use a weak reference to detect premature release and surviving engine roots.
     */
    std::weak_ptr<std::uint8_t[]> weak;
    {
        /**
         * @brief One JS heap and a fixed allocation supplied by the host.
         */
        Interpreter js;
        auto        memory = std::make_shared<std::uint8_t[]>(8);
        if (!Interpreter::SupportsSharedBuffer()) {
            ExpectError([&] { static_cast<void>(js.ShareBuffer(memory, 8)); }, "unsafe import");
            return;
        }

        /**
         * @brief Thousands of unrooted buffers must not accumulate handles or host owners.
         */
        const auto handles = js.GetMemoryStats().retained_object_handles_;
        std::vector<std::weak_ptr<std::uint8_t[]>> released;
        for (int i = 0; i < 2048; ++i) {
            /**
             * @brief The temporary JS handle is the only remaining root after the move.
             */
            auto temporary = std::make_shared<std::uint8_t[]>(4096);
            released.emplace_back(temporary);
            const auto object = js.ShareBuffer(std::move(temporary), 4096);
            const auto view   = object.GetBuffer();
            view.Data()[i]    = 42;
        }
        js.CollectGarbage();
        js.CollectGarbage();
        Check(js.GetMemoryStats().retained_object_handles_ == handles, "buffer handle leak");
        for (const auto& item : released) {
            Check(item.expired(), "shared allocation survived two collections");
        }

        weak = memory;
        {
            /**
             * @brief A JavaScript reference and a second native pin on the same storage.
             */
            const auto buffer = js.ShareBuffer(memory, 8);
            const auto view   = buffer.GetBuffer();
            Check(view.Data() == memory.get(), "shared buffer was copied");
            js.Set("bytes", buffer);
            js.Run("new Uint8Array(bytes)[7] = 19");
            Check(memory[7] == 19, "write through shared pointer");
            memory.reset();
        }
        js.CollectGarbage();
        Check(!weak.expired(), "live buffer lost its storage");
        js.Run("bytes = null");
        js.CollectGarbage();
        ExpectError(
            [&] { static_cast<void>(js.ShareBuffer(std::shared_ptr<std::byte[]>{}, 1)); },
            "accepted null storage");

        /*
         * Transfer to zero, smaller, equal and larger buffers, checking that the original
         * owner remains valid while a native view still exists.
         */
        if (js.Evaluate<bool>("typeof ArrayBuffer.prototype.transfer === 'function'")) {
            for (int length : {0, 4, 8, 16}) {
                /**
                 * @brief Host input, original wrapper, native pin and transferred bytes.
                 */
                auto input        = std::make_shared<std::uint8_t[]>(8);
                input[0]          = 91;
                const auto buffer = js.ShareBuffer(input, 8);
                const auto view   = buffer.GetBuffer();
                const auto moved  = buffer.CallMethod<ArrayBuffer>("transfer", length);
                Check(
                    view.Data() == input.get() && view.Bytes()[0] == 91 &&
                        moved.Size() == static_cast<std::size_t>(length) &&
                        (!length || moved.Bytes()[0] == 91) &&
                        (length <= 8 || moved.Bytes()[15] == 0),
                    "invalid shared buffer transfer");
                if (length == 8 && Interpreter::GetBackend() == Backend::QUICKJS) {
                    Check(moved.Data() == view.Data(), "same-size transfer copied the allocation");
                }
                ExpectError([&] { static_cast<void>(buffer.GetBuffer()); }, "old buffer attached");
            }
        }
    }
    Check(weak.expired(), "owner survived collection and context shutdown");
}

}  // namespace

/**
 * @brief Run native API checks against the backend selected at build time.
 */
void CheckHostApi() {
    /**
     * @brief Isolated global namespace for host bindings.
     */
    Interpreter js;
    CheckMembers(js);
    CheckCalls(js);
    CheckOptionalArguments(js);
    CheckTypes(js);
    CheckPinnedMemory();
    CheckSharedMemory();
}

}  // namespace XOS::Interpreter::Test
