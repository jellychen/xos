/**
 * @file translation.cc
 * @brief Checks source translation, typed host interaction and diagnostics.
 */

#include "asm/assembler.h"
#include "asm/function.h"

#include <array>
#include <cstdio>
#include <cstdlib>

namespace {

using namespace XOS::ASM;

/**
 * @brief Stops with a line number even in release builds.
 * @param valid Required condition.
 * @param line Test location.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Translation test failed at %d\n", line);
        std::exit(1);
    }
}

/**
 * @brief Combines values with different host calling conventions.
 * @param a Double argument.
 * @param b Signed integer.
 * @param c Single precision argument.
 * @param d Byte argument.
 * @return Mixed arithmetic result.
 */
double Mix(double a, int b, float c, unsigned char d) noexcept {
    return a * b + c + d;
}

/**
 * @brief Counts observable calls for short-circuit tests.
 */
unsigned calls = 0;

/**
 * @brief Records invocation and returns a truthy result.
 * @return One.
 */
unsigned Tick() noexcept {
    return ++calls;
}

/**
 * @brief Tests a void callback with one input.
 * @param value Counter replacement.
 */
void Set(unsigned value) noexcept {
    calls = value;
}

/**
 * @brief Verifies direct host reads and writes without using the source parser.
 * @param native Whether executable code is available.
 */
void HostInstructions(bool native) {
    double             scale  = 2;
    const std::int16_t bias   = -3;
    float              extra  = 1.5f;
    std::uint8_t       delta  = 7;
    double             output = 0;
    Assembler          program;
    program.Read(4, scale)
        .Read(5, bias)
        .Read(6, extra)
        .Read(7, delta)
        .Call<&Mix>(8, 4)
        .Emit({Opcode::F64_ADD, 9, 8, 4})
        .Write(output, 9)
        .Return(9);
    Word result = 0;
    Check(
        Evaluate(program.Instructions(), {}, result) == Status::READY && result == ToWord(4.5) &&
            output == 4.5,
        __LINE__);
    Assembler effects;
    effects.Call<&Set>(1).TailCall<&Tick>();
    const Word args[] = {41};
    Check(
        Evaluate(effects.Instructions(), args, result) == Status::READY && calls == 42 &&
            result == 42,
        __LINE__);
    if (native) {
        const auto code = program.Compile();
        const auto fn   = code.Entry<NativeFunction>();
        scale           = 4;
        Check(fn && fn(0, 0, 0, 0) == ToWord(0.5) && output == 0.5, __LINE__);
        delta = 10;
        Check(fn(0, 0, 0, 0) == ToWord(3.5) && output == 3.5, __LINE__);
        const auto tail   = effects.Compile();
        const auto invoke = tail.Entry<NativeFunction>();
        Check(invoke && invoke(8, 0, 0, 0) == 9 && calls == 9, __LINE__);
    }
    Function<double(double)> typed(
        Assembler{}.Read(1, scale).Emit({Opcode::F64_ADD, 0, 0, 1}).Write(output, 0).Return());
    if (native) {
        scale = 2;
        Check(typed && typed(40.0) == 42.0 && output == 42.0, __LINE__);
        scale = -3;
        Check(typed(1.0) == -2.0 && output == -2.0, __LINE__);
    } else {
        Check(!typed, __LINE__);
    }
    calls = 0;
    Assembler<1> overflow;
    overflow.Return().Read(0, scale);
    Check(
        overflow.Instructions().empty() &&
            overflow.Compile().GetStatus() == Status::INVALID_ARGUMENT,
        __LINE__);
    Check(
        Assembler{}.Write(output, 62).Return().Compile().GetStatus() == Status::INVALID_ARGUMENT,
        __LINE__);
    Check(
        Assembler{}.TailCall<&Tick>(59).Compile().GetStatus() == Status::INVALID_ARGUMENT,
        __LINE__);
}

/**
 * @brief Checks portable and native execution of a deterministic expression.
 * @param source Source text.
 * @param expected Expected word.
 * @param args Input values.
 * @param native Whether native execution is required.
 */
void Program(std::string_view source, Word expected, const std::array<Word, 4>& args, bool native) {
    const auto program = Translate(source);
    if (program.Error()) {
        std::fprintf(stderr, "%s at %zu\n", program.Error(), program.Offset());
    }
    Check(!program.Error(), __LINE__);
    Word result = 0;
    Check(
        Evaluate(program.Instructions(), args, result) == Status::READY && result == expected,
        __LINE__);
    const auto code = program.Compile();
    if (native) {
        auto fn = code.Entry<NativeFunction>();
        Check(fn && fn(args[0], args[1], args[2], args[3]) == expected, __LINE__);
    }
}

}

/**
 * @brief Compiles once, changes host state and verifies both directions of data flow.
 * @param argc Argument count.
 * @param argv Any additional argument requires native execution.
 * @return Zero on success.
 */
