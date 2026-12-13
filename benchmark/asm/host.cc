/**
 * @file host.cc
 * @brief Checks typed host interaction and callback effects at every optimization level.
 */

#include "asm/function.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace {

using namespace XOS::ASM;

/**
 * @brief Terminates on the first broken contract, including in release builds.
 * @param valid Expected condition.
 * @param line Location of the failing check.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Host test failed at %d\n", line);
        std::exit(1);
    }
}

/**
 * @brief An over-aligned record large enough to require an indirect result on many ABIs.
 */
struct alignas(32) Sample {
    /**
     * @brief Independent integer, double, signed and trailing fields.
     */
    Word         id_;
    double       value_;
    std::int64_t bias_;
    Word         tag_;

    /**
     * @brief Checks all fields after a by-value round trip.
     * @param other Expected copy.
     * @return Whether every member is equal.
     */
    bool operator==(const Sample& other) const noexcept = default;
};

/**
 * @brief Stateful receiver used to detect incorrect call reordering and stale contexts.
 */
class Counter {
public:

    /**
     * @brief Updates the receiver and exposes the changed value.
     * @param step Amount to add.
     * @return Updated total.
     */
    int Add(int step) noexcept {
        value_ += step;
        return value_;
    }

    /**
     * @brief Reads a const receiver without arguments.
     * @return Accumulated total.
     */
    int Read() const noexcept {
        return value_;
    }

    /**
     * @brief Exercises the transition to packed calls with a receiver.
     * @param a Signed integer.
     * @param b Floating factor.
     * @param c Floating offset.
     * @param d Narrow unsigned integer.
     * @return Mixed arithmetic result.
     */
    double Mix(int a, double b, float c, std::uint8_t d) const noexcept {
        return value_ + a * b + c + d;
    }

    /**
     * @brief Changes a private record copy, preserving the original input.
     * @param sample Incoming record.
     * @param step Floating adjustment.
     * @return New record value.
     */
    Sample Change(Sample sample, double step) const noexcept {
        sample.id_ += value_;
        sample.value_ += step;
        --sample.bias_;
        return sample;
    }

private:

    /**
     * @brief Accumulated state, initially zero.
     */
    int value_ = 0;
};

/**
 * @brief Computes a positional checksum so that reordered arguments are detectable.
 * @param a First integer.
 * @param b Second integer.
 * @param c Third integer.
 * @param d Fourth integer.
 * @param e Fifth integer.
 * @param f Sixth integer.
 * @return Weighted sum.
 */
Word Weight(Word a, Word b, Word c, Word d, Word e, Word f) noexcept {
    return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f;
}

/**
 * @brief Exercises the register builder and its reference execution path.
 * @param level Selected optimizer.
 * @param native Whether the platform must publish native code.
 */
void Registers(Optimization level, bool native) {
    /*
     * A wide tail call must keep its local input array alive until the host returns.
     */
    Counter    counter;
    const auto add   = Binding::Method<&Counter::Add>("add", counter);
    auto       scale = [factor = 2](int n) noexcept { return factor * n; };
    Assembler  program;
    program.Call(add, 0).TailCall(Binding::Function("scale", scale));
    Word           result  = 0;
    constexpr Word kArgs[] = {7};
    Check(
        Evaluate(program.Instructions(), kArgs, result) == Status::READY && result == 14, __LINE__);
    Assembler wide;
    for (std::uint8_t i = 0; i < 6; ++i) {
        wide.Emit({Opcode::CONSTANT, i, 0, 0, Word{i} + 1});
    }
    wide.TailCall<&Weight>();
    Check(Evaluate(wide.Instructions(), {}, result) == Status::READY && result == 91, __LINE__);
    const auto source =
        Translate("return w(1,2,3,4,5,w(1,2,3,4,5,6));", {Binding::Function<&Weight>("w")});
    Check(
        !source.Error() && Evaluate(source.Instructions(), {}, result) == Status::READY &&
            result == 601,
        __LINE__);
    if (native) {
        Function<int(int)> bound(program, level);
        Function<Word()>   tail(wide, level);
        Check(bound && bound(3) == 20 && tail && tail() == 91, __LINE__);
        const auto code  = source.Compile(level);
        const auto entry = code.Entry<NativeFunction>();
        Check(entry && entry(0, 0, 0, 0) == 601, __LINE__);
    }
    Check(
        Assembler{}.Call(add, 0, 56).Return().Compile().GetStatus() == Status::INVALID_ARGUMENT,
        __LINE__);
    Check(Assembler{}.CallPacked(add, 1).Return().Instructions().empty(), __LINE__);
}

