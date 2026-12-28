# asm

[全部 205 条指令的操作数与功能说明](instructions.md) · [自动向量化与全指令性能](combine.md) · [SIMD 指令实现](simd.md) · [随机程序与逐阶段验证](random-validation.md)

C++20。在 xmake 目标中加入 `add_deps("asm")`。无需安装或链接 SLJIT。

## 启用优化

**默认关闭**。在编译时选择等级，同一个程序可以分别编译出不同版本。已发布的函数不再检查等级。

```cpp
#include "asm/function.h"

int main() {
    using namespace XOS::ASM;
    Function<int(int)> calculate("return arg0 + (10 + 20) * 2;", Optimization::BALANCED);
    return calculate && calculate(2) == 62 ? 0 : 1;
}
```

| 等级 | 工作内容 | 适用场景 |
| --- | --- | --- |
| `NONE` | 校验后直接交给原有编码器 | 默认、排查问题、作为对照 |
| `FAST` | 整数常量折叠、恒等式简化、删除空操作、自复制和无用常量 | 短程序、频繁重新编译 |
| `BALANCED` | 追加复制传播、局部死代码消除、直线代码寄存器复用、减少栈槽清零及后端指令选择 | 多次执行的常规函数 |
| `AGGRESSIVE` | 追加表达式合并、内存转发、局部变量提升、四路整数自动向量化、条件常量传播和循环优化 | 反复执行的数组运算、分支和循环 |

等级是可选的最后一个参数。显式传递 `Optimization::NONE` 与省略参数相同。使用时可按入口选择写法。

```cpp
using namespace XOS::ASM;
constexpr auto kLevel = Optimization::AGGRESSIVE;
auto code = Compile("return arg0 + 42;", kLevel);
auto source = Translate("return arg0 * 2;");
auto compiled = source.Compile(kLevel);
auto direct = CompileFunction({{Opcode::ADD, 0, 0, 1}, {Opcode::RETURN}}, kLevel);

Assembler program;
program.Emit({Opcode::ADD, 0, 0, 1}).Return();
auto native = program.Compile(kLevel);
Function<Word(Word, Word)> add(program, kLevel);

int bias = 2;
Function<int(int)> adjust("return arg0 + bias;", {Binding::Variable("bias", bias)}, kLevel);
```

- 编译入口借用原始指令，重写只发生在私有副本上。`Code::GetSize()` 返回实际发布的字节数，失败为零。
- 若要查看优化结果，可在可写的 `Instruction` 数组上调用 `auto view = OptimizeInPlace(array, kLevel);`。检查 `!view.empty()` 后把返回的有效前缀交给 `Evaluate` 或 `CompileFunction`。数组尾部不再属于程序，失败时原数组不变。原数组必须比视图存活更久。
- `Evaluate` 按传入指令执行。旧的五种 `Compile(Op)` 双参数编码和原始字节发布独立于寄存器指令优化。
- [优化原理、后端差异与性能实测](optimization.md) · [验证范围](validation.md)

## 让宿主和指令双向传值

下面把宿主传入的参数与变量相加，调用 C++ 函数，再把结果写回宿主。只编译一次，修改变量后可直接再次调用。

```cpp
#include "asm/function.h"

int Twice(int x) noexcept {
    return x * 2;
}

int main() {
    using namespace XOS::ASM;
    int bias = 1;
    int output = 0;
    Assembler program;
    program.Read(1, bias)
        .Emit({Opcode::ADD, 0, 0, 1})
        .Call<&Twice>(0)
        .Write(output, 0)
        .Return();
    Function<int(int)> calculate(program);
    if (!calculate) {
        return calculate.GetStatus() == Status::UNSUPPORTED ? 2 : 1;
    }
    if (calculate(20) != 42 || output != 42) {
        return 1;
    }
    bias = 2;
    return calculate(20) == 44 && output == 44 ? 0 : 1;
}
```