int main(int argc, [[maybe_unused]] char** argv) {
    /*
     * An unavailable native backend must still accept valid translation inputs.
     */
    const bool native = CompileFunction({{Opcode::RETURN}}).GetStatus() == Status::READY;
    Check(native || argc == 1, __LINE__);
    HostInstructions(native);
    Program("return arg0*arg1+arg2-arg3;", 43, {6, 7, 3, 2}, native);
    Program(
        "let sum=0; while(arg0){ sum=sum+arg0; arg0=arg0-1; } return sum;", 5050, {100}, native);
    Program(
        "while(arg1){let t=arg0%arg1; arg0=arg1; arg1=t;}return arg0;", 21, {1071, 462}, native);
    Program("if(arg0>arg1){return arg0;}else{return arg1;}", 42, {7, 42}, native);
    Program("let x=0; while(1){x=x+1;if(x<6){continue;} break;}return x;", 6, {}, native);
    Program("return 1+2*3<<2;", 28, {}, native);
    Program("return i32(-7)/i16(2);", ToWord(-3), {}, native);
    Program("return u8(0xff+2);", 1, {}, native);
    Program("return f32(3.5)*f32(2);", ToWord(7.0f), {}, native);
    Program("return f64(i8(255))+2.5;", ToWord(1.5), {}, native);
    Program("return .25e+2 + 1.25e-1;", ToWord(25.125), {}, native);
    Program("return !(-0.0);", 1, {}, native);

    /*
     * Access raw host memory through an explicit integer address argument.
     */
    const std::uint32_t values[] = {7, 11, 24};
    Program("return arg0*arg1+arg2-arg3;", 43, {6, 7, 3, 2}, native);
    Program(
        "let sum=0;while(arg1){sum=sum+load_u32(arg0);arg0=arg0+4;arg1=arg1-1;}return sum;",
        42,
        {reinterpret_cast<Word>(values), 3},
        native);

    /*
     * Callbacks and bound addresses remain stable while their values may change.
     */
    double        scale     = 2;
    double        output    = 0;
    const int     constant  = -3;
    const Binding symbols[] = {
        Binding::Variable("scale", scale),
        Binding::Variable("output", output),
        Binding::Variable("constant", constant),
        Binding::Function<&Mix>("mix"),
        Binding::Function<&Tick>("tick"),
        Binding::Function<&Set>("set")};
    const auto simple = Compile(
        "output=scale*2.0;return output;",
        {Binding::Variable("scale", scale), Binding::Variable("output", output)});
    if (native) {
        const auto calculate = simple.Entry<NativeFunction>();
        Check(calculate && FromWord<double>(calculate(0, 0, 0, 0)) == 4 && output == 4, __LINE__);
    }
    const auto program = Translate(
        "set(0); if(0 && tick()){set(1);} if(1 || "
        "tick()){output=mix(scale,constant,1.5,arg0);}return output;",
        symbols);
    Check(!program.Error() && program.ResultType() == Type::F64, __LINE__);
    Word       result = 0;
    const Word args[] = {7};
    Check(
        Evaluate(program.Instructions(), args, result) == Status::READY &&
            FromWord<double>(result) == 2.5 && output == 2.5 && !calls,
        __LINE__);
    const auto code = program.Compile();
    if (native) {
        auto fn = code.Entry<NativeFunction>();
        Check(fn && FromWord<double>(fn(7, 0, 0, 0)) == 2.5 && !calls, __LINE__);
        scale = 4;
        Check(FromWord<double>(fn(7, 0, 0, 0)) == -3.5 && output == -3.5 && !calls, __LINE__);
    }

    /*
     * Reject malformed inputs without exposing any partial program.
     */
    for (auto invalid :
         {"",
          "return ;",
          "let x=1;",
          "break;return 0;",
          "constant=3;return 0;",
          "return mix(1);",
          "return unknown;",
          "return 0x;",
          "return 1.0%2;",
          "return set(1);",
          "if(1){return 2;}",
          "while(1){",
          "let x=1;let x=2;return x;"}) {
        const auto bad = Translate(invalid, symbols);
        Check(
            bad.Error() && bad.Instructions().empty() &&
                bad.Compile().GetStatus() == Status::INVALID_ARGUMENT,
            __LINE__);
    }
    /*
     * The typed wrapper must preserve its cached entry across ownership transfers.
     */
    Function<double(double, int)> typed(
        "output=scale*arg0+arg1;return output;",
        {Binding::Variable("scale", scale), Binding::Variable("output", output)});
    Function<int()> invalid("return arg0;");
    Check(!invalid && invalid.Error(), __LINE__);
    if (native) {
        scale = 3;
        Check(typed && typed(1.5, -1) == 3.5 && output == 3.5, __LINE__);
        auto moved = std::move(typed);
        scale      = 8;
        Check(!typed && moved && moved(1.5, -1) == 11 && output == 11, __LINE__);
        Function<int()> answer("return 42;");
        Check(answer && answer() == 42, __LINE__);
    }
    std::puts("Source and binding checks passed");
}