/**
 * @brief Tests receiver identity, captured state, void callbacks and short circuits.
 * @param level Selected optimizer.
 */
void Callables(Optimization level) {
    /*
     * A write through either callback must be visible to the next operation.
     */
    Counter     counter;
    const auto& view    = counter;
    const auto  add     = Binding::Method<&Counter::Add>("add", counter);
    const auto  read    = Binding::Method<&Counter::Read>("read", view);
    int         factor  = 2;
    auto        scale   = [&factor, n = 0](int x) mutable noexcept { return ++n + x * factor; };
    const auto  closure = Binding::Function("scale", scale);
    Function<int(int)> use(
        "if(arg0){add(arg0);}return scale(read());", {add, read, closure}, level);
    Check(use && use(7) == 15 && counter.Read() == 7, __LINE__);
    factor = 3;
    Check(use(0) == 23 && use(-2) == 18 && counter.Read() == 5, __LINE__);
    Function<int(int)> forward(closure, level);
    Check(forward && forward(1) == 7, __LINE__);
    Function<int()> get(read, level);
    Check(get && get() == 5, __LINE__);
    int                 output = 0;
    const auto          put    = [&output](int x) noexcept { output = x; };
    const auto          save   = Binding::Function("save", put);
    Function<void(int)> set("save(arg0);return;", {save}, level);
    Function<void(int)> copy("save(arg0);", {save}, level);
    Check(set && copy, __LINE__);
    set(41);
    Check(output == 41, __LINE__);
    copy(-8);
    Check(output == -8, __LINE__);
    const auto mix = Binding::Method<&Counter::Mix>("mix", view);
    Function<double(int, double, float, unsigned char)> direct(mix, level);
    Function<double(int, double, float, unsigned char)> packed(
        Assembler{}.CallPacked(mix, 0).Return(), level);
    Check(packed && packed(-3, 2.5, 1.5f, 2) == 1.0, __LINE__);
    Function<double(int)> nested("return mix(arg0,2.5,1.5,258);", {mix}, level);
    Check(direct && direct(-3, 2.5, 1.5f, 2) == 1.0 && nested && nested(-3) == 1.0, __LINE__);
}

/**
 * @brief Verifies distinct record lifetimes through nested and sibling callbacks.
 * @param level Selected optimizer.
 */
void Records(Optimization level) {
    /*
     * Each argument must survive evaluation of its siblings. The first local also
     * survives both calls and must not alias a subsequently recycled result slot.
     */
    Counter counter;
    counter.Add(3);
    const auto       change = Binding::Method<&Counter::Change>("step", counter);
    constexpr Sample kInput{10, 1.5, -9, 0xff11223344556677ULL};
    const auto       combine = [delta = 1](Sample a, Sample b, Sample c) noexcept {
        return Sample{
            a.id_ + b.id_ + c.id_,
            a.value_ + 2 * b.value_ + 4 * c.value_ + delta,
            a.bias_ + b.bias_ + c.bias_,
            a.tag_};
    };
    const auto                       join = Binding::Function("join", combine);
    Function<Sample(Sample, double)> run(
        "let v=step(arg0,arg1);return join(step(v,2),step(arg0,3),v);", {change, join}, level);
    const auto v        = counter.Change(kInput, 1);
    const auto expected = combine(counter.Change(v, 2), counter.Change(kInput, 3), v);
    Check(run && run(kInput, 1) == expected && kInput.id_ == 10, __LINE__);
    auto moved = std::move(run);
    Check(!run && moved && moved(kInput, 1) == expected, __LINE__);
    Function<Sample(Sample, double)> direct(change, level);
    Function<Sample(Sample, double)> registers(Assembler{}.CallPacked(change, 4).Return(4), level);
    Check(direct && direct(kInput, 1) == v && registers && registers(kInput, 1) == v, __LINE__);
    const auto               extract = [](Sample a) noexcept { return a.value_; };
    const auto               value   = Binding::Function("value", extract);
    Function<double(Sample)> scalar("return value(arg0);", {value}, level);
    Function<Sample(Sample)> identity("return arg0;", level);
    Check(scalar && scalar(v) == 2.5 && identity && identity(kInput) == kInput, __LINE__);

    /*
     * Reenter the same native code and check the outer record after the inner
     * call returns. Scratch storage must be private to each invocation.
     */
    using Recursive          = Function<Sample(Sample, int)>;
    const Recursive* self    = nullptr;
    const auto       recurse = [&self](Sample x, int n) noexcept { return (*self)(x, n); };
    Recursive        nested(
        "let saved=step(arg0,1);if(arg1){let deeper=recur(saved,arg1-1);"
        "return join(saved,deeper,saved);}return saved;",
        {change, join, Binding::Function("recur", recurse)},
        level);
    self            = &nested;
    const auto next = counter.Change(v, 1);
    Check(nested && nested(kInput, 1) == combine(v, next, v), __LINE__);
    const auto         make = [kInput]() noexcept { return kInput; };
    Function<Sample()> fresh("return make();", {Binding::Function("make", make)}, level);
    Check(fresh && fresh() == kInput, __LINE__);
    Function<double(Sample, int)> loop(
        "let first=step(arg0,4);let total=0.0;while(arg1){let t=step(first,arg1);"
        "total=total+value(t);arg1=arg1-1;}return total+value(first);",
        {change, value},
        level);
    Check(loop && loop(kInput, 3) == 28.0, __LINE__);
}