- 入口参数依次在 r0 至 r3，`Return()` 默认返回 r0。寄存器保存位模式，操作码和传参类型由编写者匹配。浮点数相加用 `F32_ADD` 或 `F64_ADD`。
- `Read(目标, 变量)` 读取当前值。`Write(变量, 来源)` 写回对应宽度的低位，禁止写入 const 变量。对象地址必须稳定，调用方负责生命周期和并发同步。
- `Call<&函数>(目标, 起点)` 和 `Call(binding, 目标, 起点)` 从连续寄存器取参数，起点默认 0。返回数值时写入目标，void 写入零。`TailCall(binding)` 可直接返回调用结果。寄存器形式最多容纳 32 个参数，结构体结果或更长参数列表用 `CallPacked(binding, 目标)` 或类型化源码入口。
- `Write` 和调用使用 r62 保存地址。写回来源不能为 r62。直接自由函数的起点为 0 至 58，成员函数和多参数调用还保留 r56 至 r59，输入须在 r56 之前。多参数寄存器调用借用 LOCAL 的前 `参数数目 × 8` 字节。具体约定见[宿主交互](instructions.md#宿主交互)。
- `Assembler` 默认容纳 64 条展开后的指令，可用 `Assembler<256>` 增大容量。容量不足或寄存器冲突时编译返回 INVALID_ARGUMENT。
- `program.Instructions()` 可交给 `Evaluate`，借用的指令视图随构造器销毁失效。编译成功后可销毁构造器。编译产物保留宿主地址，不能跨进程使用。只执行可信指令。

## 直接编译计算逻辑

只处理可信程序。绑定外部变量时，调用读取该对象的当前值，赋值直接写回原对象。编译完成后不再查找变量名。

```cpp
#include "asm/function.h"
#include <cstdio>

int main() {
    using namespace XOS::ASM;
    double scale = 2.0;
    double output = 0.0;
    Function<double(double)> calculate(
        "output = arg0 * scale; return output;",
        {Binding::Variable("scale", scale), Binding::Variable("output", output)});
    if (!calculate) {
        if (calculate.Error()) {
            std::fprintf(stderr, "%zu %s\n", calculate.Offset(), calculate.Error());
        }
        return calculate.GetStatus() == Status::UNSUPPORTED ? 2 : 1;
    }
    const double first = calculate(21);
    scale = 3;
    const double second = calculate(21);
    return first == 42 && second == 63 && output == 63 ? 0 : 1;
}
```

在循环外创建 Function，检查一次后反复调用。调用方负责变量存活与线程同步。
传入 const 对象时赋值会被拒绝。不能绑定临时值、volatile 对象或即将失效的地址。
调用失败的对象或已经移走的对象违反接口前置条件。

### 调用宿主函数

```cpp
#include "asm/function.h"

double Adjust(double input, int bias) noexcept {
    return input * 0.5 + bias;
}

int main() {
    using namespace XOS::ASM;
    Function<double(double)> run(
        "if (arg0 < 0) { return 0; } return adjust(arg0, 2);",
        {Binding::Function<&Adjust>("adjust")});
    return run && run(80) == 42 ? 0 : 1;
}
```

### 成员函数、捕获 Lambda、多参数和结构体

用 `Function<返回类型(参数类型...)>` 写出宿主签名。源码里用 `arg0`、`arg1`、`arg2` 依次引用输入。以下程序传入五个参数，先用捕获的折扣计算实际优惠，再调用对象的成员函数，按值返回新的购物车合计。

```cpp
#include "asm/function.h"

struct Total {
    double amount_;
    int items_;
};

class Cart {
public:
    Total Add(Total total, int count, double price, int discount, int fee) const noexcept {
        total.amount_ += count * price + fee - discount;
        total.items_ += count;
        return total;
    }
};

int main() {
    using namespace XOS::ASM;
    const Cart cart;
    int bonus = 1;
    const auto reduce = [&bonus](int discount) noexcept { return discount + bonus; };
    Function<Total(Total, int, double, int, int)> checkout(
        "return add(arg0, arg1, arg2, reduce(arg3), arg4);",
        {Binding::Method<&Cart::Add>("add", cart), Binding::Function("reduce", reduce)});
    if (!checkout) {
        return checkout.GetStatus() == Status::UNSUPPORTED ? 2 : 1;
    }

    const Total initial{10, 1};
    const auto first = checkout(initial, 3, 12.0, 2, 1);
    bonus = 3;
    const auto second = checkout(initial, 3, 12.0, 2, 1);
    return first.amount_ == 44 && second.amount_ == 42 && second.items_ == 4 &&
                   initial.amount_ == 10
               ? 0
               : 1;
}
```

| 要做的事 | 写法 |
| --- | --- |
| 绑定自由函数 | `Binding::Function<&Adjust>("adjust")` |
| 绑定成员函数 | `Binding::Method<&Cart::Add>("add", cart)` |
| 绑定捕获 Lambda | `Binding::Function("reduce", reduce)` |
| 原样转发给签名一致的回调 | `Function<int(int)> f(Binding::Function("reduce", reduce));` |
| 只产生副作用 | `Function<void(int)> f("save(arg0);", {save});` |

- **生命周期**。绑定借用对象和闭包。先创建具名对象，再创建函数，保证它们和引用捕获的变量在最后一次调用结束前有效且地址不变。闭包可用 `mutable`，成员函数可用 `const`。并发访问共享状态时由调用方同步。
- **签名**。回调声明为 `noexcept`，参数个数与类型在 C++ 编译时确定。支持固定签名自由函数、普通和 const 成员函数、具有单一调用签名的 Lambda 或函数对象。泛型 Lambda、重载调用运算符、C 的 `...` 和跨生成代码的异常展开不在此接口内。可以用具名的固定签名 Lambda 包装重载调用。
- **值类型**。支持除 bool 外的 8、16、32、64 位整数、float、double，以及可平凡复制且可平凡拷贝构造的结构体。函数可返回这些类型或 void。结构体按值进入和返回，内部按实际 C++ 类型检查，大小相同的不同结构体不能互换。源码可用 `let` 保存、传给其他回调、嵌套调用或直接返回。结构体局部值只读，字段计算和修改放在 C++ 回调内。结构体中的指针仍指向原对象，调用方负责其有效期。
- **参数个数**。类型化入口与回调已解除四参数限制，测试覆盖 80 个参数。原样转发可直接使用 `Function<签名>(binding)`。源码中的多参数调用按顺序计算实参，临时空间按同时存活的参数和结构体结果计，翻译时最多 8192 个 64 位字，超过后报告 `Call workspace exhausted`。另需容纳入口参数、C++ 调用栈和递归深度。每次调用使用自己的栈空间，适配器不在调用过程中查找名字或分配堆内存。
- **底层接口**。`NativeFunction` 的四字 ABI 保持不变。普通 `Translate` 仍以 r0 至 r3 为输入。手工调用 `TranslateTyped` 时先检查 `IsPacked()`，为扩展入口提供参数数组和 `Workspace()` 个临时字。通常直接用 `Function` 即可。

### 语言范围

- 使用 `let x = 表达式;` 声明局部变量，后续赋值保留初始类型。支持块作用域、花括号包围的 if/else 和 while、break、continue、return。非 void 函数的每条可达路径都需要返回值。void 函数可以写 `return;` 或直接结束。
- 支持整数、十六进制、十进制浮点字面量和显式转换 `i8/u8/i16/u16/i32/u32/i64/u64/f32/f64`。布尔结果用 0 和 1 表示。整数默认 u64，浮点默认 f64。窄整数参与运算时提升到 64 位，有符号与无符号整数混合时按有符号解释。浮点混合运算取浮点操作数中的最高精度。
- 支持 `+ - * / %`、位运算、移位、比较和短路逻辑。整数按位宽回绕，移位计数按位宽取模。整数除零商为零，余数为被除数。浮点转整数先饱和到 64 位有符号或无符号范围，再按目标宽度截断。NaN 转整数为零。
- `load_u32(arg0 + 4)` 等按字节地址读取，后缀可替换为上述十种类型。地址必须有效，调用方负责边界和对齐契约。程序可以读写宿主内存、调用代码或无限循环，禁止执行不可信输入。
- 源码层为局部变量和表达式临时值保留 52 个寄存器槽，多参数入口通过数组按需加载，语法嵌套上限 96。代码生成前拒绝未知变量、重复声明、不合法的调用参数和缺少返回值的路径。

## 用作编译器后端

前端既可调用 `Translate` 获取中间指令，也可直接构造指令。操作码及每条指令的语义见
`opcode.h`。操作数顺序为操作码、目标、左寄存器、右寄存器、立即数。示例计算从 1 到 n 的和。

```cpp
#include "asm/compiler.h"

int main() {
    using namespace XOS::ASM;
    using enum Opcode;
    auto code = CompileFunction({
        {CONSTANT, 2, 0, 0, 1},
        {LABEL, 0, 0, 0, 10},
        {JUMP_ZERO, 0, 0, 0, 20},
        {ADD, 1, 1, 0},
        {SUB, 0, 0, 2},
        {JUMP, 0, 0, 0, 10},
        {LABEL, 0, 0, 0, 20},
        {RETURN, 0, 1}
    });
    auto sum = code.Entry<NativeFunction>();
    return sum && sum(10, 0, 0, 0) == 55 ? 0 : 1;
}
```

`NativeFunction` 是四个 64 位输入和一个 64 位返回值的固定 ABI。使用
`ToWord` 和 `FromWord<T>` 传递浮点位模式。底层 CALL 和 TAIL_CALL 的目标必须匹配此 ABI。
程序最多 1,048,576 条指令，分支距离还受具体架构限制。前向和后向标签在发布前完成解析。
传入 `Evaluate(program, arguments, result)` 可显式使用可移植执行器。原生入口不可用时返回
UNSUPPORTED，不自动切换为解释执行。

- 64 个 64 位虚拟寄存器。r0 到 r3 接收参数，其余初始为零。r63 保存 ADC 和 SBB 的进位或借位。LOCAL 指向本次调用的 256 字节零初始化局部区。指针不得在返回或尾调用后继续使用。
- 支持 32/64 位整数运算、比较、溢出检查、宽乘法高半部、浮点数与整数转换、非对齐读写、原子操作、屏障和向量操作。原子地址必须指向类型匹配且满足 `std::atomic_ref` 对齐要求的存活对象。
- `VectorLayout(16, 4, 1)` 表示 16 字节向量、4 字节元素和下标 1。向量占用连续寄存器，按本机内存顺序解释。支持 8、16、32、64 字节向量以及 1、2、4、8 字节元素。
- 15 个原生后端都直接编码加减、与、或、异或及其 32 位形式。各后端可将短整数循环留在物理寄存器中，i386 需要 SSE2。ARM64 和 x86-64 的短函数可直接执行标量浮点、进位和原子操作。x86-64 发布前检查 POPCNT 和 FMA 能力。寄存器不足、向量组部分重叠或目标指令不支持时使用栈帧后端，必要时调用本地辅助函数。详见[优化器与性能](optimization.md)。
- 四路 32 位向量可由 ARM64 NEON、x86 系列 SSE2、ARM 和 Thumb NEON、LoongArch LSX、PowerPC64 VSX 及 s390x VX 等指令实现。部分操作以及无对应打包指令的目标使用逐通道指令。目标特性按编译选项选择，其他布局保留通用实现。各 Linux 测试配置的 21 个向量基准程序均无需调用操作表中的辅助函数。详见[测试范围与性能表](simd.md)。
- 与 SLJIT 的接口和语义不完全一致。尚未提供运行时推断的外部 ABI 调用、裸返回地址操作、可改写机器码、跨进程序列化、完整 CPU 特性探测或全架构的硬件 SIMD 指令选择。

## 原有双参数简易接口

```cpp
#include "asm/asm.h"
#include <cstdio>

int main() {
    using namespace XOS::ASM;
    auto code = Compile(Op::ADD);
    if (auto add = code.Entry<Binary>()) {
        std::printf("%u\n", static_cast<unsigned>(add(35, 7)));
        return 0;
    }
    return code.GetStatus() == Status::UNSUPPORTED ? 2 : 1;
}
```

`Binary` 的签名是 `uint32_t(uint32_t, uint32_t)`。支持 ADD、SUB、AND、OR、XOR。
多条指令按顺序更新左操作数，右操作数保持不变。加减按 32 位无符号整数回绕。

```cpp
auto code = Compile({Op::ADD, Op::XOR});
if (auto evaluate = code.Entry<Binary>()) {
    auto result = evaluate(35, 7);  // (35 + 7) ^ 7 = 45
}
```

运行时生成的操作列表也可通过 `std::span<const Op>` 传入。编译一次后可以反复调用。

## 检查当前进程

`XOS::ASM::IsCurrentSystemSupported()` 返回项目公共枚举 `XOS::SystemSupport`。
`SUPPORTED` 表示已选中函数后端且基础发布成功，`PARTIALLY_SUPPORTED` 表示仅支持原始字节或简易双参数接口，
`UNSUPPORTED` 表示未能发布可执行内存。探测会临时分配并释放内存，不调用生成的函数。
直接使用 Compile 时只需检查返回对象，无需提前探测。

## 发布已有机器码

包含 `asm/platform.h` 后，用 `auto code = Platform::Allocate(bytes)` 传入 `std::span<const std::uint8_t>`。构造完成即可释放输入。
用 `code.Entry<签名>()` 获取借用的函数指针，例如无参数函数使用
`code.Entry<int()>()`。仅传入可信的、位置无关的完整本机函数，调用约定、入口指令、
栈对齐、CPU 扩展及返回序列由调用方保证。ARM Thumb 构建使用 Thumb 入口。
本模块不解析或验证原始指令。错误的字节或签名可能导致进程崩溃。

每个 Code 独占一段映射。写入时使用 RW，完成后切换到 RX 并同步指令缓存。
失败时 Entry 返回空指针。禁止在释放或替换映射后继续使用借用指针。
移动所有权保持原地址，源对象变为 EMPTY。并发调用时需保证函数线程安全，
且最后一次调用结束前保持所有者存活。没有重新开放写入权限的接口。

## 目录

- `arch/<cpu>/encode.h` 各自定义本机参数、指令编码和返回序列。`arch/select.h` 依据目标编译器宏选择编码器。
- `platform/<os>/memory.h` 选择每个系统的内存实现。`platform.h` 提供统一分配入口，`platform/select.h` 负责系统识别，POSIX 系统共用 `platform/posix.h`。
- Wear OS 与 Android、iPadOS 与 iOS 各自共享编译器宏。可用项目的 `target_os` 指定 wearos、ipados 或 openharmony 以选择细分目录。

## 平台和架构

| 目标 | 行为 |
| --- | --- |
| Windows | VirtualAlloc、VirtualProtect 和 FlushInstructionCache |
| macOS | 匿名映射和 sys_icache_invalidate。要求进程允许 RW 转 RX |
| Linux、Android、Wear OS、HarmonyOS/OpenHarmony、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、Solaris、Haiku、Cygwin | 在编译器和系统支持时尝试 mmap、mprotect 和指令缓存同步 |
| BSD | 已识别的 BSD 平台使用上面的路径，未知目标返回 UNSUPPORTED |
| iOS、iPadOS、watchOS、tvOS、visionOS、AIX、Emscripten、WASI、Generic | 当前返回 UNSUPPORTED |

整数编码覆盖 x86/64、ARM A32/Thumb/AArch64、RISC-V 32/64、MIPS 32/64、
PowerPC 32/64、s390x、LoongArch64 和 SPARC 32/64。双参数接口只提供五种运算，完整的寄存器接口使用 CompileFunction。未实现的编码或 ABI 返回 UNSUPPORTED，
包括 arm64e、ARM64EC、PowerPC64 ELFv1、MIPS16、microMIPS 和大端 ARM 的整数编码。
原始字节入口独立于整数编码器。编译器、系统策略和宿主 ABI 共同决定实际可用性。
函数后端另要求受支持的 ABI，例如 ARMv7 或 Thumb-2、MIPS o32/n64、PowerPC64 ELFv2。

空输入或未知操作返回 INVALID_ARGUMENT。内存不足可返回 OUT_OF_MEMORY。
Windows 指令缓存同步失败返回 CACHE_ERROR。系统拒绝执行时返回 UNSUPPORTED。
不需要可执行内存的构建可显式指定 `--asm_stub=y`。

## 在仓库根目录验证

```sh
python3 benchmark/run-clean.py --asm_only=y
python3 benchmark/run-clean.py --asm_only=y --asm_stub=y
python3 benchmark/run-clean.py --asm_only=y -- xmake run nxr_asm_test require-native
```

最后一条要求实际执行，平台返回 UNSUPPORTED 时测试失败。

设计参考 [SLJIT 的 W^X 分配器](https://github.com/zherczeg/sljit/blob/master/sljit_src/allocator_src/sljitWXExecAllocatorPosix.c)。


## QEMU 跨架构测试

在安装了 QEMU 用户态模拟器和 C++20 编译器的 Linux 主机执行
`python3 benchmark/asm/qemu.py`。也可在 macOS 运行
`python3 benchmark/asm/qemu.py --export /tmp/asm-suite`，将生成的目录复制到
Linux 后执行 `sh /tmp/asm-suite/run.sh`。

测试逐个编译 arch 目录中的编码器，把实际输出的指令放入 Linux ELF 测试程序。
每个架构检查五种运算、组合表达式、分支函数、调用 ABI 及三档优化小程序，以进程退出码校验结果的低八位。
15 个架构目录各运行 13 项检查，共 195 项。新增整数探针和循环探针在客体内比较完整 64 位结果。
另见 [100 倍压力测试与 205 条操作码的 LLVM 对照](stress.md) 和 [整数内核基线](qemu-performance.md)。
完整操作码测试使用 benchmark/asm/compiler.cc 生成的目标平台程序，要求传入 require-native。

### 完整指令验证

```sh
python3 benchmark/asm/check-manual.py
python3 benchmark/run-clean.py --asm_only=y -- xmake run nxr_asm_compiler_test require-native
python3 benchmark/run-clean.py --asm_only=y -- xmake run nxr_asm_translation_test require-native
python3 benchmark/run-clean.py --asm_only=y -- xmake run nxr_asm_host_test require-native
python3 benchmark/run-clean.py --asm_only=y -- xmake run nxr_asm_optimization_test require-native
```

独立的交叉验证需要目标平台的 Linux 静态 C++20 工具链。下面以 ARM64 为例，编译器还可换成
`zig c++ -target aarch64-linux-musl`。输出目录可重复加入其他目标。

```sh
python3 benchmark/asm/build-linux-test.py arm64 /tmp/asm-full -- aarch64-linux-gnu-g++
python3 benchmark/asm/qemu.py --full-dir /tmp/asm-full --export /tmp/asm-suite
```

把生成的测试目录放到有 QEMU 用户态模拟器的 Linux 系统，执行 `sh /tmp/asm-suite/run.sh`。
检查输出包含对应的 `PASS full-arm64`、`PASS random-arm64` 和 `PASS host-arm64`，并且脚本退出码为零。完整测试要求每个公开操作码
都出现在已验证的程序中，另检查无效程序、分支解析、调用约定、特殊浮点值和原子操作。
测试覆盖情况见 [验证记录](validation.md)。