/**
 * @brief Generates a repeated word type from a parameter index.
 */
template <std::size_t>
using Parameter = Word;

/**
 * @brief Weights each of the arguments by its one-based index.
 * @param values Ordered input values.
 * @return Positional sum.
 */
template <std::size_t... I>
Word Sum(Parameter<I>... values) noexcept {
    return ((values * (I + 1)) + ... + Word{0});
}

/**
 * @brief Crosses the limits of both the raw ABI and virtual register file.
 * @param indices Parameter indices in order.
 * @param level Selected optimizer.
 */
template <std::size_t... I>
void Wide([[maybe_unused]] std::index_sequence<I...> indices, Optimization level) {
    /*
     * Generate source independently of argument marshalling and exercise private
     * input updates. Forwarding must still preserve the unmodified next invocation.
     */
    std::array<char, 2048> text{};
    auto used = std::snprintf(text.data(), text.size(), "arg79=arg79+1;return sum(");
    for (unsigned i = 0; i < sizeof...(I); ++i) {
        used += std::snprintf(text.data() + used, text.size() - used, "%sarg%u", i ? "," : "", i);
    }
    std::snprintf(text.data() + used, text.size() - used, ");");
    using WideFunction = Function<Word(Parameter<I>...)>;
    const auto   sum   = Binding::Function<&Sum<I...>>("sum");
    WideFunction function(text.data(), {sum}, level);
    WideFunction direct(sum, level);
    const auto   expected = Sum<I...>((Word{I} + 1)...);
    Check(function && function((Word{I} + 1)...) == expected + 80, __LINE__);
    Check(
        function((Word{I} + 1)...) == expected + 80 && direct &&
            direct((Word{I} + 1)...) == expected,
        __LINE__);
}

/**
 * @brief Checks private argument forwarding and guards against unsafe copy removal.
 * @param level Selected optimizer.
 * @param native Whether the platform supports executable entries.
 */
void Forwarding(Optimization level, bool native) {
    /*
     * Only a complete sequence of ordered plain arguments can borrow the original
     * array. Reordered inputs and calls with effects need independent storage.
     */
    constexpr Type kTypes[]   = {Type::U64, Type::U64, Type::U64, Type::U64, Type::U64, Type::U64};
    const auto     weight     = Binding::Function<&Weight>("w");
    unsigned       count      = 0;
    auto           next       = [&count](Word x) noexcept { return x + (++count); };
    const Binding  bindings[] = {weight, Binding::Function("next", next)};
    const auto     translate  = [&](std::string_view source) {
        return TranslateTyped(source, bindings, kTypes, Type::U64, level);
    };
    const auto plain     = translate("return w(arg0,arg1,arg2,arg3,arg4,arg5);");
    const auto swapped   = translate("return w(arg1,arg0,arg2,arg3,arg4,arg5);");
    const auto converted = translate("return w(u8(arg0),arg1,arg2,arg3,arg4,arg5);");
    Check(!converted.Error() && converted.Workspace() == 6, __LINE__);
    const auto calls   = translate("return w(next(arg0),arg1,arg2,arg3,arg4,next(arg5));");
    const bool forward = level >= Optimization::BALANCED;
    Check(!plain.Error() && plain.IsPacked() && plain.Workspace() == (forward ? 0 : 6), __LINE__);
    Check(
        !swapped.Error() && swapped.Workspace() == 6 && !calls.Error() && calls.Workspace() == 6,
        __LINE__);
    Check(
        plain.Instructions().size() + (forward ? 12 : 0) == swapped.Instructions().size(),
        __LINE__);
    Word       args[] = {1, 2, 3, 4, 5, 6};
    Word       workspace[6]{};
    const Word input[] = {reinterpret_cast<Word>(args), reinterpret_cast<Word>(workspace)};
    Word       result  = 0;
    Check(Evaluate(plain.Instructions(), input, result) == Status::READY && result == 91, __LINE__);
    Check(
        Evaluate(swapped.Instructions(), input, result) == Status::READY && result == 90, __LINE__);
    Check(
        Evaluate(calls.Instructions(), input, result) == Status::READY && result == 104 &&
            count == 2,
        __LINE__);
    if (native) {
        using Six = Function<Word(Word, Word, Word, Word, Word, Word)>;
        Six call(Assembler{}.Call<&Weight>(0).Return(), level);
        Six tail(Assembler{}.TailCall<&Weight>(), level);
        Check(
            call && call(1, 2, 3, 4, 5, 6) == 91 && tail && tail(6, 5, 4, 3, 2, 1) == 56, __LINE__);
        const auto code  = calls.Compile(level);
        const auto entry = code.Entry<NativeFunction>();
        Check(entry && entry(input[0], input[1], 0, 0) == 118 && count == 4, __LINE__);
    }
}

/**
 * @brief Rejects mismatched callback signatures, invalid records and malformed calls.
 */
void Diagnostics() {
    /*
     * Equal size alone must never make an unrelated record acceptable.
     */
    auto invalid    = Binding::Function<&Weight>("bad");
    invalid.packed_ = false;
    Check(
        !invalid.IsValid() && Assembler{}.Call(invalid, 0).Return().Instructions().empty(),
        __LINE__);
    Check(Function<Word()>("return bad();", {invalid}).Error(), __LINE__);
    using Other = std::array<Word, 4>;
    static_assert(sizeof(Other) == sizeof(Sample));
    const auto id   = [](Sample v) noexcept { return v; };
    const auto bind = Binding::Function("id", id);
    Check(Function<Word(Word)>(Assembler{}.CallPacked(bind, 0).Return()).Error(), __LINE__);
    Check(Function<Other(Sample)>("return arg0;").Error(), __LINE__);
    Check(Function<Sample(Other)>("return id(arg0);", {bind}).Error(), __LINE__);
    Check(Function<Sample(Other)>(bind).Error(), __LINE__);
    Check(Function<Sample(Sample)>("arg0=arg0;return arg0;").Error(), __LINE__);
    Check(Function<int(Sample)>("return i32(arg0);").Error(), __LINE__);
    Check(Function<int(Sample)>("return arg0+1;").Error(), __LINE__);
    Check(Function<int(Sample)>("if(arg0){return 1;}return 0;").Error(), __LINE__);
    Check(
        Function<Word()>("return w(1,2,3,4,5);", {Binding::Function<&Weight>("w")}).Error(),
        __LINE__);
    Check(Function<void()>("return 1;").Error(), __LINE__);
    Check(Assembler{}.Call(bind, 1).Return().Instructions().empty(), __LINE__);
}

}

/**
 * @brief Checks portable behavior and all available native entry paths.
 * @param argc An extra argument makes native publication mandatory.
 * @param argv Unused arguments.
 * @return Zero after all host checks pass.
 */
int main(int argc, [[maybe_unused]] char** argv) {
    const bool native = CompileFunction({{Opcode::RETURN}}).GetStatus() == Status::READY;
    Check(native || argc == 1, __LINE__);
    Diagnostics();
    for (auto level :
         {Optimization::NONE,
          Optimization::FAST,
          Optimization::BALANCED,
          Optimization::AGGRESSIVE}) {
        Registers(level, native);
        Forwarding(level, native);
        if (native) {
            Callables(level);
            Records(level);
            Wide(std::make_index_sequence<80>{}, level);
        }
    }
    std::puts(
        native ? "Host calls, records and 80 arguments passed at four levels"
               : "Portable host checks passed");
}
