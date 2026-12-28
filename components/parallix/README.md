# Parallix

用 C++20 表达并行计算。**构造 `Computer` 时选设备，之后用同一个对象执行计算。** 换后端只改设备参数。

项目正处于第一阶段，目标是用 C++ 覆盖 NVIDIA Warp 的计算与运行时能力。[验收矩阵](warp-coverage.md)仍有未完成项。第二阶段将直接接入 Warp Python 源码，目前不能运行现有的 `@wp.kernel` 脚本。

[显卡常驻数组](#让数据留在显卡上) · [选择设备](#枚举设备和指定显卡) · [PyTorch 接入实验](pytorch-research.md)

## 先跑一个数组

在 xmake 目标里加 `add_deps("parallix")`。这个完整示例只依赖公开头文件和标准库。

```cpp
#include <parallix/parallix.h>

int main() {
    using namespace XOS::Parallix;

    Computer computer(Backend::CPU);
    auto squares = computer.Map({1, 2, 3}, [](auto x) { return x * x; });
    auto values = squares.Get();  // {1, 4, 9}
    return values[2] == 9 ? 0 : 1;
}
```

先选设备，再写公式，最后按需取结果。用 Apple GPU 时把 `Backend::CPU` 换成 `Backend::METAL`。只做逐元素计算时，写一个 lambda 就够了。

```cpp
auto add = [](auto x, auto y) { return x + y; };
auto sums = computer.Map({1, 2, 3}, {4, 5, 6}, add);
auto shifted = computer.Map(sums, {1, 1, 1}, add);
auto values = shifted.Get();  // {6, 8, 10}
```

`Map` 的最后一个参数是公式，前面依次放输入。单输入和双输入可以直接用花括号。任意数量的输入可以混用等长的 FP32 设备数组、`vector`、`array`、C 数组和 `span`。主机输入在调用时上传，设备输入直接绑定，输出始终是设备句柄。公式中间值留在同一个内核里。只在需要主机数据时调用 `Get()`。

**迁移旧代码**。原来 `computer.Map(host, fn)` 直接返回主机向量。现在可写 `computer.Map(host, fn).Get()`，或显式用 `computer.MapHost(host, fn)`。同步的独立函数也改名为 `MapHost`。双精度数组和带 `MathMode` 的主机计算使用 `MapHost`。目前常驻句柄只支持 FP32。

### 让数据留在显卡上

重复使用一个输入时，用 `Upload` 上传一次，之后直接传设备句柄。**调用 `Get()` 时才把指定结果取到主机。** 以下示例只用一个公开头文件。

```cpp
#include <parallix/parallix.h>

int main() {
    using namespace XOS::Parallix;

    Computer gpu(Backend::METAL);
    auto x = gpu.Upload({1, 2, 3});
    auto y = gpu.Map(x, [](auto v) { return v * 2.f; });
    auto z = gpu.Map(x, y, [](auto a, auto b) { return a + b; });
    auto result = z.Get();  // {3, 6, 9}
    return result[2] == 9.f ? 0 : 1;
}
```

`x`、`y`、`z` 是 [DeviceArray](core/device-array.h) 句柄。复制句柄共享同一块存储。取出的 `result` 是独立的 `std::vector<float>`，修改它不会影响 `z`。读取后仍可用 `z` 继续算，也可一直不取出中间结果。

```cpp
auto state = gpu.Iterate(y, 100, [](auto v) { return v + 1.f; });
auto final = state.Get();  // {102, 104, 106}
```

每个元素独立重复同一个公式时，用 `Iterate(输入, 步数, 公式)`。图只录制一次，整段循环只需一次内核提交，输入保持原值，结果保留输入形状。可以把返回的句柄传给下一次 `Iterate` 或 `Map`。零步返回独立副本，不录制公式。步数必须在 0 到 4,294,967,295 之间，实际运行时间受设备限制。每步需要读取其他元素更新后的值时，使用[任务图](#构建并重复启动计算图)分开调度。

- `Upload` 也接受 `vector`、`array` 和 `span`。`gpu.Zeros(n)` 创建长度为 n 的零数组。`gpu.Write(y, values)` 在原存储上更新全部元素，所有别名都能看到变化。
- `y.Size()` 只查长度。`y.Get(destination)` 写入等长主机数组或 `span`。`gpu.Read(y)` 与 `y.Get()` 一样会回读，另检查所属设备上下文。`gpu.Synchronize()` 仅等待，不复制数组。
- 同一个 `Computer` 或它的副本可以复用句柄。两个独立创建的 `Computer` 即便选择同一张卡也不能混用句柄。最后一个句柄释放后，已提交的工作仍能安全完成。保存结果句柄就能在原 `Computer` 离开作用域后读取它。
- `Map` 返回 `std::array` 表达式时可以用结构化绑定接收多个设备数组。对固定公式反复迭代，预先构建一次内核并用 `gpu.Run(kernel, x)` 原地更新可省去每轮重新录图和分配输出。多个参数按声明顺序传入，例如 `gpu.Run(layer, {input, weights, bias, output})`。不同长度的权重、偏置和中间结果可以跨次复用。
- 用 `gpu.SupportsDeviceArrays()` 查询支持。当前支持一至四维 FP32 视图，已在 CPU、两种 CPU JIT、Metal、Vulkan、WebGPU（Dawn）和 OpenCL 验证。CUDA、HIP、Level Zero 和 DirectX 12 已接入常驻分配，尚缺对应硬件实测。张量专用后端会拒绝创建句柄。普通设备数组的 `Run` 和 `Map` 拒绝会同步下载日志的打印和断言内核。`Tape.Map` 支持[延迟读取打印结果](#延迟读取打印结果)。需要主机日志时，显式用 `MapHost` 或将可写主机数组传给 `Run`。主机输出绑定仍按同步调用处理。

设备数组支持切片、转置和翻转。下面从两行数据各取第 2、4 列，再交换行列。中间视图只改变布局信息。

```cpp
auto matrix = gpu.Upload({1, 2, 3, 4, 5, 6, 7, 8}).Reshape({2, -1});
auto columns = matrix.Slice(1, 1, 2, 2).Transpose();
auto squares = gpu.Map(columns, [](auto v) { return v * v; });
auto values = squares.Get();  // {4, 36, 16, 64}
```

- `Shape()`、`Strides()` 和 `IsContiguous()` 只读元数据。步长以元素计，轴号从 0 开始。`Slice(axis, first, count, step)` 的第三项是元素个数。`Flip(axis)` 反转轴，`Transpose()` 默认反转轴顺序，也可以指定两个轴交换或完整排列。
- `Reshape` 需要连续布局，最多推断一个 `-1` 维度。`Contiguous()` 对连续视图直接共享存储，其他布局在设备上打包。`Clone()` 始终在设备上创建独立副本。`Get()` 只取当前视图的逻辑元素。
- `gpu.Write(columns, data)` 只改对应位置，原矩阵随之更新。`Broadcast(axis, count)` 把长度为 1 的轴扩展成只读视图。多个视图可以同时读取同一分配。只要有一个绑定可写，就禁止其他绑定与它共用这块分配。

GPU 提交按队列顺序执行，读取会等待该上下文先前的提交。队列积压时可等待最早的工作来限制资源占用。编译、分配、诊断和显式写入也可能阻塞。内核参数仍按次传递。Metal 和 Vulkan 使用映射的原生缓冲区，WebGPU 和 OpenCL 使用设备缓冲区。驱动决定实际物理驻留位置。`ArrayTransfers()` 统计显式数组的逻辑读写字节、驻留树显式下载字节和原生直接绑定数，不计参数、清零或驱动内部流量。

Apple M4 上的 Metal、Vulkan（MoltenVK）、Dawn 和 OpenCL 各自连续执行 256 次相互依赖的内核，直接绑定 384 次。4,097 个 FP32 元素只上传 16,388 字节，首次读取前回读为零，取出指定数组后为 16,388 字节。另取 3 个元素逐步加一，连续调用 1,024 次 `Map` 需要 1,024 次提交和 2,048 次绑定。改用 `Iterate` 后只需要 1 次提交和 2 次绑定。两者中间数组传输均为零，末次 `Get()` 返回 12 字节。CPU、两种 CPU JIT 和软件 Vulkan（SwiftShader）也通过了相同的数值与生命周期检查。

运行[常驻数组测试](../../benchmark/parallix/device-array.cc)时，按下文构建说明启用目标后端。测试遍历构建中可用的通用设备。

```sh
python3 benchmark/run-clean.py --parallix_only=y -- bash -ec 'xmake build parallix_device_array && xmake run parallix_device_array'
```

将上述测试的标准输出保存为 `/tmp/parallix-device.log` 后，可用 `python3 -I benchmark/parallix/device-tape-check.py /tmp/parallix-device.log --require CPU` 复核每个设备报告的 Tape 比较字数、传输量和提交次数。可重复指定 `--require` 来检查是否缺少预期设备。逐字比较在 C++ 测试运行时完成。

在安装 `warp-lang==1.20.1` 和 NumPy 的环境中，运行下列命令可分别用 Warp CPU 更新[视图参考](../../benchmark/parallix/device-view-reference.py)和[自动微分参考](../../benchmark/parallix/device-tape-reference.py)。常规测试直接读取仓库内的十六进制结果，不依赖 Python 运行时。

```sh
python3 -I benchmark/parallix/device-view-reference.py
python3 -I benchmark/parallix/device-tape-reference.py
python3 -I benchmark/parallix/device-iterate-reference.py
```

### 双精度数组

沿用上例的 `computer`，再包含 `<cassert>`。下面第一个值只比 1 大一个双精度舍入单位，转成单精度会丢掉这部分。

```cpp
const std::vector<double> precise{0x1.0000000000001p0, -2.0};
const auto delta = computer.MapHost(precise, [](auto x) { return x - 1.0; });
assert(delta[0] == 0x1p-52);
```

用同一份数组求向量平方长度对输入的导数。在文件开头加上 `<parallix/core/nodes/linear.h>` 和 `<parallix/core/nodes/gradient.h>`。这里向量的两个分量是 x 和 2x，所以平方长度是 5x²，导数是 10x。

```cpp
const auto slopes = computer.MapHost(precise, [](auto x) {
    const auto v = Vec({x, x * 2.0});
    return Grad(Dot(v, v), x);
});
assert(slopes[1] == -20.0);
```

双精度支持加减乘除、融合乘加、余数、开方、比较、取整、插值和部分反向求导。[31 个标量重载](../../benchmark/parallix/float64-reference.py)中有 18 个带梯度样例。[另有 216 个双精度程序](../../benchmark/parallix/shaped-layout.py)核对向量、矩阵及六维空间运算，包含点积、归一化、矩阵乘法、2 至 4 阶求逆与行列式。双精度原子更新和跨设备超越函数仍有缺口。

CPU、asm CPU JIT 和 LLVM CPU JIT 可以直接计算双精度三角函数、指数、对数等 [20 个函数及其梯度](warp-coverage.md#合并双精度标量结果)。在文件开头包含 `<array>`、`<parallix/core/nodes/math.h>`、`<parallix/core/nodes/scalar.h>` 和 `<parallix/core/nodes/gradient.h>`，然后把 `MathMode::WARP_CPU` 作为第一个参数传给 `MapHost`。

```cpp
const auto [value, slope] = computer.MapHost(MathMode::WARP_CPU, precise, [](auto x) {
    const auto y = Sin(Exp(x));
    return std::array{y, Grad(y, x)};
});
```

这里每个输入得到一个函数值和一个导数。默认模式下，双精度 `Sin` 和 `Exp` 会在建图时报错。在 GPU 上指定 `WARP_CPU` 也会报错，设备不会自动改变。

需要在自定义内核里构造双精度节点时，包含 [float64.h](core/nodes/float64.h)。用 `Float64(value)` 生成常量或转换节点，`Float(value)` 转回单精度。每个值在设备上用低字在前的两个 `u32` 表示。`LoadFloat64` 和 `StoreFloat64` 的下标按双精度元素计数。越界读取返回正零，越界写入忽略。两个字的写入不具备整体原子性，每个输出位置必须由一个线程独占。

默认的[可移植实现](core/ir/float64-arithmetic.cc)将尾数、指数和舍入过程都展开为目标设备上的整数操作，不用原生 FP64 指令。这样也能在缺少双精度的设备执行，代价是计算图较大，除法、开方和余数尤其耗时。[双精度代码生成](core/ir/float64-lowering.cc)直接展开短表达式。连续的长表达式每批最多 128 次运算，在线程私有存储中复用中间结果，批次之间无需读回 CPU。可移植模式尚未实现的双精度函数（例如 `Sin` 和 `Exp`）会报错。需要这些函数时，请显式选用 CPU 后端和 `MathMode::WARP_CPU`。

### 一次得到多个结果

沿用上例的 `computer`，再包含 `<array>`。给出位置、速度和加速度，返回半秒后的位置和速度。

```cpp
const std::vector<float> initialPosition{1, 2, 3};
const std::vector<float> initialVelocity{2, 4, 6};
const std::array acceleration{4.0f, 0.0f, -4.0f};

const auto [nextPosition, nextVelocity] = computer.Map(
    initialPosition, initialVelocity, acceleration, [](auto p, auto v, auto a) {
        const auto speed = v + a * 0.5f;
        return std::array{p + speed * 0.5f, speed};
    });
```

`nextPosition.Get()` 为 `{3, 4, 5}`，`nextVelocity.Get()` 为 `{4, 4, 4}`。用 `std::array{...}` 返回多个表达式，按顺序解包。中间的 `speed` 留在同一内核中，整次调用只提交一次。每次 `Map` 执行一次 C++ 回调来记录计算图，线程数由输入长度推导。长度不一致会在回调之前报错。空数组仍录制一次，返回空结果。

`Map` 为每个输出分配独立设备数组，同时重复使用同一个设备视图只占一个输入绑定。显式调用 `MapHost` 时输入可以来自同一段内存，运行时会为各列准备独立存储。此时单精度的同序号输入和输出共用一个绑定，所需数组绑定数取输入和输出个数的较大值。双精度的所有列共用一个按列排列的字缓冲区。两者都受所选设备的资源限制。需要原地写入、跨线程访问或多次重放时，见[构建并重复启动计算图](#构建并重复启动计算图)。

## 枚举设备和指定显卡

以下片段沿用上例的命名空间。枚举全部设备时，额外包含 `<iostream>` 用于打印。

```cpp
for (const auto& device : Devices()) {
    std::cout << Name(device.backend_) << " [" << device.index_ << "] "
              << device.name_ << '\n';
}
```

| 要做的事 | C++ 写法 |
| --- | --- |
| 列出能发现设备的后端 | `Backends()` |
| 判断是否只支持专用张量图 | `IsTensorBackend(device.backend_)` |
| 枚举 OpenCL 设备 | `Devices(Backend::OPENCL)` |
| 只列出 CUDA 卡 | `Devices(Backend::CUDA)` |
| 使用枚举得到的设备 | `Computer computer(device);` |
| 使用第一张 Metal 卡 | `Computer computer(Backend::METAL);` |
| 使用第一张 AMD HIP 卡 | `Computer computer(Backend::HIP);` |
| 使用第一张 Intel Level Zero 卡 | `Computer computer(Backend::LEVEL_ZERO);` |
| 使用第二张 CUDA 卡 | `Computer computer(Backend::CUDA, 1);` |
| 用 asm 生成本机代码 | `Computer computer(Backend::CPU_JIT);` |
| 用 Clang 和 LLVM 优化本机循环 | `Computer computer(Backend::CPP_JIT_LLVM);` |
| 查看当前设备 | `computer.Target()` |

需要 `Map`、BVH、原子操作或任意控制流时，用 `!IsTensorBackend(device.backend_)` 筛选通用设备。专用张量设备目前只接收下文的 `Dense`。目录 `cpu-jit-llvm` 沿用公开枚举 `Backend::CPP_JIT_LLVM` 和日志名称 `cpp-jit-llvm`。

序号按后端从零开始。同一张物理卡可能经多个 API 出现。构造时会初始化所选后端并检查卡号，失败会抛出异常，不会自动转到 CPU。复用同一个 `Computer` 可以复用其设备上下文。复制对象时共享底层资源。一次性调用仍可使用 `MapHost(x, expression, device)`，它内部会构造一个临时 `Computer`。

## 构建并重复启动计算图

需要原地修改数组时，直接创建一次 `Kernel`，再用 `Run` 重复执行。下面用开头的 `computer` 和同一个公开头文件。

```cpp
const Kernel twice([] {
    const auto x = Buffer("x");
    const auto i = Tid();
    x.Store(i, x[i] * 2);
});

auto x = computer.Upload({1, 2, 3});
computer.Run(twice, x);
computer.Run(twice, x);
auto result = x.Get();  // {4, 8, 12}
```

每次启动时需要传入不同的参数，可以用 `Param`。下面用主机数组接收同步结果，额外包含 `<vector>` 和 `<span>`。

```cpp
const auto scale = Kernel([] {
    const auto x = Buffer("x");
    const auto factor = Param("factor");
    const auto i = Tid();
    x.Store(i, x[i] * factor);
});

std::vector<float> values{1, 2, 3};
computer.Run(scale, values, {2.0f});
computer.Run(scale, std::span{values}, {3.0f});
```

结果为 `{6, 12, 18}`。`Input` 声明只读数组，`Buffer` 声明可写数组，`Param` 声明运行时标量。`Run` 同步执行，按各类参数的声明顺序绑定。传普通数组时从第一个数组推导线程数，要求 float 数组等长且内存不重叠。只读数组可以用任意 u32 节点取值，越界返回零。可写数组限制在当前线程的 `Tid()`。

### 对照 Warp CPU 的标量数学

默认使用 `MathMode::PORTABLE`，适合需要在不同设备启动的图。对照本机 Warp CPU 的单精度或双精度数学函数时，可在建图时指定 `MathMode::WARP_CPU`。额外包含 `<parallix/core/nodes/scalar.h>`。

```cpp
const auto logarithm = Kernel([] {
    const auto x = Buffer("x");
    x.Store(Tid(), Log10(x[Tid()]));
}, MathMode::WARP_CPU);
std::vector<float> values{1, 10, 100};
computer.Run(logarithm, values);
```

该例把数组改为 `{0, 1, 2}`。此选项让 CPU、asm CPU JIT 和 Clang/LLVM JIT 使用主机数学函数。非 CPU 设备会拒绝这类图，不会改用 CPU。两种模式的编译缓存分开。不同系统的数学库可能产生不同结果，已测范围见[单精度专项](#单独检查单精度标量与梯度)和[双精度专项](#单独检查双精度数学)。

### 直接借用内存

`MapHost` 接受 `std::span<const float>` 和 `std::span<const double>`。原地计算可直接传 `vector`、`array`、C 数组、固定或动态长度的 `std::span<float>`。已有指针和长度时用 `std::span<float>{ptr, count}`。下例只修改中间三个元素，首尾保持原值。

```cpp
float padded[]{-1, 1, 2, 3, -1};
auto middle = std::span{padded}.subspan<1, 3>();
computer.Run(scale, middle, {2.0f});
```

多个数组可以写 `computer.Run(kernel, {x, y})`，也可以把现成的 `std::vector<std::span<float>>` 或 `std::span<const std::span<float>>` 直接传给 `Run`。标量参数同样可传 `std::span<const float>`。C++20 [类型约束](core/array-binding.h)在编译期选择单数组或绑定列表，绑定不复制元素。借用范围在同步调用结束前必须有效。GPU 上传、结果回读和 `Map` 返回的新数组仍有各自的存储成本。不同长度、转置和带步长的切片用 `View`。

### C++ 表达式和中间表示

`Kernel([] { ... })` 在构造时执行一次 C++ 回调，也可以写成 `const Kernel scale([] { ... });`。回调可以捕获只允许移动的对象，内核不会保留回调。比如 `x[i] * factor` 会先记录一次读取，再记录一次乘法。`Value` 是录制期间的临时句柄，[Kernel](core/ir/kernel.h) 保存有类型的[指令序列](core/ir/node.h)，其中包括数据依赖、读写顺序和控制流。`CPU` 解释执行这份 IR，`CPU_JIT` 用仓库里的 asm 模块生成本机指令，`CPP_JIT_LLVM` 生成 C++20 内核并调用 Clang 的 LLVM 优化器编译，GPU 后端把它转换成各自的程序。C++ 的普通 `if` 在录制时决定分支，依赖设备数据的分支使用 `If`。

同一个 GPU 或 CPU JIT `Computer` 及其副本共享[编译缓存](core/program-cache.h)，最多保留最近使用的 8 个程序。相同指令、类型、常量和绑定布局可复用编译结果。每次 `Run` 都重新绑定数组、表和参数。频繁变化的值可用 `Param`，写成不同的字面量会生成不同的图。程序缓存不保留输入数据，[设备数组](#让数据留在显卡上)独立持有存储，独立构造的 `Computer` 各有自己的缓存。

### 用两种方式构建同一个内核

现有节点写法保持不变。需要从其他前端生成指令时，额外包含 `<parallix/core/ir/builder.h>`。以下两种写法计算逐元素平方。

```cpp
const auto square = Kernel([] {
    const auto input = Input("x");
    const auto i = Tid();
    const auto x = input[i];
    const auto y = x * x;
    Buffer("out").Store(i, y);
});

IR::Builder b;
const auto input = b.Add({Op::INPUT, {}, "x"});
const auto i = b.Add({Op::TID});
const auto x = b.Add({Op::LOAD, {input, i}});
const auto y = b.Add({Op::MUL, {x, x}});
const auto output = b.Add({Op::BUFFER, {}, "out"});
b.Add({Op::STORE, {output, i, y}});
const auto direct = b.Compile();

auto data = computer.Upload({2.f, -3.f});
auto result = computer.Zeros(2);
computer.Run(direct, {data, result});  // 也可传 square
auto host = result.Get();             // {4, 9}
```

已有指令列表可以直接调用 `IR::Compile(std::span<const IR::Instruction>)`。ID 从零开始，按插入顺序引用前面的值。写操作没有返回值。用 `b.Float(2.f)` 添加浮点常量，用 `b.Call("grad", {y, x})` 求导。查看 `direct.Graph().Nodes()` 可得到优化后指令的只读视图，使用期间须保留内核。

两条路径共用类型校验、求导和[图优化](core/ir/opt/optimize.cc)。优化包括无符号常量折叠、特定的二次幂除余简化、公共表达式复用和无用表达式删除。显式入口目前支持基础标量、索引、数组读写、局部变量、选择、单结果及多结果命名调用、多个输入同时求导。支持下方的结构化控制流，部分资源的声明和专用操作仍需用节点入口。跨语言 ABI 尚未开放。用 `parallix_ir` 运行[等价测试](../../benchmark/parallix/ir.cc)。

### 显式 IR 的多结果与求导

`Call` 省略第三个参数时返回一个值句柄。需要多个分量时指定数量，用 `Result` 按零起始下标取值。指定零表示仅执行副作用。比如下面用一次调用取得二维线程坐标。

```cpp
IR::Builder grid;
const auto axes = grid.Call("tid", {}, 2);
const auto row = grid.Result(axes, 0);
const auto col = grid.Result(axes, 1);
```

求多个输入的梯度时，用 `Gradients` 一次反传，按输入顺序得到 ID。下面的独立示例在设备上计算 `loss = x*x*weight` 的两个偏导。结果是 `dx = 2*x*weight` 和 `dw = x*x`。省略第三个参数时，标量输出的上游梯度默认为 1。

```cpp
IR::Builder graph;
const auto input = graph.Add({Op::INPUT, {}, "x"});
const auto i = graph.Add({Op::TID});
const auto x = graph.Add({Op::LOAD, {input, i}});
const auto weight = graph.Add({Op::PARAM, {}, "weight"});
const auto y = graph.Add({Op::MUL, {x, x}});
const auto loss = graph.Add({Op::MUL, {y, weight}});
const auto gradients = graph.Gradients(loss, std::array{x, weight});
const auto dx = graph.Add({Op::BUFFER, {}, "dx"});
const auto dw = graph.Add({Op::BUFFER, {}, "dw"});
graph.Add({Op::STORE, {dx, i, gradients[0]}});
graph.Add({Op::STORE, {dw, i, gradients[1]}});

auto data = computer.Upload({2.f, -3.f});
auto gx = computer.Zeros(2);
auto gw = computer.Zeros(2);
computer.Run(graph.Compile(), {data, gx, gw}, {4.f});
// gx.Get() 为 {16, -24}，gw.Get() 为 {4, 9}
```

使用原始指令时，`CALL` 的 `results_` 声明结果数量。`RESULT` 的唯一输入引用该调用，`bits_` 指定分量下标。未指定上游梯度时使用 `gradients`，参数依次为输出和各求导目标。有上游梯度时使用 `vjp`，参数依次为输出、上游梯度和各求导目标。多结果调用本身不能充当标量。不同分量共享同一次录制，不触发额外的设备回读。

### 显式 IR 的分支和循环

用 `IF`、`LOOP` 或 `WHILE` 开始一个块，用 `END` 结束最内层的块。录制器计算跳转位置，前端只需按程序顺序提供指令。

| C++ 节点 | 显式指令 | 语义 |
|---|---|---|
| `If(condition, body)` | `IF(condition) … END` | 条件必须为布尔值，只有满足条件的线程进入 |
| `ForEach(body)` | `j = LOOP … END` | 每个线程遍历整个逻辑范围，循环下标 `j` 只能在循环中使用 |
| `While(condition, body)` | `WHILE … TEST(condition) … END` | 每次迭代先重新计算条件，再判断是否进入循环体 |
| `Local`、`Get`、`Set` | `LOCAL`、`GET`、`SET` | 局部变量在声明块内可见，读取结果是当时的快照 |

例如下面计算每个位置的前缀和。它用来说明嵌套作用域，每个线程都遍历全部输入，大数组应优先考虑并行扫描。

```cpp
IR::Builder g;
const auto x = g.Add({Op::INPUT, {}, "x"});
const auto out = g.Add({Op::BUFFER, {}, "out"});
const auto i = g.Add({Op::TID});
const auto sum = g.Add({Op::LOCAL, {g.Float(0.f)}});
const auto j = g.Add({Op::LOOP});
const auto include = g.Add({Op::LE, {j, i}});
g.Add({Op::IF, {include}});
const auto old = g.Add({Op::GET, {sum}});
const auto item = g.Add({Op::LOAD, {x, j}});
const auto next = g.Add({Op::ADD, {old, item}});
g.Add({Op::SET, {sum, next}});
g.Add({Op::END});
g.Add({Op::END});
const auto value = g.Add({Op::GET, {sum}});
g.Add({Op::STORE, {out, i, value}});
auto kernel = g.Compile();
```

每个 `WHILE` 必须有且只有一个直接属于它的 `TEST`。依赖迭代状态的 `GET` 应放在 `WHILE` 与 `TEST` 之间。在块内创建的 ID 不可传到兄弟块或块外。需要带出结果时，像上例一样在外面声明 `LOCAL`，在块内写入。使用分支或循环不意味着自动微分支持任意可变状态。完整的三层嵌套示例见[控制流对照测试](../../benchmark/parallix/ir.cc)。

### 显式 IR 的只读表和原子缓冲区

额外包含 `<parallix/core/dispatch.h>` 和 `<array>`。通过 `Op::TABLE` 绑定只读的 32 位字表。`AtomicBuffer` 接受独立于启动线程数的字数。下面统计表中偶数和奇数的数量，额外启动的线程由 `IF` 排除。

```cpp
IR::Builder g;
const auto words = g.Add({Op::TABLE, {}, "words"});
const auto counts = g.AtomicBuffer("counts", 2);
const auto i = g.Add({Op::TID});
const auto length = g.Add({Op::TABLE_SIZE, {words}});
const auto inside = g.Add({Op::LT, {i, length}});
g.Add({Op::IF, {inside}});
const auto item = g.Add({Op::READ_WORD, {words, i}});
const auto bucket = g.Add({Op::BIT_AND, {item, g.UInt(1)}});
g.Call("atomic_add", {counts, bucket, g.UInt(1)});
g.Add({Op::END});

const std::array<std::uint32_t, 5> data{1, 5, 8, 9, 12};
std::array<std::uint32_t, 2> bins{};
const std::array tables{std::span<const std::uint32_t>(data)};
const std::array outputs{std::span<std::uint32_t>(bins)};
computer.Run(g.Compile(), Dispatch{8, {}, {}, {}, tables, outputs});
// bins 为 {2, 3}
```

上例用主机缓冲区同步检查结果。`ATOMIC_LOAD` 在图内读取当前值。`Call("atomic_cas", {target, index, expected, replacement})` 返回更新前的字。多个线程竞争同一地址时，返回旧值的先后顺序取决于调度。跨设备测试只比较确切定义的结果，例如独占地址的旧值和所有整数累加完成后的总和。

如果要按行重排一个二维整数数组，可把行号表绑定到第 0 轴。下面每个线程给映射后那一行的第 0 列加一。调用方提供 74 个存储字和 37 个行号，启动 37 个线程。

```cpp
IR::Builder g;
const auto cells = g.AtomicBuffer("cells", {37, 2}, ScalarType::I32);
const auto rows = g.Add({Op::TABLE, {}, "rows"});
const auto view = g.IndexedAtomic(cells, rows);
const auto i = g.FromWords(ScalarType::I32, g.Add({Op::TID}));
const auto j = g.FromWords(ScalarType::I32, g.UInt(0));
const auto one = g.FromWords(ScalarType::I32, g.UInt(1));
g.Call("atomic_add", {view, i, j, one});
const auto kernel = g.Compile();
```

- 直接提交 `ATOMIC_BUFFER` 时，用 `name_` 指定绑定名，原始字缓冲区填正的 `bits_` 字数，类型化缓冲区改填 `element_` 和一至四维 `shape_`。只读表与原子缓冲区按各自的声明顺序绑定。
- `Array(storage, shape, type, offset)` 创建视图，偏移可省略。`Zeros(shape, type)` 创建线程私有数组。`LOAD`、`STORE` 和 `ATOMIC_LOAD` 按维度依次接受坐标，写入值放在最后。
- `FromWords` 按位解释原始字，`Word` 取回指定位段。64 位标量按低字、高字排列。共享原子缓冲区每个元素占一个 32 位字。8 位和 16 位整数可用于坐标及私有存储，当前不支持对它们做原子更新。
- `atomic_grad_add`、`atomic_grad_sub`、`atomic_grad_min`、`atomic_grad_max` 依次接收目标、坐标、操作数和上游梯度。支持的操作随元素类型变化，见[半精度测试](../../benchmark/parallix/atomic16.cc)。

### 关闭公共 IR 优化

默认开启。通过同一个 `KernelOptions` 控制单个内核。对照调试时可直接写成下面这样。

```cpp
const KernelOptions debug{.optimize_ = false};
const auto baseline = Kernel([] {
    const auto i = Tid();
    const auto x = Input("x")[i];
    Buffer("out").Store(i, x * x);
}, debug);
const auto fromList = b.Compile(debug);
const auto fromSpan = IR::Compile(b.Instructions(), debug);
const auto values = computer.MapHost(debug, host, [](Value x) { return x * x; });
```

关闭后跳过 `core/ir/opt`，仍执行类型检查、求导和必要的数学展开。驱动、LLVM 和设备编译器有各自的优化策略。公共优化不会重新排列浮点运算或引入隐式 FMA。浮点常量仅预计算能精确表示的正规结果。临时表按图大小分配，优先使用 4 KiB 栈空间，其次复用每线程最多 256 KiB 的内存块，更大的临时块随本次编译释放。

`parallix_ir_stress` 用四个工作线程比较 100 万张随机小图优化前后的输出位模式。该测试使用独立的标量解释器。与 NVIDIA Warp 的直接对照另由 `gradient-stress.py` 产生参考结果，使用同一批程序分别验证开启和关闭优化时的前向值及三个输入梯度。

### 多维索引

额外包含 `<array>` 和 `<parallix/core/nodes/index.h>`。用 `Dispatch` 指定 1 到 4 个维度，维度乘积必须等于线程数。`Tid()` 为线性下标，`Tid(axis)` 为指定轴坐标，最后一维变化最快。`Tid<N>()` 按 Warp 的解包方式取前 N 个坐标，例如四维启动时，`Tid<2>()` 取得前两维。

```cpp
const auto grid = Kernel([] {
    const auto out = Buffer("out");
    const auto [i, j] = Tid<2>();
    out.Store(Tid(), Float(i * UInt(10) + j));
});

std::array<float, 6> result{};
const std::array<std::span<float>, 1> arrays{result};
const std::array shape{2u, 3u};
computer.Run(grid, Dispatch{6, arrays, {}, shape});
```

结果为 `{0, 1, 2, 10, 11, 12}`。使用 `UInt` 记录无符号整数，`Float` 显式转浮点数。

通过名字构图时，`Warp::ApplyComponents("tid", {}, n)` 明确指定解包数量。要取得首轴坐标，用 `n = 1` 或 `Tid<1>()`。`Warp::Apply("tid", {})` 仍返回线性下标，方便传给 `Buffer::Store`。`n` 超过启动维数会在提交前报错。

#### 设置线程块宽度

在内核里调用 `BlockDim()` 取得每个块的线程数。包含 `<parallix/core/kernel.h>` 和 `<parallix/core/nodes/index.h>` 后，可用 `Kernel(函数, 宽度)` 指定宽度。下面把七个线程分成大小为 3、3、1 的三组，`ids` 为 `{0, 0, 0, 1, 1, 1, 2}`。尾组的 `BlockDim()` 仍为 3。

```cpp
const auto groups = Kernel([] {
    auto out = Buffer("group");
    out.Store(Tid(), Float(Tid() / BlockDim()));
}, 3);
std::array<float, 7> ids{};
computer.Run(groups, {ids});
```

- 独立线程查询 `BlockDim()` 时，省略宽度得到 1，与 Warp 默认 CPU 启动相同。`Warp::Apply("block_dim", {})` 走相同的实现。没有观察宽度的普通程序沿用 64 线程调度。
- 指定宽度表示开启分组。显式传入 0 或负数时选用 256，超过 1024 时拒绝构图。设备限制可能更低。内核的 `BlockSize()` 与 `BlockCount(n)` 可在主机查询，不触发设备回读。
- 使用 `TileLane()` 时默认按 64 线程分组，指定宽度后返回相应的组内下标。共享 Tile、规约和跨线程交换仍要求宽度 64。只查询已分配 Tile 的形状不需要线程间同步。详见[启动对照](warp-coverage.md#合并诊断与线程坐标结果)。

包含 `<parallix/core/nodes/tuple.h>` 后，`Tuple({i, rotation, pose})` 可以组合不同类型的图节点。也支持 `std::span<const Value>` 和 `std::vector<Value>`。用 `tuple[1]` 静态取值，`Unpack(tuple)` 取全部成员，`Warp::Apply("len", std::array{tuple})` 取成员数。元组在构图时保留原句柄，不分配设备数组。

### 整数与整除

在 `<parallix/parallix.h>` 之外包含 `<array>`、`<parallix/core/kernel.h>`、`<parallix/core/dispatch.h>` 和 `<parallix/core/nodes/integer.h>`。用 `Integer` 指定类型。两个操作数的宽度和符号必须相同，结果保留该宽度的低位。下例用负数展示两种除法。

```cpp
const auto quotient = Kernel([] {
    const auto out = Buffer("out");
    const auto a = Integer(IntegerType::I32, -7);
    const auto b = Integer(IntegerType::I32, 3);
    const auto q = Select(Tid() < UInt(1), a / b, FloorDiv(a, b));
    out.Store(Tid(), Float(q));
});
std::array<float, 2> values{};
computer.Run(quotient, values);
```

结果为 `{-2, -3}`。`/` 向零截断，`FloorDiv` 向下取整，`a % b` 得到 `-1`。可选 `I8`、`U8`、`I16`、`U16`、`I32`、`U32`、`I64`、`U64`。从设备表取值时，`Integer(type, low)` 将一个 u32 节点按位截取或零扩展。`Integer(IntegerType::I64, low, high)` 组合两个 u32 节点。可用 `LowWord` 和 `HighWord` 取回原始字，后者仅用于 64 位。局部变量沿用 `Local`、`Get`、`Set`。C++ 的 `BitCount` 返回 u32，按 Warp 名称调用的 `bit_count` 返回 i32。

八种类型都支持标量和定长向量。设备内存仍以 u32 字绑定。64 位乘除、比较、移位和浮点转换均在图内执行。整数零除返回零，移位量按位宽取模。这两种越界输入采用 Parallix 的保护规则，未计入 Warp 等价样本。八种整数都可以作为[数组元素](#在设备上查找有序数组)。共享整数原子更新支持 i32 和 u32。

### 整数向量

再包含 `<parallix/core/nodes/linear.h>`。下面用 i32 三维向量计算点积，结果是 `32`。

```cpp
const auto dot = Kernel([] {
    const auto i32 = [](int value) { return Integer(IntegerType::I32, value); };
    const auto a = Vec({i32(1), i32(2), i32(3)});
    const auto b = Vec({i32(4), i32(5), i32(6)});
    Buffer("result").Store(Tid(), Float(Dot(a, b)));
});
std::array<float, 1> result{};
computer.Run(dot, result);
```

`Vec` 的分量必须同类型。`a * s` 和 `s * a` 用标量缩放，`CwMul(a, b)` 按分量相乘，`Cross(a, b)` 只接受三维向量。点积和平方长度保留输入类型，整数结果不自动扩宽。示例最后才转成 float。需要完整 64 位结果时用 `LowWord` 和 `HighWord` 分别保存两个字。

### FP16 和 BF16

用 `Float16` 或 `BFloat16` 选择计算精度，最后用 `Float` 把结果写回普通浮点数组。下面对三个值分别加一。

```cpp
#include <parallix/parallix.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/gradient.h>
#include <array>

int main() {
    using namespace XOS::Parallix;

    const Computer computer(Backend::CPU);
    const std::array<float, 3> x{1, 256, 2048};
    const auto fp16 = computer.MapHost(x, [](Value v) {
        return Float(Float16(v) + Float16(1));
    });
    const auto bf16 = computer.MapHost(x, [](Value v) {
        return Float(BFloat16(v) + BFloat16(1));
    });
    const auto slope = computer.MapHost(x, [](Value v) {
        const auto h = Float16(v);
        return Grad(Float(h * h + h), v);
    });
    return fp16[1] == 257 && fp16[2] == 2048 && bf16[1] == 256 && slope[1] == 513 ? 0 : 1;
}
```

FP16 得到 `{2, 257, 2048}`，BF16 得到 `{2, 256, 2048}`。加法在设备上使用 FP32 运算，随后按最接近值舍入，正好在中点时保留偶数尾数。连续运算的每一步都按节点精度舍入。两种格式不能隐式混算。原始字用 `AsFloat16(word)`、`AsBFloat16(word)` 读取低 16 位，用 `Bits16(x)` 取出零扩展的 u32。

再包含 `<parallix/core/nodes/linear.h>` 就可以写 `Vec({Float16(3), Float16(4)})`。FP16 的 `Length` 和 `Normalize` 在 FP32 中计算长度，`LengthSquared` 沿用半精度点积。这一点会影响很大或很小的输入。当前 BF16 支持标量。两种格式都用 u32 保存位模式，原生窄数组仍待实现。

上例的 `slope` 为 `{3, 513, 4096}`。`Grad` 会沿着数值转换反传，在半精度算子处按半精度累加。最后一个值在 FP16 舍入时丢掉了加一的贡献。需要对窄格式节点本身求导时，可以写 `Float(Grad(h * h + h, h))`。用 `Bits16` 取出原始整数后再重新解释会切断求导路径。

### BVH 和网格射线查询

额外包含 `<array>`、`<parallix/core/kernel.h>`、`<parallix/core/bvh.h>` 和 `<parallix/core/nodes/query.h>`。下面的射线从原点沿正 Z 轴发出，最近命中距离为 2。

```cpp
const std::array<Triangle, 1> faces{
    Triangle{Point3{-1, -1, 2}, Point3{1, -1, 2}, Point3{0, 1, 2}}
};
const Bvh mesh(faces);
const auto trace = Kernel([] {
    const auto scene = Table("scene");
    const auto out = Buffer("distance");
    const auto z = Constant(0);
    const auto hit = MeshQueryRay(scene, {z, z, z}, {z, z, Constant(1)}, Constant(10));
    out.Store(Tid(), Select(hit.hit_, hit.t_, Constant(-1)));
});

std::array<float, 1> distance{};
computer.Run(trace, {distance}, {}, {mesh.Words()});
```

`Bvh` 在主机上自动构建树，查询在所选设备上执行。几何移动后，可对非 const 树调用 `mesh.Refit(updatedFaces)` 再提交，保持图和面编号不变。数量变化时重建树。传入 `Bounds` 数组可构建包围盒树，使用 `BvhQueryAabb`、`BvhQuerySphere`、`BvhQueryRay` 遍历候选物体。只有三角形树包含网格精确求交所需的顶点数据。

### 对射线求导

沿用上面的 `mesh`，再包含 `<parallix/core/nodes/gradient.h>`。下面改变射线起点的高度，计算命中距离对高度的导数。

```cpp
const auto depthGradient = Kernel([] {
    const auto scene = Table("scene");
    const auto z = Input("height")[Tid()];
    const auto zero = Constant(0);
    const auto hit = MeshQueryRay(scene, {zero, zero, z}, {zero, zero, Constant(1)}, Constant(10));
    Buffer("slope").Store(Tid(), Grad(hit.t_, z));
});
std::array<float, 3> height{0, 1, 3}, slope{};
computer.Run(depthGradient, {height, slope}, {}, {mesh.Words()});
```

结果为 `{-1, -1, 0}`。前两条射线从下方射到平面。第三条从平面上方继续向上，未命中，梯度为零。`Grad` 与 `Gradients` 会对命中三角形的 `t_`、`u_` 和 `v_` 反传。可把命中的坐标直接传给 `MeshEvalPosition` 或 `MeshEvalVelocity`，再对插值结果求导。反向只读获胜面的顶点，使用同一张图和同一份网格。

- 命中距离上限、法线和朝向对起点和方向的反传贡献为零。尚未向网格顶点数组回写梯度。遮挡关系切换时，导数只对应这次选中的面。
- 使用返回值写法时，未命中的 `face_` 是 `UINT32_MAX`，`t_` 是查询上限。对接 Warp 旧式输出参数时，可用 `MeshQueryRay(scene, start, direction, bound, t, u, v, sign, normal, face)`。这些参数要预先初始化，未命中时原值不变，函数返回布尔节点。

### 只遍历指定组的候选面

沿用上面的 `faces`，给每个面分配一个有符号 32 位组号。下面用半径 0.25 的球沿正 Z 轴扫掠到 1.75，球刚好碰到第 0 个面的包围盒。整段循环都在选定设备上执行。

```cpp
const Bvh grouped(faces, std::array<std::int32_t, 1>{7});
const auto sweep = Kernel([] {
    const auto scene = Table("scene");
    const auto root = MeshGetGroupRoot(scene, UInt(7));
    const auto z = Constant(0);
    const auto query = BvhQueryCapsule(
        scene, {z, z, z}, {z, z, Constant(1)}, Constant(0.25f), root);
    const auto id = Local(UInt(0));
    const auto count = Local(UInt(0));
    While(
        [&] { return BvhQueryNext(query, id, Constant(1.75f)); },
        [&] { count.Set(count.Get() + UInt(1)); });
    Buffer("hits").Store(Tid(), Float(count.Get()));
});

std::array<float, 1> hits{};
computer.Run(sweep, {hits}, {}, {grouped.Words()});
```

`hits[0]` 为 1。每次命中后，`id.Get()` 是原始图元编号。遍历结束后继续调用返回假，编号保持不变。复制查询对象会共享进度。构造一个新查询即可重新开始。

- `BvhGetGroupRoot` 和 `MeshGetGroupRoot` 查不到组时返回 `UINT32_MAX`。把这个值传给查询会遍历整棵树。若业务要求缺组时结果为空，先用 `If(root < UInt(UINT32_MAX), ...)` 保护查询。分组目前由主机建树，`Refit` 保留组号。索引网格用 `Bvh(points, indices, velocities, groups)`。
- `MeshQueryRay(scene, start, direction, bound, root)` 只与该组的三角形精确求交。`MeshQueryRayAnyHit` 和 `MeshQueryRayCountIntersections` 也接受可选的最后一个 `root` 参数。非空且未分组的树默认属于组 0。
- 射线查询游标排除恰好位于距离上限的命中。普通游标按 Warp 的规则处理平行射线，沿有厚度的包围盒边界前进时会跳过该盒。原有 C++ 回调接口对平行轴保留边界接触。胶囊扫掠对扩张的包围盒做保守测试，包含端点，返回的候选面还需精确碰撞判断。上限是沿给定方向的参数，方向不要求归一化。
- `MeshQueryAabb` 检查面包围盒，`MeshQuerySphere` 还检查到三角形的最近距离。两者都可用 `MeshQueryNext` 迭代。三角形之间可以用 `IntersectTriTri(a, b, c, p, q, r)` 检查相交。

### 每条线程选择一种查询

在 `Kernel` 里用 `Select` 选择游标。下面的偶数线程检查盒子，奇数线程检查球。循环只推进选中的查询。

```cpp
const auto scene = Table("scene");
const auto lo = Constant(-1), hi = Constant(1), z = Constant(0);
const auto box = MeshQueryAabb(scene, {lo, lo, lo}, {hi, hi, hi});
const auto sphere = MeshQuerySphere(scene, {z, z, z}, hi);
const auto query = Select(Tid() % UInt(2) < UInt(1), box, sphere);
const auto id = Local(UInt(0)), count = Local(UInt(0));
While([&] { return MeshQueryNext(query, id); },
      [&] { count.Set(count.Get() + UInt(1)); });
Buffer("hits").Store(Tid(), Float(count.Get()));
```

`Select` 保存选中游标的当前位置，之后两边可以独立推进。两个分支可来自不同的树，必须同为 BVH 查询或同为网格查询。BVH 可以组合盒、球、射线和胶囊，使用 `BvhQueryNext` 推进。按名称构图可用 `Warp::Apply("where", ...)` 选择查询句柄。[运行对照测试](warp-coverage.md#合并动态游标结果)。

### 两条线段的最近点与距离

在 `Kernel` 里把四个端点作为 `Vector3` 传入，`x_` 和 `y_` 是两条线段上的插值权重，`z_` 是最近距离。

```cpp
const auto pair = ClosestPointEdgeEdge(p, q, a, b, Constant(1.e-6f));
const auto first = p + (q - p) * pair.x_;
const auto second = a + (b - a) * pair.y_;
const auto distance = pair.z_;
```

最后一个参数是长度平方阈值。线段长度平方小于或等于阈值时，计算使用起点。对 `distance` 求导时，两点重合的距离梯度为零。用 `Gradients` 可以同时给两个插值权重和距离传入梯度。阈值本身的梯度为零。对近平行线段，反传会按 Warp 的规则抑制行列式过小时不稳定的导数。

`IntersectTriTri(a, b, c, p, q, r)` 接受六个精度一致的三维顶点。双精度顶点可用 `Vector3{Float64(x), Float64(y), Float64(z)}` 构造，保留接触边界附近的差别。详见[几何对照](warp-coverage.md#线段最近点与三角形接触)。

### 在选定设备建树并直接查询

额外包含 `<parallix/core/device-bvh.h>`，沿用上面的 `faces` 和 `distance`。换成 GPU 设备时，建树和查询在同一次提交中执行，中途无需将树传回 CPU。

```cpp
const DeviceBvh tree{std::span<const Triangle>{faces}};
const auto traceBuilt = Kernel([&] {
    const auto scene = tree.Bind();
    const auto out = Buffer("distance");
    const auto zero = Constant(0);
    const auto hit = MeshQueryRay(scene, {zero, zero, zero},
                                  {zero, zero, Constant(1)}, Constant(10));
    out.Store(Tid(), Select(hit.hit_, hit.t_, Constant(-1)));
});
computer.Run(tree, traceBuilt, distance);
```

显式 IR 入口额外包含 `<parallix/core/ir/builder.h>`。将上例的同一个建树计划传给 `computer.Run`，调用 `tree.Bind(g)` 时只把内部绑定和大小写入图。下面取最近一次相交的距离，未命中时写入 -1。

```cpp
IR::Builder g;
const auto scene = tree.Bind(g);
const auto out = g.Add({Op::BUFFER, {}, "distance"});
const auto z = g.Float(0);
const auto ray = g.Call("mesh_query_ray", {scene, z, z, z, z, z, g.Float(1), g.Float(10)}, 9);
const auto t = g.Add({Op::SELECT, {g.Result(ray, 0), g.Result(ray, 3), g.Float(-1)}});
g.Add({Op::STORE, {out, g.Add({Op::TID}), t}});
const auto traceIR = g.Compile();
computer.Run(tree, traceIR, distance);
```

`mesh_query_ray` 的九个结果依次为命中标志、带符号的投影行列式、面编号、射线参数、两个重心坐标和法线的三个分量。多次取结果复用同一次查询。要遍历候选图元，可以用 `Op::SELECT` 选择两个 BVH 游标或两个网格游标。选择时复制遍历位置，后续推进互相独立。完整循环见[动态游标示例](../../benchmark/parallix/cursor.cc)。

[DeviceBvh](core/device-bvh.h) 借用 `std::span<const Triangle>`、`std::span<const Bounds>` 或二维 `View`，每行 9 个三角形坐标或 6 个包围盒坐标。坐标应有限，包围盒下界不大于上界。源数据必须保持有效，不能让容器扩容使指针失效。每次调用重新读取几何，数量变化后重新创建建树计划和查询图。结构化输入提交时会打包一次，已有连续或带步长的 float 存储可直接传 `View`。

设备端先归约中心范围，计算 30 位 Morton 码，按编码和原始编号做双调排序，再写入叶子并逐层合并。每轮排序最多合并两层比较，工作量为 O(n log² n)。树只含真实叶子。需要建树后立即下载完整树时，使用 `auto snapshot = computer.BuildBvh(tree);`，之后可用 `snapshot.Refit(faces)` 在主机更新。

### 建一次树，多次查询

几何保持不变时，用 `computer.Build(tree)` 返回的 [ResidentBvh](core/resident-bvh.h) 代替建树计划。下面复用上面的节点和显式 IR 内核，两次提交共用同一棵树，分别保留两份结果。

```cpp
const auto sceneHandle = computer.Build(tree);
const auto first = computer.Zeros(1);
const auto second = computer.Zeros(1);
computer.Run(sceneHandle, traceBuilt, first);
computer.Run(sceneHandle, traceIR, second);
const auto distances = second.Get();
```

- `first` 和 `second` 能直接交给后续内核。`second.Get()` 只下载第二份结果。需要在主机访问树时单独调用 `sceneHandle.Get()`。
- 也可以在新内核中用 `sceneHandle.Bind()` 或 `sceneHandle.Bind(g)`。多数组参数可用 `{inputs, outputs}`、`std::vector<DeviceArray>` 或 `std::span<const DeviceArray>`。显式 `Dispatch` 仍接受主机数组，省略树本身的绑定。
- 构建返回后即可释放源几何。句柄副本共享同一棵树，仅限构建它的 `Computer` 及其副本。查询内核只能读取树，拒绝修改树的原子操作和带打印诊断的驻留查询。
- `computer.Run(tree, query, ...)` 传建树计划时仍在每次调用时重建。驻留查询沿用设备队列，参数和主机绑定仍有传输成本。详见[驻留测试](../../benchmark/parallix/resident-bvh.cc)。

### 从设备数组直接建树

当顶点已经由模拟内核写入 `DeviceArray`，可以直接调用 `computer.Build(geometry)`。用第二维区分几何类型。包围盒形状为 `{N, 6}`，独立三角形为 `{N, 9}`，每一行按 xyz 顺序排列。下面用一个三角形演示建树和查询，复用上例同一布局的 `traceIR`。

```cpp
const auto geometry = computer.Upload({-1.f, -1.f, 2.f, 1.f, -1.f, 2.f, 0.f, 1.f, 2.f})
                              .Reshape({1, 9});
const auto built = computer.Build(geometry);
const auto hits = computer.Zeros(1);
computer.Run(built, traceIR, hits);
const auto nearest = hits.Get().front();  // 2
```

- 对于已有的设备数组，直接传给 `Build` 即可。连续的一维坐标可用 `.Reshape({-1, 9})` 取得三角形视图。也可以直接传入带步长的二维切片。
- 索引网格用 `computer.Build(points, indices)` 或 `computer.Build(points, indices, velocities)`。位置和速度都是 `{N, 3}` 的设备数组，可以是同一分配的两个切片。主机索引接受 `std::span<const std::uint32_t>` 及可转换的连续容器，每三项定义一个面。
- 坐标应有限，包围盒下界不能超过上界。所有设备输入都必须属于当前 `Computer` 或其副本。建树后可释放输入或继续在同一队列改写它们，已构建的树有独立存储。要让树跟随新的位置变化，调用下节的 `Refit`。
- 每个线程缓存最近一个非空布局的构建图。图元数量、顶点数、图元类型、索引来源和速度布局相同时可复用。坐标、索引和设备资源仍按本次输入绑定。缓存命中时也会重新执行建树。

如果索引也来自模拟内核，用 `BuildIndexed`。下面的节点内核按原顺序为三个顶点编号。同样的操作可以在显式 IR 中用 `Op::AS_FLOAT` 和 `Op::STORE` 表达。

```cpp
const auto points = geometry.Reshape({3, 3});
const auto ids = computer.Zeros(3);
const Kernel generate([] {
    Buffer("indices").Store(Tid(), AsFloat(Tid()));
});
computer.Run(generate, ids);
const auto indexed = computer.BuildIndexed(points, ids);
```

- 索引可以是一维数组或 `{F, 3}` 视图。每三个连续逻辑元素组成一个三角形。每个元素存放一个无符号 32 位整数的**原始位**，用 `AsFloat(id)` 写入。直接写 `1.0f` 会被解释成编号 1065353216。已有主机整数数组可用 `computer.UploadIndices(indices)` 上传一次，供多次建树复用。
- 有速度时用 `computer.BuildIndexed(points, ids, velocities)`。查询内核通过 `indexed.Bind()` 或 `indexed.Bind(graph)` 声明对应布局。仅位置或速度变化时可复用树，索引变化时需重新建树。
- 形状和设备归属错误立即抛出 `std::invalid_argument`。为避免隐式回读，设备端在读取顶点前检查编号。任意越界都会使整棵树查询无命中，网格属性为空。调用 `indexed.Get()` 下载树时抛出 `std::invalid_argument`。读取普通查询结果只会得到未命中，无法据此区分索引错误和正常未命中。主机索引版 `Build` 会在提交前检查编号。

### 在设备上更新驻留 BVH

当几何移动、图元编号和拓扑保持不变时，调用 `computer.Refit`。沿用上例，将整个三角形从 z = 2 移到 z = 5，再用原来的查询内核求交。

```cpp
const auto moved = computer.Upload({-1.f, -1.f, 5.f, 1.f, -1.f, 5.f, 0.f, 1.f, 5.f});
computer.Refit(sceneHandle, moved);
computer.Run(sceneHandle, traceIR, second);
const auto hitDistance = second.Get().front();  // 5
```

如果坐标来自模拟内核，可以直接传它写好的 `DeviceArray`，跳过示例中的上传。更新与查询在同一个设备队列中按顺序执行，句柄的所有副本都能看到更新。要保留旧的几何版本，可单独构建另一棵树。

| 原建树输入 | 更新参数按原始顺序排列 |
| --- | --- |
| 包围盒 | 每个盒子 6 个数，依次为下界和上界的 xyz |
| 独立三角形 | 每个面 9 个数，依次为三个顶点的 xyz |
| 索引网格 | 每个原始顶点 3 个数，包括未被面使用的顶点 |
| 带速度的索引网格 | `computer.Refit(sceneHandle, positions, velocities)`，两个数组各有每顶点 3 个数 |

可传一维数组或与表中行列对应的二维数组，支持带步长的视图。输入应为有限浮点数，包围盒各轴下界不能超过上界。提交前检查数组归属、形状和速度布局，设备数据的数值由调用方保证。

更新重算全部叶子并逐层合并边界，复用现有排序、索引和树存储。图元数量、索引或速度布局变化时要重新建树。几何大幅移动后，原来的空间划分可能导致更多重叠，此时可重新建树改善后续查询速度。详见[更新验证](warp-coverage.md#驻留树的设备端更新)。

阴影射线可以用 `MeshQueryRayAnyHit`，命中区间为 `[0, bound)`，找到一个遮挡物就结束。需要正向交点总数时用 `MeshQueryRayCountIntersections`，它计入起点处的交点。共享边上的相交计数受浮点求交规则影响。

`MeshQueryPointNoSign` 和 `MeshQueryFurthestPointNoSign` 返回命中标志、面编号、重心坐标和无符号距离。`MeshEvalPosition` 用前两个顶点的权重插值得到位置，`MeshEvalFaceNormal` 返回按顶点顺序计算的单位法线。`MeshQuerySphere` 逐个访问与球相交或相切的三角形，包含退化成线段的接触。

闭合且面朝外的网格可用 `MeshQueryPoint`，按三条轴向射线投票。面朝向不一致时可用 `MeshQueryPointSignParity(scene, point, bound, 3)`，按扰动射线的交点奇偶性投票。先检查 `hit_`，命中后用 `sign_ * distance_` 得到带符号距离，内部为负。未命中和无符号查询的 `sign_` 为零。开放网格、共享边和自相交处的分类仍有局限。

方向一致的网格还可以用 `MeshQueryPointSignNormal` 根据相邻面的加权法线判断内外，或用 `MeshQueryPointSignWindingNumber` 累加有向立体角。命中时负值表示内部，正值表示外部。绕数当前每次命中都会遍历所有面。伪法线默认也会扫描一次网格计算平均边长。批量查询同一网格时，可将预先计算的平均边长作为第五个参数传入，第四个参数为相对容差，默认 0.001。

### 网格点查询求导

六种点查询都支持直接取返回值。需要反传时，在内核内对返回的两个重心坐标一起调用 `Grad`。下面的 `scene` 是网格表，`point` 是 `Vector3` 查询位置，`bound` 是距离上限。额外包含 `<parallix/core/nodes/linear.h>` 和 `<parallix/core/nodes/gradient.h>`。

```cpp
const auto hit = MeshQueryPointNoSign(scene, point, bound);
const auto p = Vec({point.x_, point.y_, point.z_});
const auto slope = Grad(Vec({hit.u_, hit.v_}), p, Vec({Constant(2), Constant(-1)}));
```

`slope` 给出 `2 * u - v` 对查询位置的三个偏导数。未命中时为零。求导只读取已选中的三角形，内外符号和选面过程不传递梯度。与 Warp 1.20.1 一致，最远点的重心坐标也沿选中面上的最近点规则反传。Parallix 额外提供的 `distance_` 在命中时沿从表面指向查询点的单位向量反传，零距离时空间导数取零，未命中时梯度传给距离界限。

也可以用输出参数写法，如 `MeshQueryPointNoSign(scene, point, bound, face, u, v)`。先用 `UInt` 初始化面编号，用 `Constant` 初始化权重。有符号查询在 `face` 前再传一个浮点符号变量。未命中会保留传入值。详见[网格点查询对照](warp-coverage.md#网格点查询与梯度)。

### 索引网格和顶点速度

共享顶点时，直接传入顶点属性和一组索引。位置和可选速度都是 N×3 的 `View`，索引按每个三角形三个顶点排列。下面的例子在设备上建树，再对两个面分别按权重 (0.25, 0.5, 0.25) 插值顶点速度，输出的 Z 分量依次为 2.25 和 5.5。

```cpp
std::array<float, 12> xyz{0, 0, 2, 2, 0, 2, 0, 2, 2, 2, 2, 2};
std::array<float, 12> vertexVelocities{0, 0, 1, 0, 0, 2, 0, 0, 4, 0, 0, 8};
const std::array<std::uint32_t, 6> ids{0, 1, 2, 1, 3, 2};
const DeviceBvh indexed(View(xyz, {4, 3}), ids, View(vertexVelocities, {4, 3}));
const auto interpolate = Kernel([&] {
    const auto scene = indexed.Bind();
    const auto speed = MeshEvalVelocity(scene, Tid(), Constant(0.25f), Constant(0.5f));
    Buffer("vz").Store(Tid(), speed.z_);
});
std::array<float, 2> vz{};
computer.Run(indexed, interpolate, vz);
```

`DeviceBvh` 在构造时复制并检查索引。改变拓扑后需要重新构造。位置和速度按引用借用，更新数据后可复用原图。每次提交只在第一阶段读取它们与索引。后续阶段复用设备上的连续三角形数据。省略速度时查询返回零。主机路径用 `Bvh(points, ids, velocities)`，其中顶点属性类型为 `std::span<const Point3>`。用 `RefitIndexed(points, velocities)` 更新主机树或已回读的快照，保留索引顺序和速度布局。

用 `const auto view = MeshGet(scene);` 取得只读网格。用 `view.Index(corner)` 把面角换成原始顶点编号，再用 `view.Point(vertex)` 和 `view.Velocity(vertex)` 按顶点编号取值。`view.face_count_` 是面数，`view.point_count_` 包括没有被任何面引用的顶点。主机和设备建树都保留这些顶点，即使面数为零。设备在第一阶段写入原始顶点，后续查询无需回传顶点数据。此版本调整了索引网格的打包布局，若保存过旧版 `Words()`，请从原始顶点和索引重新构建。

`MeshGetPoint`、`MeshGetVelocity` 和 `MeshGetIndex` 的第二个参数是面角编号 `3 * face + localVertex`。前两者返回该角对应的属性，后者返回原始顶点编号。没有显式索引的三角形按每面三个独立顶点处理。`MeshGetBvh` 借用网格内嵌的层次结构。可用射线命中的 `face_`、`u_` 和 `v_` 同时插值位置和速度。

### 自动微分

一个内核里求导时，包含 `<parallix/core/nodes/gradient.h>` 并调用 `Grad(y, x)`。例如 `y = 3x²`，当 x 为 2 时导数为 12。

```cpp
auto x = gpu.Upload({2.f});
auto dx = gpu.Map(x, [](auto v) { return Grad(3.f * (v * v), v); });
auto slope = dx.Get();  // {12}
```

计算分成多个内核时，用 `Tape` 记录它们之间的依赖。额外包含 `<parallix/core/tape.h>`。把需要求导的计算写成 `tape.Map`。返回值和梯度都是设备数组，能直接接着算。

```cpp
auto a = gpu.Upload({1, 2, 3});
auto b = gpu.Upload({4, 5, 6});
Tape tape(gpu);
auto p = tape.Map(a, b, [](auto x, auto y) { return x * y; });
auto loss = tape.Map(p, a, [](auto z, auto x) { return z + x; });
auto [da, db] = tape.Gradients(loss, std::array{a, b});
auto next = gpu.Map(a, da, [](auto x, auto g) { return x - 0.5f * g; });
auto updated = next.Get();  // {-1.5, -1, -0.5}
```

只需要一个梯度时写 `tape.Gradient(loss, a)`。省略上游梯度时对所有输出元素求和后求导。`tape.Gradient(loss, a, weights)` 和 `tape.Gradients(loss, std::array{a, b}, weights)` 接受同形状的设备权重。可以换权重重复反传。每次调用单独计算，分支共享的输入按逆序累加。已记录但与本次输出无关的目标得到零梯度。只求中间量的梯度时，反传会跳过不能影响所求梯度的步骤。乘法等运算仍会读取必要的另一个分支的前向值。

一次反传也能给多个输出各自指定权重。沿用上面的 `p` 和 `loss`，下面对 `sum(p * w1 + loss * w2)` 求导。即使 `loss` 依赖 `p`，也只反传一次共享的乘法。

```cpp
auto w1 = gpu.Upload({1, 1, 1});
auto w2 = gpu.Upload({2, 2, 2});
auto [ga, gb] = tape.Gradients(std::array{p, loss}, std::array{a, b}, std::array{w1, w2});
// ga.Get() == {14, 17, 20}, gb.Get() == {3, 6, 9}
```

省略第三个参数时所有输出权重都是 1。输出不能重复，权重与输出一一对应。输出和权重列表也接受 `std::span<const DeviceArray>`。独立分支可以有不同形状。已有权重只读，反传不会用它们存储累加结果。

`Tape.Map` 也可以直接返回共享 FP32 Tile。下面两个内核共用输入 `x`。第一个内核将逐元素乘积转置，第二个内核把转置结果平方后加回 `x`。在显式调用 `Get()` 之前，前向结果和梯度都保存在设备上。需要包含 [tile-view.h](core/nodes/tile-view.h)。

```cpp
Tape tape(gpu);
auto p = tape.Map(x, y, [](auto a, auto b) {
    return TileTranspose(TileReshape(a, {8, 8}) * TileReshape(b, {8, 8}));
});
auto out = tape.Map(p, x, [](auto a, auto b) {
    auto tile = TileReshape(a, {8, 8});
    return tile * tile + TileReshape(b, {8, 8});
});
auto [dx, dy, dp] = tape.Gradients(out, std::array{x, y, p}, weights);
auto next = gpu.Map(x, dx, [](auto v, auto g) { return v - 0.01f * g; });
```

每组 64 个输入按逻辑下标排列，返回共享 Tile 等效于在回调末尾调用 `TileRead`。输出数组保留输入形状。短 Tile 在组内剩余位置补零，末组越界的输出不落盘。`dp` 表示从第二个内核单独对 `p` 求得的导数。Warp 的 `tile_store` 反传会消耗中间梯度，整个 Tape 执行后直接读 `p.grad` 会看到不同的值。见[跨内核对照](warp-coverage.md#跨内核分块求导)。

每个 `Map` 当前支持同形状 FP32 输入数组和一个输出，可用逐元素表达式及已提供反传的分块操作。保留所有前向输入，反传时重新计算局部导数。请串行使用同一条 Tape，避免在反传前改写已保存的输入和中间值。通过切片写入也会使该分配失效，同一分配的不同视图需先 `Clone()` 为独立变量。只有经过这条 Tape 的计算才有求导记录。任意 `Run`、任意跨组写入、可变控制流、跨视图自动散射梯度还不支持。

#### 延迟读取打印结果

在 `Tape.Map` 里调用 `Print`，再用 `GetLog()` 一次取出并清空日志。需要包含 `<parallix/core/nodes/diagnostic.h>` 和 `<parallix/core/nodes/index.h>`。

```cpp
Tape trace(gpu, std::array{3.f});
trace.Map([](Value x) {
    Print(x);
    return x * x;
});
auto gradient = trace.BackwardDevice();
auto text = trace.GetLog();  // "3\n3\nadj: 6\n"
```

第一次输出来自前向计算。反传重放前向打印，再按相反顺序输出每个位置当时的梯度。读取日志不会取回 `gradient`。每次带打印的提交分配一份日志，直到读取或释放 Tape。每批上限 64 KiB，溢出在读取时抛出异常并清空待取日志。用 `If(Tid() < UInt(1), [&] { Print(x); });` 只打印一个线程。

当前支持顶层或一层 `If` 中的浮点标量、布尔值、u32、文本和临时 `Vector3`。嵌套条件、循环、一般聚合值与 `Printf` 还不能在 Tape 中使用。并发线程的消息顺序不固定。详见[反传打印对照](warp-coverage.md#反传打印与显式回读)。

原单输入接口仍可用。下面对开头的主机数组 `x` 依次平方和乘三。

```cpp
Tape tape(computer, x);
tape.Map([](auto v) { return v * v; })
    .Map([](auto v) { return 3.0f * v; });
const auto gradient = tape.Backward();
```

对开头的输入，梯度为 `{6, 12, 18}`。`Backward(seed)` 可以重复传入不同的输出梯度。`Output()` 与 `BackwardDevice()` 返回设备句柄。`Values()` 首次按需读取并缓存当前阶段结果，`Backward()` 返回主机梯度。单个图内部可包含 [gradient.h](core/nodes/gradient.h) 调用 `Grad(y, x)`，对同一个表达式句柄求导。单个内核还可以对[组内计算求导](#对分块计算求导)。

### 原子计数

额外包含 `<array>`、`<parallix/core/launch.h>` 和 `<parallix/core/nodes/atomic.h>`。每个线程对同一个计数器加一，把得到的旧值写到自己的位置。

```cpp
const auto issue = Kernel([] {
    const auto counter = AtomicBuffer("counter", 1);
    const auto out = Buffer("tickets");
    const auto old = AtomicAdd(counter, UInt(0), UInt(1));
    out.Store(Tid(), Float(old));
});

std::array<std::uint32_t, 1> counter{0};
std::vector<float> tickets(16);
computer.Run(issue, {tickets}, {}, {}, {counter});
```

执行后 `counter[0]` 为 16，`tickets` 包含 0 到 15，顺序取决于线程调度。这里的 `Run` 参数依次是图、float 数组、标量、只读表、原子数组。需要显式设置各字段时可使用 [Dispatch](core/dispatch.h)。

### 带类型的原子更新

给 `AtomicBuffer` 传入形状和类型，就能按坐标更新元素。再包含 `<bit>`。下例每个线程更新一行，第 2 列从 0 变成 0.5，`prior` 保存更新前的 0。

```cpp
const auto credit = Kernel([] {
    const auto grid = AtomicBuffer("grid", {2, 3}, ScalarType::F32);
    const auto old = AtomicAdd(grid, {Tid(), UInt(1)}, Constant(0.5f));
    Buffer("prior").Store(Tid(), old);
});
std::array<float, 2> prior{};
std::array<std::uint32_t, 6> grid{};
computer.Run(credit, {prior}, {}, {}, {grid});
const float updated = std::bit_cast<float>(grid[1]);
```

- `AtomicLoad(grid, {row, column})` 读取当前元素。`AtomicAdd`、`AtomicSub`、`AtomicMin`、`AtomicMax`、`AtomicExchange` 和 `AtomicCas` 支持 f32、i32 和 u32。两种整数还支持按位与、或、异或。动态坐标列表可传给 `AtomicUpdate` 的 `std::span<const Value>` 参数。
- `ScalarType::F16` 支持原子加减，`ScalarType::BF16` 还支持原子最小值和最大值。用 `Float16(1.0f)` 或 `BFloat16(1.0f)` 传入相同类型的操作数。每个槽位的低 16 位是数值，原子更新保留高 16 位。半精度不支持交换、比较交换或位运算。
- 可用 `IndexedAtomic(grid, Table("rows"))` 映射行，再用 `IndexedAtomic(view, Table("cols"), 1)` 映射列。表内是从 0 开始的物理位置。索引可选八种整数，同一次调用的各轴类型要一致。负数从各轴的逻辑末端计数，先处理负数再查表。越界返回零且不会写入。
- 浮点 CAS 比较完整位模式。与 Warp 一致，标量 `-x` 使用 `0 - x`，两种零都会得到正零。向量与矩阵取负会翻转每个分量的符号位。`+0` 与 `-0` 不匹配，相同位模式的 NaN 匹配。有符号极值和浮点算术在设备上用 CAS 重试。多个线程竞争同一个浮点累加位置时，调度可能改变舍入顺序。单次原子性不保证每次运行都有相同的累加顺序。

### 原子规约的反向计算

给 `AtomicGrad` 传入完成规约的普通数组、原坐标、写入表达式和对应槽位的输出梯度。f32 和 BF16 支持加减及极值，FP16 支持加减。写入值和输出梯度的类型必须与数组元素相同。它返回写入表达式的梯度，再用 `Grad` 对输入求导。额外包含 `<parallix/core/nodes/gradient.h>` 和 `<parallix/core/task-graph.h>`。下面在同一张任务图里先取最大值，再计算每个输入的梯度。

```cpp
const auto forward = Kernel([] {
    const auto peak = AtomicBuffer("peak", 1, ScalarType::F32);
    (void)AtomicMax(peak, UInt(0), Input("x")[Tid()] * 2.0f);
});
const auto reverse = Kernel([] {
    const auto peak = AtomicBuffer("peak", 1, ScalarType::F32);
    const auto x = Input("x")[Tid()];
    const auto value = x * 2.0f;
    const auto seed = AtomicGrad(AtomicOp::MAX, peak, UInt(0), value, Constant(1));
    Buffer("dx").Store(Tid(), Grad(value, x, seed));
});
std::array<float, 3> x{1, 3, 3}, dx{};
std::array<std::uint32_t, 1> peak{};
computer.Run(TaskGraph{forward, reverse}, {x, dx}, {}, {}, {peak});
```

峰值为 6，`dx` 为 `{0, 2, 2}`。两个并列最大值都得到完整权重。按 Warp 1.20.1 的普通数组规则，`MIN`、`MAX` 用最终槽值判断并列，两种零相等，两个 NaN 也匹配。`ADD` 和 `SUB` 分别传递正、负权重。必须在所有写入结束后读最终值。这里显式提供梯度，尚未自动记录跨内核的数组操作。

**线程私有数组的极值按回放时的值求导。** 对 f32 的 `Zeros` 及其别名，Warp 1.20.1 在反向内核重新分配全零数组，跳过前向写入和原子更新。`AtomicGrad` 因此用零和写入值比较。例如先写入 1，再用 −4 更新最小值，前向结果是 −4，写入值的梯度却为零。写入正零或负零会得到完整权重。私有 `Empty` 没有确定的初值，构图时拒绝极值反传。两种私有 f32 数组都支持加减反传。

**视图的规则不同。** 对可写 f32 的 `IndexedAtomic`、`FabricArray`、`FabricRows` 以及后两者的索引视图，`AtomicGrad` 只接受 `ADD` 和 `SUB`。按 Warp 1.20.1 CPU 的[显式反向内核](warp-coverage.md#合并视图原子反传和分块计算结果)，这两种操作对写入表达式的贡献为零，即使目标梯度非零。同一输入还参与了普通数组运算时，其他路径的梯度会保留。用普通数组保存训练所需的规约结果时要留意这个差别。视图的 `MIN` 和 `MAX` 在构图时会报错。

### 按逻辑顺序访问分段存储

包含 `<parallix/core/kernel.h>`、`<parallix/core/nodes/fabric.h>` 和 `<array>`。每段只填两个数，分别是底层数组的起始位置和元素个数。下面三段的逻辑内容依次为 `[50, 60]`、空段、`[10, 20, 30]`。三个线程按 `order` 指定的位置各加一。

```cpp
const std::array<FabricBucket, 3> buckets{{{4, 2}, {3, 0}, {0, 3}}};
std::array<std::uint32_t, 6> data{10, 20, 30, 40, 50, 60};
const auto layout = PackFabric(buckets, data.size());
const std::array<std::uint32_t, 3> order{4, 0, 2};
std::array<float, 3> prior{};

const auto update = Kernel([] {
    const auto cells = AtomicBuffer("cells", 6);
    const auto values = FabricArray(cells, Table("layout"));
    const auto selected = IndexedFabricArray(values, Table("order"));
    const auto old = AtomicAdd(selected, Tid(), UInt(1));
    Buffer("prior").Store(Tid(), Float(old));
});
computer.Run(update, {prior}, {}, {layout, order}, {data});
```

`prior` 得到 `[30, 50, 10]`，原数组变成 `[11, 20, 31, 40, 51, 60]`。物理下标 3 的值保持为 40。

- `FabricArray` 把各段连成一维数组，在设备上二分查找目标段。`FabricRows` 把每段当成独立的一行，`rows[i][j]`、`Size(rows[i])` 和 `AtomicAdd(rows, {i, j}, value)` 分别读取元素、查询行长和更新元素。每行可以有不同长度。对整个视图调用 `Size` 取第一维长度。
- `IndexedFabricArray` 通过设备上的索引表选取元素或整行。允许子集、重排和重复索引。下标支持八种整数，使用非负的逻辑位置。越界时读零且不写入。多线程同时更新同一位置时，应使用与任务相符的原子操作。
- 数据、分段表和索引都能绑定只读 `Table` 或可写 `AtomicBuffer`。计算期间保持元数据不变。上一个任务可直接在设备上生成分段表，每段写入两个 u32，依次为逻辑累计长度和物理起点。累计长度必须单调不减。主机上调用 `PackFabric` 可传 `std::span`、`std::array` 或 `std::vector`，自动检查容量和溢出。
- 目前每个视图使用一块底层分配，元素支持 u32、i32 和 f32。可显式求原子加减的贡献梯度。尚未接入外部 Fabric 指针表、复合元素和通用 Tape。原版三维、四维注册的编译限制见[验收矩阵](warp-coverage.md#检查实际选择的重载)。

### 按半径累加粒子质量

额外包含 `<array>`、`<parallix/core/hash-grid.h>` 和 `<parallix/core/nodes/hash-grid.h>`。每个线程查找自己周围的点，累加半径内所有粒子的质量，包含自身和恰好位于边界的点。

```cpp
std::array<Point3, 3> positions{{{0, 0, 0}, {0.5f, 0, 0}, {2, 0, 0}}};
std::array<float, 3> mass{1, 2, 4}, totals{};
HashGrid particles(4, 4, 4);
particles.Build(positions, 0.5f);

const auto density = Kernel([] {
    const auto points = Table("points");
    const auto weights = Input("mass");
    const auto out = Buffer("totals");
    const auto radius = Param("radius");
    const auto i = Tid();
    const auto sum = Local(Constant(0));
    HashGridNeighbors(points, HashGridPoint(points, i), radius, [&](Value j) {
        sum.Set(sum.Get() + weights[j]);
    });
    out.Store(i, sum.Get());
});

computer.Run(density, {mass, totals}, {0.5f}, {particles.Words()});
```

结果为 `{3, 3, 4}`。构造参数是三个方向的格子数，`Build` 的第二个参数是格子边长，`Run` 的标量是查询半径。位置变化后在主机上再次调用 `Build`，重新传入 `particles.Words()` 即可复用图。构建成功后旧的表视图失效。

`HashGridQuery` 返回可用 `HashGridQueryNext` 推进的候选游标。远处格子可能映射到同一桶，候选点可能在半径外。`HashGridNeighbors` 额外做距离检查。`HashGridPointId` 将桶内排序后的序号还原为输入编号。要按组过滤，给 `Build` 传入第三个参数 `std::span<const std::int32_t>`，查询时在半径后传入组号的 u32 位模式。未分组的网格会忽略组号。

默认使用 FP32。要用 FP16，调用 `particles.BuildHalf(positions, width)`，位置与边长会舍入到半精度。要用 FP64，把位置换成 `Point3d` 数组并传入双精度边长，仍然调用 `Build`。取点时分别写 `HashGridPoint(points, i, ScalarType::F16)` 或 `HashGridPoint(points, i, ScalarType::F64)`。查询中心、半径和网格须使用相同精度。详见[三种精度的对照测试](warp-coverage.md#空间哈希网格查询)。

### 把多个 kernel 组成一步模拟

额外包含 `<parallix/core/task-graph.h>`。先更新速度，再使用新速度更新位置。两个 kernel 通过同名的 `velocity` 数组和 `dt` 参数连接，只需绑定一次。

```cpp
const auto accelerate = Kernel([] {
    const auto v = Buffer("velocity");
    const auto dt = Param("dt");
    const auto i = Tid();
    v.Store(i, v[i] + 2.0f * dt);
});
const auto advance = Kernel([] {
    const auto p = Buffer("position");
    const auto v = Input("velocity");
    const auto dt = Param("dt");
    const auto i = Tid();
    p.Store(i, p[i] + v[i] * dt);
});

const TaskGraph step{accelerate, advance};
std::vector<float> velocity{0, 1}, position{0, 0};
computer.Run(step, {velocity, position}, {0.5f});
computer.Run(step, {velocity, position}, {0.25f});
```

两次执行后速度为 `{1.5, 2.5}`，位置为 `{0.875, 1.625}`。数组、参数、只读表和原子数组各自按首次出现的顺序排列，可以用 `step.Buffers()`、`Parameters()`、`Tables()` 和 `Atomics()` 查看。同名数组跨步骤共享，独立数据需使用不同名字。任务图拥有 kernel，调用期间借用数据，下一次启动可替换所有绑定。

### 在 GPU 上连续计算

同一张图的任务共享逻辑域。提交前统一检查绑定、形状和别名。图内同一数组只分配一次，后续 kernel 直接读取前一步的设备结果。传入主机数组时，GPU 默认只在整张图结束后回读可写数组。传入设备句柄时，图结束不回读。图内不会把中间数组传回主机再上传。

下面沿用上例的两个 kernel，一次 `Run` 执行 16 轮。速度和位置都留在设备上，只取出最终位置。

```cpp
TaskGraph simulation{accelerate, advance};
simulation.Repeat(16);
auto speeds = computer.Upload({0, 1});
auto positions = computer.Zeros(2);
computer.Run(simulation, {speeds, positions}, {0.5f});
auto finalPositions = positions.Get();  // {68, 76}
```

`simulation.DispatchCount()` 返回非空执行计划的内核调度数。上例中各线程只处理自己的粒子，自动融合后 32 次 dispatch 变成 1 次。每轮按原顺序先更新速度，再用新速度更新位置。所有可见输出都保留，`speeds` 仍可继续计算。`Repeat(0)` 只校验绑定。

自动融合针对整张图里同一数学模式的基础逐元素运算，每个数组访问都要直接使用 `Tid()`。当前限 7 个数组和 256 个优化后节点。邻居读取、原子操作、线程间交换、动态控制流和不支持的节点会保留原调度顺序。多次分别调用 `Map` 或 `Run` 仍分别提交。连续公式可写进同一个 `Map`，重复单一公式可用 `Iterate`。

[表达式优化](core/ir/opt/expression-pass.cc)在求导和数学展开后执行。它删除无用的纯算术节点，在同一作用域内复用操作数顺序、类型和浮点策略相同的表达式。不会重排浮点加法或合并两次可变内存读取。候选表容量有限，跨线程交换会切断复用。

[融合回归](../../benchmark/parallix/device-array.cc)用了两个逐元素内核，连续执行 257 轮。4,097 个输入的调度次数从 514 次降到 1 次，中间数组回读为 0 字节。CPU、两种 CPU JIT、Metal、Vulkan（MoltenVK 和 SwiftShader）、WebGPU（Dawn）和 OpenCL 的最终结果都与 [Warp CPU 参考](../../benchmark/parallix/device-iterate-reference.py)逐位相同。这个例子统计调度次数，实际耗时还取决于设备和公式。

主机数组版本可用 `Scratch("velocity")` 省去临时数组的最终回读。仍要绑定主机存储，初值会参与计算，调用后不要依赖临时数组在主机上的内容。首次使用就无条件完整覆盖的数组可以跳过上传。条件写入和有间隙的视图保留原值。原子数组也能标记为临时数组。

使用[常驻数组](#让数据留在显卡上)可在多次 `Run` 和 `Map` 之间复用计算结果。`Tape` 保留前向结果，反向计算可整批提交。HashGrid 仍在主机构建。执行失败时不保证部分结果可用。尚无用户自定义流或原生图捕获。

### 切片、转置和不同长度的数组

额外包含 `<parallix/core/view.h>` 和 `<parallix/core/launch.h>`。下面将一块 2×3 的存储按 3×2 的顺序读出。

```cpp
std::array<float, 6> viewSource{1, 2, 3, 4, 5, 6}, viewResult{};
const auto copyView = Kernel([] {
    const auto src = Input("src");
    const auto dst = Buffer("dst");
    dst.Store(Tid(), src[Tid()]);
});
computer.Run(copyView, {View(viewSource, {2, 3}).Transpose(), View(viewResult, {3, 2})});
```

`viewResult` 为 `{1, 4, 2, 5, 3, 6}`。`View` 借用一至四维 f32 存储。`Transpose`、`Flip`、`Slice(axis, first, count, step)`、单维扩展 `Broadcast` 和连续视图的 `Reshape` 都不复制元素。调用者保持数组存活到执行结束。GPU 按物理范围传输，范围包括切片间隙，地址由设备端计算。编译缓存区分直接寻址与带步长或短输入保护的程序。

传入视图时，以首个可写视图确定运行域，全只读时使用首个输入。可写视图的元素数必须一致，禁止重复地址写入和不同绑定的物理区间重叠。只读输入可长可短，越界读取返回零。用 `Rank(a)`、`Size(a)` 和 `Extent(a, axis)` 获取秩、元素总数和单轴长度。`At(a, {row, col})` 按坐标读取，`LoadVector3(a, row, col)` 连读三列。[矩阵乘法用例](../../benchmark/parallix/views.cc)示范了用 `ForRange` 遍历运行时长度。

#### 判断有没有传入数组

用 `Select(a, x, y)` 判断数组有没有底层存储，用 `!a` 判断它是否缺失。要判断元素个数，用 `Size(a)`。下面传入空指针，结果为 `{0, 0, 0}`。

```cpp
std::array<float, 3> result{};
const auto choose = Kernel([] {
    auto a = Input("a");
    Buffer("out").Store(Tid(), Select(a, Constant(1), Constant(0)));
});
computer.Run(choose, {View(std::span<float>{}), View(result)});
```

把第一个参数换成 `View(viewSource).Slice(0, 1, 0)`，结果变为 `{1, 1, 1}`。这个切片长度为零，仍指向原数组。全零数组也走真分支。条件只读启动参数，梯度只传给被选中的分支。详见[数组条件测试](warp-coverage.md#合并数组条件与梯度结果)。

### 组内规约与前缀扫描

额外包含 `<parallix/core/nodes/tile.h>`。每个 Tile 处理连续的 64 个 f32 元素。下面用 65 个输入展示最后一组只有一个有效元素的情况。启动方式与普通计算图相同。

```cpp
const auto scan = Kernel([] {
    const auto data = TileLoad(Input("data"));
    TileStore(Buffer("prefix"), TileScanInclusive(data));
    TileStore(Buffer("total"), TileSum(data));
});

std::vector<float> weights(65, 1.0f), prefix(65), groupTotals(65);
computer.Run(scan, {weights, prefix, groupTotals});
```

第一组的 `prefix` 从 1 递增到 64，`groupTotals` 的前 64 个元素都是 64。第二组重新开始，两个数组的最后一个元素都是 1。跨组求和还需要后续规约。

- **读写与边界**。每个线程持有一个元素，可直接写 `TileSum(data * data)`。最后一组缺少的输入按零读取，无效线程参与同步，跳过数组写入和原子更新。组内运算包含这些补零位置，求最小值、最大值或先做非零偏移时需按用途选择填充值。输入视图可比输出短。
- **组内交换**。`TileLane()` 返回 0 到 63。`TileExtract(data, index)` 读取同组指定位置，越界返回零。`TileFromThread(data, UInt(3))` 广播第 4 个线程的值。`TileFromThread({2, 3}, data, UInt(3))` 只填充 2×3 个元素。`TileLoadIndexed` 传入数组绑定时使用全局下标，传入已加载的 Tile 时使用组内下标。
- **规约与排序**。`TileSum`、`TileMin`、`TileMax`、`TileDot` 复制组内结果到所有线程。极值相同时 `TileArgMin` 和 `TileArgMax` 返回最小的组内下标。自定义结合运算可用 `TileReduce`。`auto [keys, values] = TileSort(k, v);` 按有限浮点键升序排列，同步置换数据，不保证稳定性。
- **矩阵**。寄存器上的 `TileTranspose`、`TileMatMul` 和 `TileDiagAdd` 使用行主序 8×8 矩阵，每线程一个元素。`TileMatMul(a, b, c)` 返回乘积加上 `c`，保留原来的输入。对角加法取第二个 Tile 的前 8 项。`TileAxpy(alpha, x, y)` 返回更新后的 `y`。
- **参与规则**。在建图回调顶层执行跨线程交换。把交换放入动态分支或循环会在建图时报错。尚未提供导数的组内交换，例如前缀扫描，反传时会拒绝构图。

GPU 通过组内共享内存和屏障交换 32 位数据，整个内核只提交一次。CPU 和两个 CPU JIT 按相同的交换顺序分阶段运行，线程组之间可并行。完整组与需要尾部检查的程序分别缓存。规约的加法顺序固定，和其他浮点规约顺序可能有舍入差异。

通过 `Computer.Run` 启动时会根据元素数自动选择尾组保护。直接从生成器导出 Tile 内核时，若启动元素数可能不是 64 的倍数，需要先用 `Detail::Recording::MaskTail(kernel)` 生成带保护的图，再按需展开视图寻址。

#### 读取向量或矩阵里的一个分量

包含 [linear.h](core/nodes/linear.h) 和 [tile-view.h](core/nodes/tile-view.h)。先写 Tile 的坐标，再写元素内的下标。下面每个线程都读取第 2 行第 3 列向量的第二个分量，结果为 12。

```cpp
std::array<float, 64> data{1, 2, 3, 4, 5, 6};
auto output = computer.Map(data, [](auto x) {
    auto tile = TileFromLanes({2, 3}, Vec({x, x * 2.f}));
    return TileExtract(tile, {UInt(1), UInt(2), UInt(1)});
});
auto values = output.Get();
```

下标从零开始，可以用 `TileLane()` 等动态表达式。省略最后一个下标可取整个向量。对矩阵元素，追加一个下标取一行，追加两个取单个值。共享 Tile 最多 64 个元素，复合元素支持 FP32。可用 `TileRead` 读取本线程的完整元素。见[并发提取和反传验证](warp-coverage.md#合并多维元素提取和反传结果)。

#### 两个不同形状的矩阵相乘

包含 [tile.h](core/nodes/tile.h) 和 [tile-view.h](core/nodes/tile-view.h)。用 `TileFromLanes` 标出两个矩阵的行数和列数。每组 64 个位置，各矩阵从组首开始按行存放。下面的乘积前四项为 `4, 5, 10, 11`，其余位置为零。可把 `product` 直接传给下一次 `Map`，需要主机数据时再调用 `Get()`。

```cpp
std::array<float, 64> a{1, 2, 3, 4, 5, 6};
std::array<float, 64> b{1, 0, 0, 1, 1, 1};
auto product = computer.Map(a, b, [](auto x, auto y) {
    return TileMatMul(TileFromLanes({2, 3}, x), TileFromLanes({3, 2}, y));
});
auto values = product.Get();
```

`TileMatMul(a, b, c, alpha, beta)` 返回 `alpha * (a @ b) + beta * c`。要直接更新共享的 `c`，调用 `TileMatMulInplace(a, b, c, alpha, beta)`，两个系数默认都是 1。系数是建图时的浮点常量。若 `beta` 为正零或负零，将跳过旧值读取，可用 `TileEmpty` 作输出。当前支持 FP32，每个输入矩阵和结果矩阵分别最多 64 个元素。见[逐位对照和限制](warp-coverage.md#合并矩形矩阵乘法和反传结果)。

#### 对分块计算求导

在同一内核里使用 `Grad` 或 `Gradients`，额外包含 [gradient.h](core/nodes/gradient.h)。下面对每组的平方和求导。每组只给第一个输出权重 1，因此每个输入得到 `2 * x`。

```cpp
const auto kernel = Kernel([] {
    const auto x = TileLoad(Input("x"));
    const auto energy = TileSum(x * x);
    const auto seed = Select(TileLane() < UInt(1), Constant(1), Constant(0));
    TileStore(Buffer("dx"), Grad(energy, x, seed));
});
```

`TileSum` 和 `TileDot` 把结果复制给全组。省略 `seed` 时，每个有效输出都贡献权重 1，完整组的梯度会再乘 64。最后一组按有效线程数累加。只在输出端屏蔽无效权重，转置等中间步骤仍可以通过补零线程传递有效梯度。

- f32 寄存器上的广播、常量及动态下标取值、求和、点积、转置、8×8 矩阵乘法可以和逐元素表达式一起求导。重复读取同一位置会把各次梯度累加到原位置。
- [tile-view.h](core/nodes/tile-view.h) 的 `TileMap` 支持一元、二元和 3 到 8 个同形状输入。例如 `TileMap({x, y, z}, [](auto v) { return v[0] * v[1] + v[2]; })`。按名调用多输入版本时用 `Warp::TileFunction` 打包接受 `std::span<const Value>` 的回调。
- 共享视图可以直接写 `a * b`、`a / scale`、`-a` 等表达式。两个 Tile 的形状需要相同。以 `TileLoad` 返回的值为求导目标，`TileRead` 记录读取当时的内容。对同一块共享存储先读、局部覆盖、再读，梯度会分别传回各次读取对应的写入源。

下面用每组前 8 个权重对 8×8 矩阵的行和求导。按轴求和会去掉指定轴，因此种子也取长度为 8 的视图。

```cpp
auto kernel = Kernel([] {
    const auto x = TileLoad(Input("x"));
    const auto weights = TileLoad(Input("weights"));
    const auto grid = TileReshape(x, {8, 8});
    const auto rows = TileSum(grid, 1);
    const auto seed = TileView(weights, {0}, {8});
    TileStore(Buffer("dx"), Grad(rows, x, seed));
});
```

`TileExtract(grid, std::array{row, col})` 按轴检查无符号下标。任一坐标越界时，取值和对源数据的梯度都为零。`TileScatterAdd` 的重复写入按线程顺序累加，`TileScatterMasked` 和组内 `TileStoreIndexed(index, value)` 需要不同的有效目标下标。上述梯度规则限于组内操作，跨组索引写回和任意自定义规约仍缺通用反传。

### 一组线程查一条射线

复用前面创建的 `mesh`，包含 `<parallix/core/nodes/query.h>`。每组最多 64 个线程一起查一条射线。下面统计射线穿过的图元包围盒数量。上例只有一个三角形，数组各项之和为 1。要判断是否真的命中三角形，仍需精确求交。

```cpp
const auto candidates = Kernel([] {
    const auto scene = Table("scene");
    const auto out = Buffer("counts");
    const auto z = Constant(0);
    const auto query = TileBvhQueryRay(scene, {z, z, z}, {z, z, Constant(1)});
    const auto n = Local(z);
    While(
        [&] { return TileQueryValid(query); },
        [&] {
            const auto id = TileBvhQueryNext(query);
            If(id < UInt(UINT32_MAX), [&] { n.Set(n.Get() + 1.0f); });
        });
    out.Store(Tid(), n.Get());
});

std::array<float, 64> counts{};
computer.Run(candidates, {counts}, {}, {mesh.Words()});
```

- 在建图回调顶层创建查询。同一组的有效线程必须传入相同参数，按相同顺序调用 `Next`。最后一组按实际线程数推进。
- `TileQueryValid` 初始为真，返回一整批空结果后变为假。每轮每个线程最多取到一个原始编号。`UINT32_MAX` 表示当前线程没有候选，其他线程仍可能有值。不要用单个线程的结果决定整组是否退出。
- 盒查询使用 `TileBvhQueryAabb` 和 `TileBvhQueryNext`。按面包围盒筛选使用 `TileMeshQueryAabb` 和 `TileMeshQueryAabbNext`。候选顺序取决于树的布局。

### 体数据采样与写入

包含 `<parallix/core/volume.h>` 和 `<parallix/core/nodes/volume.h>`。下面构造一个 2×2×2 的标量场，在中心做三线性插值，同时求出沿 x 轴的变化率。

```cpp
Volume field({2, 2, 2}, std::array<float, 8>{0, 1, 2, 3, 4, 5, 6, 7});
const auto sampleField = Kernel([] {
    const auto data = Table("field");
    const auto h = Constant(0.5f);
    const auto [value, grad] = VolumeSampleGradF(data, {h, h, h}, UInt(1));
    Buffer("value").Store(Tid(), value);
    Buffer("slope").Store(Tid(), grad.x_);
});

std::array<float, 1> sample{}, slope{};
computer.Run(sampleField, {sample, slope}, {}, {field.Words()});
```

结果为 `sample[0] == 3.5f` 和 `slope[0] == 4.0f`。梯度在索引空间计算。若输入为世界坐标，先用 `VolumeWorldToIndex` 转换位置。方向向量使用带 `Dir` 后缀的变换，忽略平移。

如果下一步还要采样，额外包含 `<parallix/core/nodes/atomic.h>` 和 `<parallix/core/task-graph.h>`。下面把原点的值改为 8，再从同一块设备内存读取，中心值变为 4.5。两个 kernel 共用同名、同长度的 `AtomicBuffer`，只提交一次。

```cpp
const auto paint = Kernel([&] {
    const auto data = AtomicBuffer("field", field.WordCount());
    VolumeStoreF(data, UInt(0), UInt(0), UInt(0), Constant(8));
});
const auto readPainted = Kernel([&] {
    const auto data = AtomicBuffer("field", field.WordCount());
    const auto h = Constant(0.5f);
    const auto [value, grad] = VolumeSampleGradF(data, {h, h, h}, UInt(1));
    Buffer("value").Store(Tid(), value);
    Buffer("slope").Store(Tid(), grad.x_);
});
TaskGraph updateField{paint, readPainted};
updateField.Scratch("field");
computer.Run(updateField, {sample, slope}, {}, {}, {field.MutableWords()});
```

这里 `Scratch("field")` 省去整块体数据的最终回读，只取采样值和斜率。调用后不要依赖主机上的 `field` 内容。如果还要在主机读取更新后的体素，去掉这行即可，两个 kernel 之间仍然无需回传。

- `Volume` 接受连续的 `float`、`std::int32_t` 或 `Point3` 数据。索引从零开始，按 `(x * ny + y) * nz + z` 排列。越界读取返回指定的背景值，越界或格式不匹配的写入被忽略。整数值在图中保留为 32 位补码。
- 标量和向量可选最近邻 `UInt(0)` 或三线性 `UInt(1)`，整数只支持最近邻。`VolumeSampleIndex` 和 `VolumeSampleGradIndex` 可从独立的 `Input` 按体素编号取标量。当前使用稠密存储，尚不能直接加载稀疏 NanoVDB。
- 索引与世界坐标之间的位置、方向变换接受 FP32 或 FP64 三分量向量，支持反向求导。变换系数仍按 FP32 存储。两种精度的反向公式按 Warp 1.20.1 分别实现，见[坐标变换专项](warp-coverage.md#合并体数据变换与梯度结果)。
- 对只读 `Table` 采样后，`Grad(sample, x)` 可求坐标导数。`VolumeSampleGradF` 的返回值和三个空间梯度分量可以一起传给 `Gradients`。坐标反传包含三线性基函数的混合二阶偏导。可写表在反传时会被拒绝，以免使用已修改的体素。
- `VolumeSampleIndex` 和 `VolumeSampleGradIndex` 可选第六个参数 `AtomicBuffer("d_voxels", n)`。长度必须等于外部体素输入的逻辑长度。用零初始化，反传会把每个采样点的贡献累加到对应体素。重叠的浮点更新可能随执行顺序产生舍入差异。不传这个参数也可对坐标和背景求导。
- 每个体素安排一个写入线程。向量的三个分量分别原子更新，不能保证其他线程一次读到完整向量。

### 按组累加与压栈

额外包含 `<parallix/core/nodes/tile-write.h>` 和 `<parallix/core/nodes/tile-stack.h>`。下面把每组数据按线程编号分进四个桶，累加每个桶的值，再用栈按桶编号从大到小取出为正的总和。输入的前 64 个值都是 1，最后 5 个值也都是 1。

```cpp
const auto histogram = Kernel([] {
    const auto a = TileLoad(Input("values"));
    const auto lane = TileLane();
    const auto sums = TileScatterAdd(TileZeros(), lane % UInt(4), a, Tid() < Count());
    const auto stack = TileStack(4);
    (void)TileStackPush(stack, sums, Constant(0) < sums);
    const auto [value, slot] = TileStackPop(stack);
    TileStore(Buffer("popped"), Select(slot < UInt(UINT32_MAX), value, Constant(0)));
});

std::vector<float> ones(69, 1.0f), popped(69);
computer.Run(histogram, {ones, popped});
```

第一组弹出四个 16，第二组依次弹出 1、1、1、2，两组剩余位置均为 0。每次调用 `TileStackPush` 和 `TileStackPop` 都是整组操作，单个线程一次最多处理一个值。压入时按线程号从小到大分配槽位，弹出时按槽位从大到小分配。容量不足时丢弃多余值，空弹出和未入栈都以 `UINT32_MAX` 表示无有效槽位。用 `TileStackCount` 读数量，用 `TileStackClear` 清空。

`TileStack(64)` 默认存 FP32。要存线程编号，写 `TileStack(64, ScalarType::U32)`，然后用 `TileStackPush(stack, Tid(), enabled)`。每次压入的类型必须和声明相同。支持 8、16、32、64 位有符号和无符号整数，以及 FP16、BF16、FP32、FP64。组内共有 3,968 个可分配的共享字，每个 64 位槽位用两个字，其他标量用一个字。已有 Tile 和其他栈会占用同一份空间。Warp 不保证并发压栈的线程顺序，跨实现比较时要用返回的槽位跟踪值。详见[按槽位核验的测试](warp-coverage.md#合并共享栈与分块随机数结果)。

- `TileScatterAdd` 和 `TileScatterMasked` 返回更新后的 Tile。前者按源线程顺序累加，后者应确保每个有效写入位置唯一。`TileSliceIndexed` 允许负索引，例如 `UInt(UINT32_MAX)` 表示最后一个元素。
- `TileStoreIndexed`、`TileAtomicAdd` 和 `TileAtomicAddIndexed` 写入全局 `AtomicBuffer`。f32 按原始位存放，可用 `std::bit_cast` 与 u32 转换。连续原子加默认从槽位 0 开始，传入 `Tid() - TileLane()` 作为偏移可让每组写入独立区间。越界更新跳过，原子加返回零。
- 标量接口 `AtomicAddF` 和 Tile 的全局浮点原子加使用比较交换重试。同一位置有多个写入者时，更新顺序由设备调度决定。若要求浮点累加顺序固定，可先按组做 `TileScatterAdd`，把各组结果分别写出，再按固定顺序合并。

#### 把一个小块加到二维数组中

包含 [tile-write.h](core/nodes/tile-write.h)、[tile-view.h](core/nodes/tile-view.h) 和 `<array>`。下例把 2×3 个值乘以 2，从目标数组的第 1 行、第 2 列开始累加。行列从零开始。

```cpp
const auto update = Kernel([] {
    auto x = TileLoad(Input("x"));
    auto tile = TileFromLanes({2, 3}, x * 2.f);
    auto target = AtomicBuffer("sum", {4, 5}, ScalarType::F32);
    auto old = TileAtomicAdd(target, tile, {UInt(1), UInt(2)});
    TileStore(Buffer("old"), old);
});
std::array<float, 64> x{1, 2, 3, 4, 5, 6}, old{};
std::array<std::uint32_t, 20> sum{};
computer.Run(update, {x, old}, {}, {}, {sum});
```

`sum` 按行存放 FP32 的原始位。更新后，第 1 行末尾为 2、4、6，第 2 行末尾为 8、10、12。`old` 收到更新前的值，未参与的位置补零。示例使用同步的主机数组接口，方便检查结果。

- `TileAtomicAdd(target, tile, {row, col})` 接受一到四个偏移，也可以用 `std::span` 传入。偏移省略时各轴从零开始。
- `TileAtomicAddIndexed(target, indices, tile, {row, col}, 1)` 用一维索引 Tile 重排列。索引长度等于源块列数。先加偏移，再检查边界。越界时不写入并返回零。
- 反传时，`seeds` 是与目标数组同形的梯度数组。用 `auto weight = TileAtomicAddGrad(seeds, tile, {row, col});` 取出各输入位置的权重，随后调用 `Grad(tile, x, weight)`。按轴写入时用 `TileAtomicAddIndexedGrad(seeds, indices, tile, {row, col}, 1)`。额外包含 [gradient.h](core/nodes/gradient.h)。这一步只读取梯度，无需再次执行原子加。使用跨内核 Tape 时尚需显式安排该步骤。

参见[并发和梯度对照](warp-coverage.md#合并分块原子加和反传结果)。

### 复数 FFT 和逆变换

包含 `<array>` 和 `<parallix/core/nodes/tile-fft.h>`。`Map` 可以直接接收 `Vector2` 或 `Vector3` 结果，每个分量返回一个设备数组。下面把实部和虚部分开上传，将频谱留在设备上，最后只读回时域实部。

```cpp
std::array<float, 64> real{}, imag{};
real[0] = 1;
auto [u, v] = computer.Map(real, imag, [](auto x, auto y) {
    return TileFft({x, y});
});
auto [rx, ry] = computer.Map(u, v, [](auto x, auto y) {
    return TileIfft({x, y});
});
auto values = rx.Get();
```

两个方向均不缩放，所以 `values[0]` 为 64。恢复输入时要除以变换长度。也可以在一次 `Map` 里嵌套 `TileIfft(TileFft({x, y}))`，只提交一次。

默认每组处理一行 64 个复数。需要多行或不同长度时，额外包含 `<parallix/core/nodes/tile-view.h>`。例如每组做两次 5 点变换。

```cpp
auto [a, b] = computer.Map(real, imag, [](auto x, auto y) {
    return TileFft({TileFromLanes({2, 5}, x), TileFromLanes({2, 5}, y)});
});
```

最后一维是变换长度。实部和虚部使用相同的形状，每组最多 64 个 FP32 复数。上例的前 10 个位置依次存放两行数据，剩余位置补零。结果可直接传给下一次 `Map`。需要在同一张图里继续使用共享 Tile 时，可以保留它的形状。详见[变换与反传核验](warp-coverage.md#合并复数变换与反传结果)。

### 求解 8×8 方程组

包含 `<parallix/core/nodes/tile-factor.h>`。每组输入一块行主序对称正定矩阵和一块右端项矩阵，每列是一个右端项。下面求解 `4I × X = I`，结果是对角线为 0.25 的矩阵。

```cpp
const auto solve = Kernel([] {
    const auto factor = TileCholesky(TileLoad(Input("matrix")));
    const auto rhs = TileLoad(Input("rhs"));
    TileStore(Buffer("solution"), TileCholeskySolve(factor, rhs));
});

std::array<float, 64> coefficients{}, rhsValues{}, solution{};
for (unsigned i = 0; i < 64; i += 9) {
    coefficients[i] = 4;
    rhsValues[i] = 1;
}
computer.Run(solve, {coefficients, rhsValues, solution});
```

上例用满一组 64 个线程。默认读取下三角，分解和求解都传入末尾参数 `UInt(1)` 可改用上三角。已有三角因子时可直接用 `TileLowerSolve` 或 `TileUpperSolve`。带 `Inplace` 后缀的入口可直接更新共享 Tile，也能更新 `Local` 变量。用 `TileCholeskyInplace(a, UInt(0), false)` 仅写下三角并保留上三角原值。

### 求解小矩阵并跨内核求导

额外包含 `<parallix/core/nodes/tile-view.h>`、`<parallix/core/nodes/tile-factor.h>` 和 `<parallix/core/tape.h>`。下面先把对称正定矩阵分解成下三角因子 `L`，再解 `L X = Y`，最后对原始矩阵和右端项同时求导。

```cpp
std::array<float, 64> a{}, y{}, w{};
for (int i = 0; i < 6; ++i) a[7 * i] = 4;
for (int i = 0; i < 24; ++i) y[i] = w[i] = 1;

auto matrix = computer.Upload(a);
auto rhs = computer.Upload(y);
auto weights = computer.Upload(w);
Tape tape(computer);
auto factor = tape.Map(matrix, [](auto x) {
    return TileCholesky(TileFromLanes({6, 6}, x));
});
auto solution = tape.Map(factor, rhs, [](auto l, auto b) {
    return TileLowerSolve(TileFromLanes({6, 6}, l), TileFromLanes({6, 4}, b));
});
auto [da, dy] = tape.Gradients(solution, std::array{matrix, rhs}, weights);
auto values = solution.Get();
```

`TileFromLanes` 按行主序读取每组开头的有效元素。上例每组前 36 个元素存矩阵，前 24 个存右端项，`values` 的前 24 个值都是 0.5。梯度 `da` 和 `dy` 仍在设备上。可以把形状换成 `{6}` 处理单个右端项。当前分解和求解支持 1 至 8 阶 FP32 方阵，每个 Tile 最多 64 个元素，多组输入按每组 64 个元素排列。另见[逐位验证与传输计数](warp-coverage.md#合并分块分解和三角求解结果)。

### 矩阵分解

包含 `<parallix/core/nodes/decompose.h>`。每个线程独立处理一个小矩阵。下面从形变矩阵提取带符号的最小奇异值，用它的符号判断是否发生反射。

```cpp
const std::vector<float> stretch{0.5f, -0.5f};
const auto signedScale = computer.MapHost(stretch, [](auto z) {
    const auto deformation = Diag(Vector3{Constant(3), Constant(2), z});
    const auto [u, sigma, v] = Svd3(deformation);
    return sigma.z_;
});
```

`Svd3` 返回两个旋转矩阵和一组三个按绝对值降序排列的奇异值。重建公式是 `u * Diag(sigma) * Transpose(v)`。这里结果约为 `{0.5, -0.5}`。`Svd2` 的两个奇异值均非负。`Qr3` 返回 Q 和 R，`Eig3` 返回的对称矩阵特征向量按列存放，特征值与列一一对应，不另排序。

用 `Mat` 构造的矩阵可以直接求导。再包含 `<parallix/core/nodes/linear.h>` 和 `<parallix/core/nodes/gradient.h>`。下面的 `a` 和 `weights` 是同一张图里同精度的 3×3 矩阵。输出的 `gradient` 表示用 `weights` 对伸长矩阵各分量加权求和后，对输入 `a` 求得的梯度。

```cpp
const auto [u, sigma, v] = Svd3(a);
const auto rotation = u * Transpose(v);
const auto stretch = Transpose(rotation) * a;
const auto gradient = Grad(stretch, a, weights);
```

四种分解都支持 FP16、FP32 和 FP64 的前向与一阶反传，也可以把已有的输出变量传给 `Svd3(a, u, sigma, v)`。因子和反传可留在同一个设备内核中。重根和奇异输入的梯度可能出现无穷或 NaN。见[百万组形变示例](../../benchmark/parallix/polar.cc)及[逐位验收办法](warp-coverage.md#小矩阵分解与反传)。

对于 8×8 一般矩阵，使用 `<parallix/core/nodes/tile-factor.h>` 中的 `TileLu`。沿用前面求解 8×8 方程组时的 `coefficients`，一次提交即可得到分解结果、换行记录和状态码。

```cpp
const auto factorize = Kernel([] {
    const auto [lu, pivots, info] = TileLu(TileLoad(Input("matrix")));
    TileStore(Buffer("packed"), lu);
    TileStore(Buffer("swaps"), Float(pivots));
    TileStore(Buffer("status"), Float(info));
});

std::array<float, 64> packed{}, swaps{}, status{};
computer.Run(factorize, {coefficients, packed, swaps, status});
```

LU 的严格下三角存放 L 的非对角元素，上三角存放 U。`pivots` 的前 8 个线程依次给出从 0 开始的换行编号。`info` 在整组内相同，成功返回 0，遇到零主元返回第一个零主元的位置，从 1 开始计数。

对称不定矩阵可用 `TileLdlt(matrix)` 或 `TileLdlt(matrix, UInt(1))`，分别读取下三角或上三角。连续两项相同的负主元编号表示一个 2×2 块，第二行与编号为 `p` 的行交换，对应的列也一起交换。编号按 `-(p + 1)` 的 u32 补码返回，解码时使用 `UInt(0) - code - UInt(1)`。单行主元仍直接返回非负编号。

### 对带主元的分解求导

包含 `<array>`、`<parallix/core/nodes/tile-view.h>`、`<parallix/core/nodes/tile-factor.h>` 和 `<parallix/core/nodes/gradient.h>`。例如对 2×2 矩阵做 LDLT 分解，再求打包因子之和对原矩阵的梯度。

```cpp
std::array<float, 64> a{4, 2, 2, 3};
auto [packed, gradient] = computer.Map(a, [](auto x) {
    const auto [f, pivots, info] = TileLdlt(TileFromLanes({2, 2}, x));
    const auto y = TileRead(f);
    return std::array{y, Grad(y, x)};
});
auto values = packed.Get();
```

每组按行存放一个矩阵，补齐到 64 个 FP32 元素。这里两个对角因子是 4 和 2，下三角系数是 0.5。`gradient` 仍留在设备上。只需要 LU 时，把 `TileLdlt` 换成 `TileLu` 即可。

带形状的输入支持 1 至 8 阶方阵。三个结果分别是同形状的因子矩阵、长度等于阶数的主元向量和长度为 1 的状态。用 `TileRead(info)` 读取状态，只有第一个线程存放有效值。对无奇异主元的矩阵可以用 `Grad(y, x, seed)` 指定各因子分量的权重。详见[与 Warp 的逐位对照](warp-coverage.md#合并带主元的分解结果)。

### 修改 Tile 的一列再逐行求和

包含 `<parallix/core/nodes/tile-view.h>`。每组 64 个线程负责一个 8×8 矩阵。取出第三列翻倍，原矩阵通过共享存储看到修改。每行的和为 9，只有输出的前 8 个位置被写入。

```cpp
const auto updateColumn = Kernel([] {
    const auto matrix = TileReshape(TileLoad(Input("source")), {8, 8});
    const auto column = TileView(matrix, {0, 2}, {8, 1});
    TileAssign(column, TileMap(column, [](auto x) { return x * 2.0f; }));
    const auto rowSums = TileReduce(matrix, 1, [](auto a, auto b) { return a + b; });
    TileStore(Buffer("sums"), rowSums);
});

std::array<float, 64> blockValues{}, rowTotals{};
blockValues.fill(1);
computer.Run(updateColumn, {blockValues, rowTotals});
```

`TileEmpty` 分配未初始化的共享存储。共享视图支持 1 至 5 维、总计 1 至 64 个 f16、f32 或 u32 元素。不同操作支持的类型有差异。`TileView` 可以指定负步长，`TileSqueeze` 删除长度为 1 的轴。`TileTranspose` 对二维共享视图交换形状和步长，仍指向同一份数据。`TileReshape` 要求连续布局，转置后的连续矩阵按底层存储顺序重排。对寄存器值首次创建视图时会复制到共享存储，之后应保留返回的句柄。重叠的 `TileAssign` 先读取全部源值再写入。所有线程必须参与组内操作。

### 每个线程独享一个数组

包含 `<parallix/core/nodes/array.h>`。下面每个线程都把自己的输入写入 2×3 数组的最后一格，再从一维别名读回。第一格仍是 0，因此 `privateResult` 与输入 `x` 相同。

```cpp
const auto privateResult = computer.MapHost(x, [](auto v) {
    const auto a = Zeros({2, 3});
    SetAt(a, {UInt(1), UInt(2)}, v);
    const auto flat = Array(a, {6});
    return flat[UInt(5)] + a[UInt(0)];
});
```

数组形状在建图时固定。`Zeros` 每次执行到声明都会清零，`Empty` 要求先写后读。`Array` 还可以引用已有输入、只读字表和可写原子缓冲区。原始绑定的偏移可随线程变化，嵌套视图的偏移必须为常量，单位均为 32 位字。越界读取返回零，越界写入无效。`Cast(v, ScalarType::U32)` 保留位模式，数值转换使用 `ToUInt(v)`。

### 在设备上查找有序数组

除了 `<parallix/parallix.h>`，还需包含 `<parallix/core/kernel.h>`、`<parallix/core/nodes/array.h>` 和 `<array>`。下面的 i16 表按有符号数升序排列，前两个查询键是 -1 和 3。重复的 3 对应第一个匹配下标，9 超出上界时返回最后一个元素下标。结果为 `{1, 2, 4, 4}`。

```cpp
const auto findKeys = Kernel([] {
    const auto xs = Array(Table("sorted"), {5}, ScalarType::I16);
    const auto keys = Array(Table("keys"), {4}, ScalarType::I16);
    const auto result = Buffer("result");
    result.Store(Tid(), Float(LowerBound(xs, keys[Tid()])));
});
std::array<std::uint32_t, 5> sorted{0xfffe, 0, 3, 3, 8};
std::array<std::uint32_t, 4> keys{0xffff, 3, 4, 9};
std::array<float, 4> result{};
computer.Run(findKeys, {result}, {}, {sorted, keys});
```

- `LowerBound(xs, key)` 接受一维有序数组。用 `Input("sorted")` 绑定 f32 数组时可传带步长的一维视图。二维表即使只有一行或长度为零也会在启动前被拒绝。需要按物理顺序搜索连续二维表时，先确认展平后仍是升序，再用 `Reshape` 转成一维。
- `LowerBound(xs, begin, end, key)` 只查找左闭右开区间。两个端点都用 i32 或都用 u32，范围满足 `0 <= begin <= end <= Size(xs)`。空区间返回起点。查询键与数组元素类型必须一致。
- `Array`、`Empty`、`Zeros` 支持 8、16、32、64 位有符号和无符号整数，以及 F16、BF16、F32、F64。形状、下标和 `Size` 均按元素计数。每个 8 位或 16 位元素独占一个 u32 字的低位。64 位元素按低字在前占两个字，别名偏移仍按字计数。
- 64 位元素的任一半越界时，整个元素读零、写入无效。写入同一元素的线程必须互斥。共享内存上的 64 位原子操作会在建图时报错。浮点 `View` 的步长接口仍只接受 f32。

### 二维纹理采样和坐标梯度

包含 `<parallix/core/nodes/texture.h>`、`<parallix/core/nodes/gradient.h>` 和 `<parallix/core/view.h>`。例如在一张 2×2 灰度图的中线上取三个点。用 `View` 分别传入 4 个像素和 3 个采样坐标。

```cpp
const auto sampleImage = Kernel([] {
    const auto image = Texture(Input("pixels"), {{2, 2}});
    const auto u = Input("u")[Tid()];
    const auto intensity = TextureSample(image, {u, Constant(0.5f)})[0];
    Buffer("gray").Store(Tid(), intensity);
    Buffer("du").Store(Tid(), Grad(intensity, u));
});

std::array<float, 4> pixels{1, 3, 5, 7};
std::array<float, 3> positionsU{0.25f, 0.5f, 0.75f}, gray{}, du{};
computer.Run(sampleImage, {View(pixels), View(positionsU), View(gray), View(du)});
```

`gray` 为 `{3, 4, 5}`，中心的 `du` 为 4。`TextureLayout` 按宽、高、深描述尺寸，通道交错存放。默认使用归一化坐标、边缘钳制和线性过滤。纹理可以有 1、2 或 4 个通道，采样结果按通道顺序排列。最近点过滤的坐标梯度为零。

可用 `Warp::Apply("texture_sample", std::array{image, Vec({u, v}), lod})` 取双通道或四通道结果，三维纹理使用 `Vec({u, v, w})`。对双通道的 `color` 调用 `Gradients(color, std::array{u, v, lod}, Vec({Constant(1), Constant(-0.5f)}))`，能同时求两条坐标导数和细节级别导数。使用这些调用时再包含 `<parallix/core/nodes/warp.h>` 和 `<parallix/core/nodes/linear.h>`。像素是只读资源。

直接传入 f32 数据时，已有的 mip 级别按从大到小的顺序连续排列。也可以在上传前用 `PackTexture(layout, std::as_bytes(std::span{data}))` 从原始图像生成字表，作为 `Table` 绑定给 `Texture`。设 `layout.levels_ = 0` 生成完整的 mip 链。用 `TextureSample(image, {u, v}, lod)` 指定浮点细节级别。图中按需读取相邻级别，空间过滤和级别间过滤独立设置。i32 与 u32 图像只支持最近点过滤。

### 在 kernel 里检查数值

包含 `<parallix/core/nodes/diagnostic.h>`。只打印第一个线程的值，避免批量输出干扰调试。

```cpp
const auto inspect = Kernel([] {
    const auto t = Tid();
    const auto v = Input("values")[t];
    If(t < UInt(1), [&] {
        Printf("first = %.2f\n", {v});
        ExpectNear(v, Constant(1));
    });
});

std::array<float, 3> inspectValues{1, 2, 3};
computer.Run(inspect, {inspectValues});
```

输出为 `first = 1.00`。`ExpectNear` 只在绝对误差超过容差时打印，默认容差为 `1e-6`。标量支持 BF16、FP16、FP32、FP64，向量、四元数和矩阵支持 FP16、FP32、FP64。形状与分量精度必须相同，容差用同精度标量。聚合值用最大分量绝对误差判定。双精度标量保留两个原始字，形状内的分量按 Warp 的规则转 f32 显示。`Print` 会换行。`Printf` 支持常用数值格式、`%%` 和以 `Warp::Text` 传入的静态 `%s`，参数上限为 32。动态宽度、指针和长度修饰符会被拒绝。

含诊断的整批提交共用 64 KiB 日志，设备完成后一次性输出。消息内部保持完整，并发线程之间的顺序不固定。日志溢出会在执行结束后抛出 `std::overflow_error`，已执行的数组写入仍然有效。没有诊断的 kernel 不占日志空间。

**仅在受调试器控制时使用 `Breakpoint()`。** 它会中断到达该节点的 CPU 工作线程，未捕获时可能终止进程。CUDA 生成 `__brkpt()`，尚未实机验证。Metal、Vulkan、WebGPU、DirectX 12、OpenCL、HIP 和 Level Zero 在编译阶段拒绝断点。

### 批量全连接层和 ReLU

包含 `<parallix/core/nodes/dense.h>` 和 `<parallix/core/launch.h>`。下面两行输入分别是一个样本，每个样本有三个特征。权重按输出神经元逐行存储。

```cpp
std::vector<float> features{1, 2, 3, -1, 0, 2};
std::vector<float> layerWeights{1, 0, 2, 0, 1, -1};
std::vector<float> bias{1, 2};
std::vector<float> predictions(4);

const auto layer = Dense(3, 2, true);
computer.Run(layer, {View(features), View(layerWeights), View(bias), View(predictions)});
```

结果为 `{8, 1, 4, 0}`。`Dense(inputs, outputs, true)` 计算 `max(0, X × Wᵀ + b)`，省略第三个参数时只算仿射变换。批大小由输出长度除以输出宽度得到。输入长度、权重元素数、偏置长度和输出整行数会在提交前校验。每次提交可以更新输入、权重和偏置。普通后端执行同一份 [C++ 节点计算图](core/nodes/dense.cc)，支持跨步视图。

**专用张量后端**目前要求一次提交一个全连接层、连续 f32 视图和可选的 ReLU。通用 kernel 或多步骤图会报错。下面的选项共用上面的 `computer.Run`。模型的内部计算精度由相应框架决定，浮点累积顺序也可能与通用内核不同。

| 目标 | 选择与限制 |
| --- | --- |
| Apple Neural Engine | `Backend::CORE_ML`。先查 [MLComputePlan](https://developer.apple.com/documentation/coreml/mlcomputeplan-1w21n/deviceusage/preferred)。只有所有层都支持并首选 ANE 才加载执行。上面的小模型可能被拒绝 |
| 苹果 GPU 张量图 | `Backend::MPS_GRAPH`。在指定 Metal 队列运行矩阵乘、偏置和可选激活，使用 [MPSGraph](https://developer.apple.com/documentation/metalperformanceshadersgraph) 管理执行 |
| 苹果 CPU 张量计算 | `Backend::BNNS`。调用 Accelerate 的 [BNNS](https://developer.apple.com/documentation/accelerate/bnns-library) 全连接过滤器 |
| Intel NPU、GPU 或 CPU | 在 `Devices(Backend::OPENVINO)` 里选择带具体插件标识的设备，构造 `Computer computer(device);`。要求 [Intel NPU](https://docs.openvino.ai/2026/openvino-workflow/running-inference/inference-devices-and-modes/npu-device.html) 时只接受首个字段为 `NPU` 或 `NPU.序号` 的设备。没有匹配项时报告不可用。不要假定序号零就是 NPU |

Core ML 使用公开的 [CPU 和 Neural Engine 配置](https://developer.apple.com/documentation/coreml/mlcomputeunits)，没有调用 Apple 私有接口。需要预检时，在开启该后端的目标内包含 `<parallix/backend/core-ml/plan.h>`，调用 `CoreMl::Inspect(layer, dispatch)`。返回的 `layers_`、`supported_` 和 `preferred_` 分别是总层数、可使用 ANE 的层数和首选 ANE 的层数。**计算计划只表示首选设备，无法证明每次执行的物理归属。** 模型按形状、激活、权重和偏置的实际内容缓存，输入更新无需重新编译。

### 向量、矩阵和一次反向求导

包含 `<parallix/core/nodes/linear.h>` 和 `<parallix/core/nodes/gradient.h>`。沿用开头的 `computer` 和 `x`，下面计算三行两列的矩阵乘向量，再求结果长度平方对输入第一个分量的导数。

```cpp
const auto slopes = computer.MapHost(x, [](auto v) {
    const auto p = Vec({v, Constant(1)});
    const auto zero = Constant(0), one = Constant(1);
    const auto m = Mat({{one, Constant(2)}, {zero, one}, {one, zero}});
    return Grad(LengthSquared(m * p), p)[0];
});
```

结果为 `{8, 12, 16}`。每个线程计算 `(v + 2)² + 1 + v²` 的导数 `4v + 4`。矩阵和向量在录制时展开成标量节点，前向和梯度在同一个内核中执行。

- `Vec(values)` 和 `Mat(rows, columns, values)` 接受 `std::span<const Value>`，也可直接传入 `std::vector<Value>`。向量和矩阵可存放 FP16、FP32、FP64 和八种整数。同一个向量或矩阵的分量精度须一致。三种浮点精度的 2、3、4、6 阶方阵已有乘法、逐元素运算、转置、插值、归约及梯度的直接对照。行列式和逆矩阵覆盖 2、3、4 阶。形状在录制时确定，每个值最多 65,536 个分量。大矩阵优先使用分块计算。
- 整数矩阵可以直接写 `auto masked = (a & b) ^ ~c;`。还支持 `|`、`<<`、`>>`。两个输入要有相同的行列数、位宽和符号类型。移位量用同形状的矩阵逐分量指定。八种整数已有 2×3 矩阵的[逐字对照](warp-coverage.md#合并泛型标量和矩阵按位运算结果)。整数矩阵乘法与梯度尚待验证。
- `m[i][j]` 先取行再取列。静态下标越界会报错，设备端 u32 下标越界返回零。用 `Components(m)` 按行取出所有分量。`*` 表示缩放或矩阵乘法，向量点积用 `Dot`，矩阵双点积用 `DDot`，逐分量乘除用 `CwMul` 和 `CwDiv`。
- 梯度接口接受 FP16、FP32、FP64 的标量、向量和矩阵，以及 BF16 标量、整数标量和整数向量。`Grad(loss, p)` 返回与 `p` 同形状的梯度。`Grad(y, p, seed)` 要求种子与输出的形状、精度完全一致，计算雅可比矩阵转置乘种子。`Gradients(loss, std::array{p, m})` 一次反向遍历返回两个梯度，也可传第三个参数指定种子。取导对象是图中的表达式，同一节点在多个位置复用时贡献会相加。

`Grad` 和 `Gradients` 支持整数标量及向量输入。求导结果为同类型、同形状的零，符合 Warp CPU 对整数输入数组的累积规则。浮点转整数会截断该路径的梯度，其他浮点分支仍可求导。给整数输出传显式种子时，类型和形状必须匹配。

### 空间速度与力

包含 `<parallix/core/nodes/linear.h>`。用 `Spatial(角速度, 线速度)` 拼出一个六维向量。下面的物体绕 Z 轴旋转，同时沿 Y 轴以单位速度移动。求离原点两个单位的点沿 Y 轴的速度。

```cpp
const auto velocity = computer.MapHost(x, [](Value speed) {
    const auto zero = Constant(0);
    const auto twist = Spatial(Vec({zero, zero, speed}), Vec({zero, Constant(1), zero}));
    return VelocityAtPoint(twist, Vec({Constant(2), zero, zero}))[1];
});
```

输入 `{1, 2, 3}` 得到 `{3, 5, 7}`。在图内用 `Grad(velocityY, speed)` 可以对速度分量求导，本例导数为 2。

- `SpatialTop` 和 `SpatialBottom` 取前三维和后三维。表示力时，前三维是力矩，后三维是力。
- `SpatialDot`、`SpatialCross` 和 `SpatialCrossDual` 分别计算点积、两组运动的叉积以及运动与力的对偶叉积。两边的精度必须相同。
- `SpatialAdjoint(R, S)` 用两个 3×3 矩阵组成 6×6 矩阵。对角块都用 `R`，左下块用 `S`，右上块为零。反传时两个对角块的梯度都会回到 `R`。
- 六维向量和矩阵支持 FP16、FP32 和 FP64。`TransformTwist(pose, twist)` 和 `TransformWrench(pose, wrench)` 用 FP32 位姿变换运动和力。按名称调用时可用 `Warp::Apply("spatial_vector", ...)` 传两个三维向量或六个标量，空参数得到 FP32 零向量。

### 四元数和刚体变换

包含 `<parallix/core/nodes/linear.h>`。下面把每个点绕 Z 轴旋转半圈，再沿 X 轴平移 10，输出变换后的 X 坐标。

```cpp
const auto moved = computer.MapHost(x, [](auto v) {
    const auto zero = Constant(0), one = Constant(1);
    const auto q = Quat(zero, zero, one, zero);
    const auto pose = Pose(Vec({Constant(10), zero, zero}), q);
    return TransformPoint(pose, Vec({v, zero, zero}))[0];
});
```

输入 `{1, 2, 3}` 得到 `{9, 8, 7}`。只旋转向量可用 `Rotate(q, point)`。四元数按 `x, y, z, w` 排列，也可用 `Quat(Vec({x, y, z}), w)` 构造。`q1 * q2` 是 Hamilton 积，`pose1 * pose2` 表示先应用右边的变换。普通四维向量与四元数是不同的类型，种子梯度也要同型。

`Inverse(q)` 与 Warp 的 `quat_inverse` 一样返回共轭。需要表示旋转时用单位四元数。构造和旋转都保留原始分量，`Normalize(q)` 显式归一化，零范数返回单位四元数，梯度为零。`Inverse(pose)` 同时反转旋转和平移。

`Quat` 和 `Pose` 从输入推断精度。标量、旋转、平移和点要使用同一种浮点类型。用 `Float16` 或 `Float64` 构造半精度或双精度节点时，分别包含 [float16.h](core/nodes/float16.h) 或 [float64.h](core/nodes/float64.h)。例如在图中用双精度移动点，并保留原始位姿。

```cpp
const auto zero = Float64(0), one = Float64(1);
const auto origin = Vec({zero, zero, zero});
const auto pose = Pose(origin, Quat(zero, zero, zero, one));
const auto shifted = TransformSetTranslation(pose, Vec({one, zero, zero}));
const auto point = TransformPoint(shifted, origin);
```

`TransformSetTranslation` 和 `TransformSetRotation` 返回新节点。反传按 Warp 对局部变量写入字段的规则，把完整的上游梯度传给原位姿，同时把对应字段的梯度传给新值。`TransformPoint` 和 `TransformVector` 还接受同精度的 4×4 矩阵和三维向量，分别补上 1 和 0，返回乘积的前三个分量，不做透视除法。

### 查找、插值和几何采样

- `RandI(state)` 和 `RandI(state, low, high)` 返回有符号整数的 u32 补码，区间为左闭右开。`Poisson(state, rate)` 采样事件数量。按组采样的 `TileRandI`、`TileRandF` 根据种子和组内线程号派生局部随机流，重复使用相同种子会重现同一批值。需要二维数据时可以写 `auto noise = TileRandF({8, 8}, state);`。指定形状后返回共享 Tile，支持一至四维、合计 1 到 64 个元素。`TileRead(noise)` 读取当前线程的值，超出形状的线程得到零。
- 包含 `<parallix/core/nodes/noise.h>` 后，`Noise(state, p)` 和 `PNoise(state, p, periods)` 支持一至四维 f32 坐标，`CurlNoise(state, p)` 支持二至四维。用 `auto p = Vec({x, y, z, t});` 和 `auto flow = CurlNoise(state, p);` 生成随时间变化的三维向量场。对位置求导会得到四个分量，包含时间方向。也可以用 `CurlNoise(state, p, UInt(3), Constant(2), Constant(0.5f))` 指定倍频层数、频率倍率和幅度倍率。
- 每个轴的周期为正整数，按 u32 节点传入，最大为 `INT32_MAX`。例如 `PNoise(state, p, {UInt(8), UInt(8), UInt(8), UInt(4)})`。也能传入 `std::span<const Value>` 或 `std::vector<Value>`。动态周期由调用方保证有效。噪声读取当前随机状态，不消耗随机数。
- `LowerBound(a, key)` 在[一维升序标量数组](#在设备上查找有序数组)中二分查找，也可用 `LowerBound(a, begin, end, key)` 限定左闭右开区间。与 Warp 一致，键超过上界时返回最后一个元素下标，空区间返回起点。
- `SmoothStep(low, high, x)` 做限幅三次插值。`SampleCdf(state, cdf)` 从单调不减、末项为 1 的累积分布中抽取下标。
- `SampleTriangle(state)` 返回两个重心权重，可以传给 `MeshEvalPosition`。`SampleUnitDisk` 可用于镜头采样，`SampleUnitHemisphereSurface` 在正 Z 半球上按立体角均匀采样。随机状态用 `RandInit(UInt(42), Tid())` 创建。
- 通过名称建图时，`Warp::Apply` 返回单个标量、向量、矩阵或资源句柄，`Warp::ApplyComponents` 按分量顺序返回多个节点。后者对一次随机采样只推进一次完整的采样过程。`len` 取数组首轴长度。

### 复用 Warp 算子

优先用 `Cross(a, b)`、`QuatRotate(q, v)`、`MeshQueryRay(...)` 等带类型的 C++ 接口。按名建图时，包含 `<parallix/core/nodes/warp.h>`，例如 `Warp::ApplyComponents("cross", std::array{a.x_, a.y_, a.z_, b.x_, b.y_, b.z_})`。[适配器](core/nodes/warp-adapter.h)用 C++20 `consteval` 从函数签名计算输入分量数，录制时还原类型，执行时无需字符串查找。

- [Warp 1.7 弃用并在 1.10 移除旧的 `wp.select`](https://nvidia.github.io/warp/v1.20/project/changelog.html)。[旧接口](https://github.com/NVIDIA/warp/blob/v1.20.1/warp/_src/builtins.py#L14827-L14848)把假值放在真值前面。迁移时将 `wp.select(cond, b, a)` 改成 `wp.where(cond, a, b)`。C++ 用 `Select(cond, a, b)`，按名称调用用 `Warp::Apply("where", std::array{cond, a, b})`，后者还接受 u32 条件，零为假。按名调用旧的 `select` 会提示更新。
- `Warp::Apply("dot", std::array{a, b})` 可以直接接收两个 `Vec`。按名构造矩形矩阵时先传 `Warp::Dimensions({rows, columns})`，再传行优先的分量。省略分量时填零，只传一个标量时用它填充。省略形状时只从分量数推断方阵。原有展平适配器的 `arity_` 只描述其首选展平重载。
- 原有展平适配器中，向量按 xyz、四元数按 xyzw、矩阵按行、位姿按平移再旋转、空间向量按上半部再下半部展平。三维向量和 3×3 矩阵用于常规代数。4×4 用于仿射变换，6×6 用于空间伴随矩阵。
- `QuatFromEuler(angles, UInt(0), UInt(1), UInt(2))` 按 XYZ 顺序应用旋转。角度按轴取值，单位为弧度。`QuatToEuler` 同样按轴输出。重复轴时按 Warp 约定使用剩余分量存放第三个角度，两种转换一般不可逆。
- `auto [position, rotation, scale] = TransformDecompose(matrix);` 分别返回平移、四元数和非负轴长度。负缩放或剪切不保证按原参数恢复。`TransformSetRotation` 和 `TransformSetTranslation` 返回新位姿，调用方显式接收结果。
- `identity` 使用正的录制期 `UInt` 字面量作为边长，最多 256。行列式和求逆支持 2、3、4 阶 f32 方阵。`div_approx` 和 `inverse_approx` 当前复用普通除法和普通求逆，未模拟 CUDA 快速近似指令的舍入。
- 按名创建的普通 BVH、Mesh 和 HashGrid 查询返回一个只在当前录制作用域内有效的句柄。用对应的 `*_next` 传入句柄和 `Local(UInt(0))`，在循环体中用 `Get()` 取得编号。句柄不能参与算术或跨图使用。
- `mesh_get` 由 `ApplyComponents` 返回表、面数和原始顶点数。协作查询的 `*_next` 只接收句柄，直接返回当前线程的编号。`tile_query_valid` 读取整组状态。5 个旧版 `*_tiled` 名称与新版查询共用实现。
- `print`、`printf`、`expect_near` 和 `breakpoint` 用 `Warp::ApplyComponents`，返回空列表。格式串用 `Warp::Text` 声明。
- `Warp::ApplyComponents("texture_sample", std::array{image, u, v, lod})` 按维度接收坐标，最后的 LOD 可省略。通道数和格式取自纹理句柄。
- `volume_lookup`、`volume_sample`、`volume_sample_grad` 和 `volume_store` 的通用名称当前绑定 f32。带梯度的采样依次返回标量值、dx、dy、dz。写入通过 `ApplyComponents` 返回空列表。
- `mesh_query_ray` 的返回顺序为 `result, sign, face, t, u, v, nx, ny, nz`。其中 `sign` 是带符号的投影行列式。网格点查询返回 `result, sign, face, u, v`。按名查询未命中时返回零值字段，使用位置和面编号前先检查 `result`。
- `ClosestPointEdgeEdge(p, q, a, b, epsilon)` 返回两条线段的最近点参数和距离。长度平方不超过阈值的线段按点处理。极近平行的边、共享边上的射线与原版 Warp 的浮点舍入可能不同。
- 按名调用的形状、类型和函数参数分别用 `Warp::Dimensions`、`Warp::DType` 和 `Warp::Function` 传入。编译期标量用 `Warp::Expression` 封装。`tile_arange` 不带参数，生成 0 到 63。`tile_sort` 用 `ApplyComponents` 返回排序后的键和数据，`tile_store` 用同一接口写入并返回空列表。`tile_axpy` 返回新值。这些 C++ 返回值约定需要在适配 Warp 脚本时映射回原地更新。
- `tile_fft` 和 `tile_ifft` 用 `ApplyComponents` 返回实部和虚部。`tile_stack_pop` 返回值和槽位。`tile_scatter_add`、`tile_scatter_masked` 由 `Apply` 返回更新后的 Tile。原地矩阵操作用 `ApplyComponents` 配合 `Local`，写入后返回空列表。

## 第一阶段的执行范围

| 领域 | 当前能力 |
| --- | --- |
| [基础数学](core/nodes/math.h)、[扩展标量](core/nodes/scalar.h)、[向量](core/nodes/vector.h) | f32 标量、u32 索引与位运算、三分量向量、点乘、叉乘、归一化 |
| [矩阵](core/nodes/matrix.h)、[四元数](core/nodes/quaternion.h)、[刚体变换](core/nodes/transform.h)、[空间向量](core/nodes/spatial.h) | 3×3 矩阵乘法与求逆、[小矩阵 SVD、QR 与对称特征分解](core/nodes/decompose.h)、旋转、位姿复合、仿射变换分解、空间伴随矩阵、运动与力的坐标变换 |
| [分段数组](core/nodes/fabric.h) | 一维分段、二维变长行、间接索引、设备端分段表、共享存储与原子更新 |
| [线程私有数组](core/nodes/array.h) | 1 至 4 维、12 种标量格式的数组，动态下标、共享底层存储的视图和按位转换 |
| [控制流](core/ir/kernel.h) | `If`、`ForEach`、`ForRange`、`While`、可变局部值和有序数组读写 |
| [随机采样](core/nodes/random.h) | `RandInit`、`RandU`、`RandI`、`RandF`、`RandN`、泊松分布、[噪声与旋度场](core/nodes/noise.h)、累积分布、三角形、圆环、圆盘、正方形、半球、球及立方体采样 |
| [定长向量和矩阵](core/nodes/linear.h) | 矩形矩阵乘法、向量范数、分量运算、小方阵求逆、[多输入梯度和带种子的反向求导](core/nodes/gradient.h) |
| [组内协作](core/nodes/tile.h) | 每组 64 个线程，支持[可变形状视图、映射和按轴规约](core/nodes/tile-view.h)，含[索引写入与散射](core/nodes/tile-write.h)、[栈](core/nodes/tile-stack.h)、规约、前缀扫描、键值排序、[64 点 FFT](core/nodes/tile-fft.h) 和 [8×8 矩阵分解与求解](core/nodes/tile-factor.h) |
| [原子操作](core/nodes/atomic.h) | FP16 加减，BF16 加减和极值。f32、i32、u32 加减、最小最大、交换、比较交换。两种整数还支持按位与或异或。返回更新前的值，越界返回零且不写入 |
| [纹理](core/nodes/texture.h) | 1D 至 3D、8 种存储格式、四种边界模式、最近点和线性过滤、[mip 链生成](core/texture.h)、坐标与 LOD 梯度 |
| [体数据](core/nodes/volume.h) | 稠密标量、整数和三分量向量，含查找、采样、标量梯度、仿射变换和写入 |
| [空间查询](core/nodes/query.h) | 索引网格与原始顶点、组内协作查询、主机与设备建树、分组和主机更新 BVH，候选迭代、胶囊扫掠、射线最近命中与计数、三角形相交、伪法线与绕数、最近点与最远点、球体接触 |
| [粒子邻居](core/nodes/hash-grid.h) | f32 三维点，主机构建和重建 HashGrid，设备候选迭代、距离与分组筛选、排序编号映射 |
| [多次启动](core/task-graph.h) | 有序任务图、跨 kernel 绑定、统一参数校验、图内设备缓冲区复用和多轮迭代 |
| [设备诊断](core/nodes/diagnostic.h) | 多精度标量、向量、矩阵与四元数输出、格式化、近似相等检查、CPU 断点 |
| [Warp 名称映射](core/nodes/warp.h) | Warp 1.20.1 的 304 个内建名称已逐名核对。303 个有部分重载的数值或行为样例，已移除的 `select` 单独核对报错 |

完整目标还包括通用类型与视图、通用矩阵分解、更多 Tile 形状和类型、设备端 HashGrid 构建、稀疏体数据、完整自动微分、异步流与设备原生图捕获、框架互操作和上层库。逐项进度见[验收矩阵](warp-coverage.md)。名称数量不能用作功能完成率。

## 后端

| 目录 | 生成与执行 | 构建条件 |
| --- | --- | --- |
| [cpu](backend/cpu) | 解释执行，支持时按区间分线程 | 默认开启 |
| [cpu-jit](backend/cpu-jit) | [asm](../asm/README.md) 编译为本机循环，按线程划分区间，部分数学函数调用宿主数学库 | 启用 asm 且允许执行动态代码时可用。不可用时不会出现在设备列表中 |
| [cpu-jit-llvm](backend/cpu-jit-llvm) | 运行时调用外部 `clang++ -O3` 编译并载入本机共享库，复用编译缓存 | macOS、Linux。需要可执行的 Clang 和 C++20 工具链，可用 `PARALLIX_CLANGXX` 设置编译器绝对路径 |
| [metal](backend/metal) | MSL 和 Metal 运行时编译 | macOS 和 iOS 自动启用执行 |
| [webgpu](backend/webgpu) | WGSL 和原生 Dawn 执行 | `--dawn_root=路径`。源码构建另传 `--dawn_build=路径` 以使用 dawn_combined 和全量适配器枚举。仅 WebGPU 接口的包只能请求首选适配器 |
| [vulkan](backend/vulkan) | 直接生成 SPIR-V 1.3，Vulkan 1.1 执行 | 生成器默认启用。执行需 `--parallix_vulkan=y` 和 Vulkan SDK，可指定 `--vulkan_headers` 与 `--vulkan_libdir` |
| [cuda](backend/cuda) | CUDA C++，NVRTC 编译 PTX，Driver API 执行 | 编译 PTX 和执行需 `--parallix_cuda=工具包根目录`，本机仅检查了 SDK 编译接口 |
| [opencl](backend/opencl) | OpenCL C 1.2、按平台枚举、单次提交共用有序队列和设备缓冲区 | `--parallix_opencl=y`。macOS 使用系统 OpenCL 框架，其他平台需 OpenCL 头文件和库 |
| [hip](backend/hip) | AMD HIP，按设备架构用 [HIPRTC](https://rocm.docs.amd.com/projects/HIP/en/docs-6.1.0/how-to/hip_rtc.html) 编译代码对象并在同一条流提交整批任务 | `--parallix_hip=/opt/rocm`，需 amdhip64 和 hiprtc |
| [level-zero](backend/level-zero) | 枚举 Intel GPU，ocloc 编译 OpenCL C 为 [Kernel 模型 SPIR-V](https://oneapi-src.github.io/level-zero-spec/level-zero/1.19.12/core/SPIRV.html)，复用原生设备分配与有序异步队列，以 fence 跟踪命令列表，显式读写时拷贝数据 | `--parallix_level_zero=y`，需 Level Zero 和 ocloc 开发头文件及 ze_loader、ocloc 库。与 Vulkan 的 Shader 模型 SPIR-V 分开生成 |
| [core-ml](backend/core-ml) | Apple Neural Engine 首选计划，按模型预检 | `--parallix_apple_ml=y`，需包含 MLComputePlan 的 SDK，执行要求 macOS 14.4 或 iOS 17.4 起 |
| [mps-graph](backend/mps-graph) | MPSGraph 绑定 Metal 队列 | 同上开关。macOS 11 或 iOS 14 起 |
| [bnns](backend/bnns) | Apple Accelerate CPU 批量推理 | 同上开关。macOS 11 或 iOS 14 起 |
| [openvino](backend/openvino) | 直接选择已安装的硬件插件，检查编译模型报告的执行设备 | `--parallix_openvino=运行时根目录`，需 `include/openvino`、可链接的 `openvino` 库和相应设备插件 |
| [directx-12](backend/directx-12) | DXGI 枚举硬件，HLSL 经 D3DCompile 编译为 `cs_5_1`，计算队列提交和同步回读 | Windows 或 MinGW 自动启用，链接 d3d12、dxgi 和 d3dcompiler。Windows 实机待验证 |

macOS 的 Vulkan 后端优先直连 MoltenVK，调用仍为 `Computer computer(Backend::VULKAN);`。设置 `VULKAN_SDK` 可自动使用其中的 `include` 和 `lib`。也可分别指定含 `vulkan/vulkan_raii.hpp` 和 `libMoltenVK.dylib` 的目录。显式指定仅含 Vulkan Loader 的库目录时使用该加载器和系统配置的驱动。直连模式会在设备名后显示 `(MoltenVK)`。

```sh
PARALLIX_TEST_VULKAN=1 python3 benchmark/run-clean.py --parallix_only=y \
    --parallix_vulkan=y --vulkan_headers="$VULKAN_SDK/include" \
    --vulkan_libdir="$VULKAN_SDK/lib" -- sh -ec '
        xmake build parallix_test
        xmake run parallix_test
    '
```

每个 Vulkan 执行器按需分配并复用最多 64 MiB 的映射缓冲区，超出空间的绑定单独分配。各段按设备存储偏移对齐，一批任务共用一个描述符池。复用的是分配空间，每次提交仍独立绑定数据。

DirectX 12 当前使用单维调度，每组 64 个线程，最多 65,535 组。每次最多绑定 31 个 float 数组和原子数组，另有一个参数表。超出限制会报错。

只需 SPIR-V 时，包含 `<parallix/backend/vulkan/spirv.h>`，调用 `Vulkan::Generate(scale)` 即可取得 32 位字数组。生成器不要求本机有对应 GPU。`Backends()` 只列出可以发现设备的执行后端。

## 验证

已在 CPU、asm CPU JIT、Clang/LLVM JIT、Apple M4 的 Metal、OpenCL、WebGPU（Dawn）和 Vulkan（MoltenVK）、Vulkan 的 SwiftShader 软件设备上跑通样例。4097 个线程争用同一计数器的测试会检查每次原子加返回的旧值是否完整且互不重复。864 个 SPIR-V 模块通过 `spirv-val` 的 Vulkan 1.1 检查。864 份 HLSL 通过 glslang 的计算着色器编译检查。本轮 DirectX 12 批量调度代码尚未在 Windows 上编译。Clang 对 OpenCL 和 Level Zero 各检查 864 份 OpenCL C 1.2 源码，对 CUDA 和 HIP 各用占位声明检查 864 份生成代码的 C++ 语法。实际的 Windows D3DCompile、DirectX 12、CUDA、AMD HIP、Intel Level Zero、Intel NPU 和非 Apple 原生 Vulkan 驱动仍需另外验证。

在仓库根目录运行下列命令。测试在临时目录中构建，结束后清理。

```sh
python3 benchmark/run-clean.py --parallix_only=y
PARALLIX_TEST_METAL=1 python3 benchmark/run-clean.py --parallix_only=y
```

测试自动运行可用的 asm CPU JIT。设置 `PARALLIX_TEST_CPP_JIT_LLVM=1` 可启用 LLVM 执行测试。设置 `PARALLIX_TEST_CPU_JIT=1` 可要求必须能生成本机代码。按构建条件添加选项后，可设置 `PARALLIX_TEST_WEBGPU=1`、`PARALLIX_TEST_VULKAN=1`、`PARALLIX_TEST_CUDA=1`、`PARALLIX_TEST_DIRECTX_12=1`、`PARALLIX_TEST_OPENCL=1`、`PARALLIX_TEST_HIP=1`、`PARALLIX_TEST_LEVEL_ZERO=1`。指定后端没有设备时测试会失败。Windows 构建也会检查 DXBC 字节码。启用 CUDA 后可另设 `PARALLIX_TEST_PTX=80`，用 NVRTC 检查目标为 `compute_80` 的 PTX 入口。[最小入口用例](../../benchmark/parallix/simple.cc)只包含公开头文件和标准库。[计算用例](../../benchmark/parallix/main.cc)对照数值、作用域、设备序号和代码生成。

启用相应 SDK 后，可设置 `PARALLIX_TEST_HIPRTC=gfx942` 或 `PARALLIX_TEST_OCLOC=目标设备标识` 单独检查目标代码。执行器测试仍需对应硬件。

```sh
PARALLIX_TEST_OPENCL=1 PARALLIX_TEST_CORE_ML=1 PARALLIX_TEST_MPS_GRAPH=1 \
PARALLIX_TEST_BNNS=1 PARALLIX_BITS=1 \
python3 benchmark/run-clean.py --parallix_only=y --parallix_opencl=y \
    --parallix_apple_ml=y -- sh -ec 'xmake build parallix_test && xmake run parallix_test' > apple.log

PARALLIX_TEST_OPENVINO=NPU PARALLIX_BITS=1 \
python3 benchmark/run-clean.py --parallix_only=y --parallix_openvino="$OPENVINO_ROOT/runtime" \
    -- sh -ec 'xmake build parallix_test && xmake run parallix_test' > intel.log

python3 -I benchmark/parallix/audit.py --tensors-only --require-npu apple.log intel.log
```

`PARALLIX_TEST_OPENVINO=1` 会遍历可见硬件插件，`=NPU` 只测实际 NPU。验收脚本用 [Warp CPU 内核](../../benchmark/parallix/dense-reference.py)的[参考输出](../../benchmark/parallix/dense-reference.txt)和独立整数计算，逐位复核每个张量后端的 24,576 个结果，涵盖 32 个样本、256 个输出和三次参数绑定。加 `--require-npu` 时，即便 CPU 插件通过也仍需 NPU 日志。这些输入和中间整数可以精确表示，任意浮点模型仍需单独测试。

安装 SPIRV-Tools 后可用以下命令检查 Vulkan 模块。

```sh
python3 benchmark/run-clean.py --parallix_only=y -- sh -ec '
    xmake build parallix_test
    xmake run parallix_test
    for file in "$NXR_TEST_RUN_DIR"/*.spv; do
        spirv-val --target-env vulkan1.1 "$file"
    done
'
```

[原版 Warp 对照脚本](../../benchmark/parallix/reference.py)在隔离环境使用 `warp-lang==1.20.1` 和 NumPy 生成[参考值](../../benchmark/parallix/reference.txt)。平时运行 C++ 测试直接读取参考值，无需安装 Warp。需要重新生成时运行 `python3 benchmark/parallix/reference.py`，随后检查参考文件差异。当前对照涵盖部分随机序列、网格射线命中、刚体位姿与空间向量、两次逐元素启动的前向与反向数值，以及两轮任务图更新的速度、位置与原子计数。

[几何对照脚本](../../benchmark/parallix/geometry-reference.py)用 Warp 1.20.1 CPU 生成[参考值](../../benchmark/parallix/geometry-reference.txt)。[查询测试](../../benchmark/parallix/geometry.cc)包含 12 组查询、104 对三角形的双向相交测试和 12 个带符号最近点样本。BVH 按原始编号核对候选集合，另外检查组内的最近命中、遮挡与交点总数。测试也对设备建树后直接查询的结果做对照。

[HashGrid 对照脚本](../../benchmark/parallix/grid-reference.py)使用相同环境生成[分组和未分组参考值](../../benchmark/parallix/grid-reference.txt)。[邻居测试](../../benchmark/parallix/grid.cc)还会移动粒子、改变格子大小和清空网格，逐点对照暴力搜索结果。

[协作查询对照](../../benchmark/parallix/tiled-queries-reference.py)与[设备测试](../../benchmark/parallix/tiled-queries.cc)按原始编号统计 133 个图元的命中次数，检查满组、仅 3 个线程的尾组、空查询和结束后再次推进。另核对共享顶点、孤立顶点、无三角形的点集和速度。

[体数据对照](../../benchmark/parallix/volume-reference.py)用 Warp 1.20.1 CPU 生成[采样参考值](../../benchmark/parallix/volume-reference.txt)与[写入参考值](../../benchmark/parallix/volume-store-reference.txt)。[测试](../../benchmark/parallix/volume.cc)覆盖 32 组采样、坐标变换、梯度和写入后回查。另在同一任务图中写入后立即插值，核对相邻线程的更新和未写区域。单个稠密 8×8×8 数据块与 Warp 对照，稀疏拓扑未覆盖。26 条体数据重载都有前向样例，15 条标注可微的重载都有独立反传样例。详见[体数据采样和纹理反传专项](warp-coverage.md#合并体数据采样和纹理反传)。

[数组和几何对照脚本](../../benchmark/parallix/view-reference.py)生成[参考值](../../benchmark/parallix/view-reference.txt)，覆盖非连续矩阵乘法、257 条射线、12 个网格接触样本、8 个闭合网格内外及距离样本、二分查找、累积分布抽样和 32 组连续几何采样。运行测试只需参考文件。

[向量矩阵对照脚本](../../benchmark/parallix/linear-reference.py)用相同的 Warp 版本生成 [99 组前向和 Tape 样本](../../benchmark/parallix/linear-reference.txt)。[执行测试](../../benchmark/parallix/linear.cc)核对向量长度 2、3、4、5、6，矩阵形状 1×3、2×3、3×2、2×2、3×3、4×4。包含零向量、并列极值、奇异矩阵、条件选择与非对称梯度种子。对原版 Warp CPU 和 Parallix 设备间的比较都要求原始位相同，包括求逆和梯度。

[代数对照脚本](../../benchmark/parallix/algebra-reference.py)使用相同的 Warp 环境生成[166 组数值](../../benchmark/parallix/algebra-reference.txt)，覆盖矩阵、向量、旋转、空间运算、刚体变换和线段最近点。[测试](../../benchmark/parallix/algebra.cc)逐分量检查动态传入的数据。覆盖全部 12 种欧拉角顺序，含 46 组误差函数及其反函数的前向值和 Warp Tape 梯度。[索引网格对照](../../benchmark/parallix/mesh-reference.py)验证共享顶点、速度插值、更新和缺省速度。用 `PARALLIX_COVERAGE=1` 运行 `parallix_test` 可输出剩余名称和分组统计。将输出保存为日志后，可用 `python3 benchmark/parallix/audit.py --gaps /tmp/parallix-coverage.log` 核对缺失名称和分组数量。

[Tile 对照脚本](../../benchmark/parallix/tile-reference.py)使用 Warp 1.20.1 CPU 生成[参考数据](../../benchmark/parallix/tile-reference.txt)。[测试](../../benchmark/parallix/tiles.cc)按三组不同的输入逐元素检查 22 列输出。额外覆盖空数组、非整组、跨组隔离、反向视图、相同极值、NaN 载荷和原子计数。

参阅[计算图设计草案](design.md)、[可行性评审](feasibility.md)、[Warp 能力矩阵](warp-coverage.md)和[API 索引](warp-api.csv)。

[索引与散射测试](../../benchmark/parallix/tile-write.cc)对照 [Warp 写入参考程序](../../benchmark/parallix/tile-write-reference.py)。有竞争的浮点原子加先将 133 个旧值排序，再检查是否恰好得到 0 至 132。[栈测试](../../benchmark/parallix/tile-stack.cc)检查多栈隔离、容量饱和、弹出槽位和仅剩 5 个有效线程的尾组。

[FFT 对照程序](../../benchmark/parallix/tile-fft-reference.py)、[矩阵对照程序](../../benchmark/parallix/tile-factor-reference.py)和[随机数对照程序](../../benchmark/parallix/random-extra-reference.py)分别生成变换、线性求解、随机序列和噪声的 Warp CPU 参考值。对照范围和容差见[验收矩阵](warp-coverage.md)。

### 在另一台机器检查 CPU

在仓库根目录执行第一条命令即可检查本机 CPU，只需要现有 C++20 构建环境、xmake 和 Python 标准库。另两条命令需要在同一 Python 环境安装 `warp-lang==1.20.1` 和 NumPy。

```sh
python3 -I benchmark/parallix/smoke.py --cpu-only
python3 -I benchmark/parallix/smoke.py --cpu-only --replay
python3 -I benchmark/parallix/smoke.py --replay
```

第一条逐项比较[固定 CPU 结果](../../benchmark/parallix/cpu-reference.txt)的 963 个标签、937,619 个原始字，再核对其中 912,710 个有原版 Warp 参考的字。其中包括 1,536 个复数变换结果字、1,596 个分块查询命中次数、1,952 个小矩阵分解结果字、1,318 个体数据结果字、15 个跨内核 Tape 前向和梯度字、57 个矩阵转四元数、刚体变换和分解结果，79 个误差函数及其反函数的直接对照字和 194 个角度与双曲函数的直接对照字，还包含 16 组随机流和球面采样的 112 个字、4 条固定射线和 257 条跨步视图射线的 1,044 个字。比较保留零的符号和 NaN 载荷。发生偏差会报告首个不同的标签、位置和位模式。该基线来自本轮 Apple M4 上两次独立运行，仍需验证其他系统。

第二条追加 16 批压力测试。第三条还会验证本次构建可发现的设备。两条都用[固定种子和参考数据校验值](../../benchmark/parallix/stress-reference.csv)重新生成输入和预期结果。每批先检查 CPU 与 Warp 的结果位，再校验整份二进制参考数据的长度和 SHA-256。校验值包含头部与输入，可区分本机 Warp 数据变化和 Parallix 的执行偏差。各批累计 2,072,466,184 字节，常规模式只保留当前批的临时文件。POSIX 上加 `--memory` 可通过管道传递参考数据，在内存中重放。该模式仍生成并检查各后端代码，跳过批量写出供离线验证的着色器和 C++ 源文件。

运行日志保存在开头 `Evidence in` 指定的目录里。使用 `--logs 目录` 可以选择保存位置。要比较两台机器的常规日志，可执行 `python3 -I benchmark/parallix/audit.py --warp-only --details mac/smoke.log linux/smoke.log`。测试不会更新基线。如需扩充基线，`audit.py --export-cpu 新文件 日志一 日志二` 要求两份完整日志、对应 Warp 样例与所有参与设备的原始字相符，且只写新文件。

### 逐位比较后端

`parallix_test` 默认把本次选中的每张卡与 CPU 的确定性样本逐项比较。对 float 使用 `std::bit_cast<std::uint32_t>`，保留零的符号和 NaN 的载荷。不同的结果位、标签顺序或样本总数都会导致失败。原子抢占顺序不固定，原子票号按完整性和唯一性验收。这个检查只在测试程序中运行，应用中的 `Computer::Run` 不会为了对照而把内核再交给 CPU 计算。

设置 `PARALLIX_BITS=1` 可以导出原始结果。下面的命令记录一台 Mac 的 CPU、可用的 asm JIT、LLVM JIT 和 Metal 测试。要增加其他后端，请按上节配置构建选项并打开对应的测试开关。每次执行单独保留一份日志。请将编译诊断留在标准错误流中，避免打断逐位结果行。

```sh
PARALLIX_BITS=1 PARALLIX_TEST_CPP_JIT_LLVM=1 PARALLIX_TEST_METAL=1 \
    python3 benchmark/run-clean.py --parallix_only=y -- sh -ec '
        xmake build parallix_test
        xmake run parallix_test
    ' > /tmp/parallix-mac.log
python3 benchmark/parallix/audit.py --details /tmp/parallix-mac.log
```

[全后端验收脚本](../../benchmark/parallix/audit.py)可同时接收多台机器的日志，例如 `python3 benchmark/parallix/audit.py --details mac.log linux.log windows.log`。用第一份日志的 CPU 作为共同基准，其他机器的 CPU 也参与对比。**只提供上面的 Mac 日志会返回失败**。缺少任一后端、日志不完整或任意一位不同时均不能通过。所有机器应使用同一版本的代码和参考文件。通用核与专用张量后端独立计数，指定 `--require-npu` 可要求 OpenVINO 报告 NPU 实测。

用 [`--sample-log`](warp-coverage.md#按运行时签名验收) 把常规测试中的原始结果关联到具体注册。只统计常规日志时，有 2,175 条前向样例、1,175 条梯度样例，去重后 974 条注册至少缺一项。按设备配对加入原子反传、射线和主机标量日志后，还缺 885 条。其中主机标量只验证了 CPU 系列。

再加入[多精度刚体](warp-coverage.md#合并多精度刚体结果)、[视图原子反传和分块计算](warp-coverage.md#合并视图原子反传和分块计算结果)和[标量查找](warp-coverage.md#合并标量查找和数组结果)，236 个名称下有 2,389 条注册具备前向样例，1,450 条具备梯度样例。按这八组日志，2,924 条现行注册中还有 635 条缺少前向或适用的梯度样例。

[四元数转换和插值](warp-coverage.md#四元数转换和插值)增加了 17 条注册的前向和梯度样例。`QuatSlerp(a, b, t)` 按 Warp 的相对旋转轴角公式插值，接近重合时也走同一条计算路径。`auto [axis, angle] = QuatToAxisAngle(q)` 和 `QuatToAxisAngle(q, axis, angle)` 共用同一组节点。FP16、FP32 可在通用设备上执行，FP64 三角函数需要主机的 `MathMode::WARP_CPU`。

[欧拉角、扭转与仿射分解](warp-coverage.md#欧拉角扭转与仿射分解)新增 7 条注册的前向和梯度样例。在计算图里可用 `QuatFromEuler(angles, UInt(0), UInt(1), UInt(2))`、`QuatTwist(axis, q)` 和 `auto [p, r, s] = TransformDecompose(m)`。在 Apple M4 上需要与 Warp CPU 的欧拉角、滚转俯仰偏航角逐位对照时，请选用 `MathMode::WARP_CPU`。默认可移植模式在这些角度计算上仍有差异。

汇总[所有专项](warp-coverage.md#按注册去重后的缺口)后，301 个名称下的 2,884 条注册有前向样例，1,762 条有梯度样例。2,924 条现行注册中已有 2,818 条具备前向和适用的梯度样例，**还缺 106 条**，涉及 14 个名称。其中 21 条只缺前向，66 条只缺梯度，19 条两者都缺。其中 100 条原子操作和 [2 条复数矩阵乘法](warp-coverage.md#合并矩形矩阵乘法和反传结果)已验证拒绝路径，仍在数值缺口清单中。去掉原版显式选择和主机专用的样例后，缺口为 436 条。详见[统计口径](warp-coverage.md#当前可核验的进度)。用 `--missing-samples` 导出逐条清单。

每台通用设备检查 937,619 个结果，含指数范围、次正规数、正负零、无穷值、NaN、乘加舍入、象限和梯度，以及部分采样、网格、BVH、Tile、代数、全连接层和多维视图操作。此数量统计的是结果字，不能换算为 Warp 覆盖率。通过样本检查也不能推断任意输入均逐位相同。

构图时先保留解析求导规则，完成求导后再展开跨后端共用的数学表达式。FP64 四则运算优先传播信号 NaN，再按参数顺序选择载荷并设置静默位。单精度四则运算遇到 NaN 输入时按从左到右的顺序保留第一个载荷并设置静默位。此规则适用于原始算术节点，不保证每个原生数学函数的中间值都保留载荷。立方根用整数逐位求解。平方根针对次正规数缩放，WebGPU 使用整数余数舍入。正弦和余弦在绝对值不超过 8,192 弧度时共用单精度区间归约。大角度、其他原生数学函数、不同设备的次正规数处理和并行运算顺序仍可能引入差异。这些额外计算有执行成本，下面的弹簧基准不代表数学密集型内核的吞吐量。

### 对照 Warp 运行压力测试

常规逐位日志有两条验收标准。每台设备都要与 Parallix CPU 对齐 937,619 个结果字。其中 **912,710 个结果字**还直接核对 Warp 1.20.1 CPU 的原始输出，包括 FP16、BF16、FP32、FP64 标量，FP16、FP32 与 FP64 向量、矩阵及梯度，空间运算，体数据、BVH 和网格查询，随机流和噪声，八种整数与浮点转换、整数向量、整数输入梯度、标量原子操作、标量极值、向量和矩阵、四元数和刚体变换、纹理、定长数组、Tile 视图、复数变换、全连接层与打包后的诊断输出。执行 `python3 -I benchmark/parallix/audit.py --warp-only /tmp/parallix-mac.log` 可单独验收日志中实际出现的通用设备。完整验收仍要求所有目标设备的日志。

#### 单独检查双精度

```sh
python3 -I benchmark/parallix/float64-stress.py --all
```

[Warp CPU 参考程序](../../benchmark/parallix/float64-stress.py)使用种子 `3781286492` 生成 100 万组输入。可用 `--seed` 指定其他 32 位种子，或用 `--lanes` 选择 8 到 1,000,000 组。不加 `--all` 只验证 CPU。可以在 `--` 之后传入与常规测试相同的后端构建选项。

- 每组先比较 13 个独立结果，包含全位域随机输入、正负零、相邻值、抵消、极端指数、次正规数、NaN、FP32 双向转换和有符号与无符号 64 位整数转 FP64。第 13 列用 Warp 的 2×2 矩阵乘法核对两次融合乘加，覆盖消去、乘积溢出后抵消以及多个 NaN 载荷的选择。
- 再执行一条 24 步随机程序。每一步都将前一步结果的低字混入下一个操作数的尾数。默认的百万条程序互不重复，覆盖 16 种指令的全部 4,096 种连续三步组合和 65,536 种连续四步组合。
- [执行程序](../../benchmark/parallix/float64-stress.cc)在设备上完成整条链，每批结束后比较每一步的两个原始字。每个后端共核对 74,000,000 个字，独立于常规 16 批压力测试。另用上文的导数示例和嵌套分支内的 536 次融合乘加检查跨批次执行与私有存储，分别对照解析导数和 `std::fma`，不计入 Warp 结果字。

#### 单独检查矩阵、向量与网格

以下命令使用 `warp-lang==1.20.1`。默认先检查 CPU，追加 `--all` 会在 CPU 成功后逐一检查当前构建可发现的通用设备。后端构建选项放在 `--` 后面，与下面的梯度脚本相同。

```sh
python3 -I benchmark/parallix/shaped-stress.py --all
python3 -I benchmark/parallix/mesh-stress.py --all
```

[矩阵、向量和空间运算](../../benchmark/parallix/shaped-stress.py)默认用种子 `1257407927`。596 个类型和形状明确的程序各检查 4,097 行，合计 2,441,812 个样本。每条执行路径逐位比较 23,373,385 个前向结果字和 37,917,735 个输入梯度字，保留零向量、相等极值、特殊浮点值与奇异矩阵。可用 `--lanes` 调整为 8 到 16,384 行。这里统计的是输入样本数，同一程序会在多组输入上运行。

[百万次最近点查询](../../benchmark/parallix/mesh-stress.py)默认用种子 `736152791`，将点分布在 64 个三角形的顶点、边、内部和周围空间，加入零距离限制及随机搜索半径。测试先由 Warp CPU 求解，再由 Parallix 分别在主机建树和设备建树后查询。每次比对命中面、两个重心坐标、三个位置分量和重建距离。设备路径直接把建好的树绑定给查询核。默认输入有 798,747 次命中、201,253 次未命中，每条执行路径共比较 14,000,000 个结果字。

两组测试都可以指定 `--seed`。失败报告会给出程序、线程或样本、分量和两侧位模式。以上数量独立于常规基线和 16 批压力测试。

#### 单独检查分段数组

```sh
python3 -I benchmark/parallix/fabric-stress.py --all
```

[参考程序](../../benchmark/parallix/fabric-stress.py)默认使用种子 `263921775`。可传 `--seed` 与 `--lanes`，总数取 8 到 1,000,000 中的 4 的倍数。四种布局是直接分段、索引分段、直接变长行、索引变长行。默认每种 25 万条独立程序，所有程序的 24 步操作序列互不重复。每种布局各覆盖全部 729 种连续三步组合与 6,561 种连续四步组合。

[执行程序](../../benchmark/parallix/fabric-stress.cc)让上一次返回的旧值影响下一步的地址和操作数。每步核对旧值和写后读数，最后逐字核对整块存储，包括空隙。每条执行路径共比较 52,000,000 个字。这项压力测试使用 u32，固定样例另外包含 i32 和 f32。单个线程拥有独立的写入范围，重复地址的并发累加另用固定样例验证。

#### 单独检查数组查找与半精度原子操作

在仓库根目录使用安装了 Warp 1.20.1 和 NumPy 的 Python 3.12。[测试入口](../../benchmark/parallix/array-check.py)默认跑 CPU，`--mode all` 会加入可用的通用后端。`--require Metal` 等参数要求相应设备确实参与核验。每次生成请用空目录。读已有日志无需安装 Warp。

```sh
python3 -I benchmark/parallix/array-check.py --output /tmp/parallix-arrays --stress --generic
python3 -I benchmark/parallix/array-check.py --check /tmp/parallix-arrays --stress --generic --require CPU
```

固定批逐字核对 12 种数组的全表查找、区间查找和线程私有数组查找。`--generic` 另用独立种子调用 Warp 的[两条泛型注册](warp-coverage.md#合并泛型数组查找结果)。复核旧日志时省略这个选项。半精度原子操作另核对旧值、写回值和写入表达式的梯度。`--stress` 把查找表从 73 个元素扩大到 65,539 个，并用第二组随机配对和梯度权重复测原子操作。生成器核对原版 CPU 参考文件的摘要，若环境产生了不同的参考结果会报错。[验收说明](warp-coverage.md#合并标量查找和数组结果)列出输入分布、日志范围和限制。

#### 单独检查原子重载的分派

用装有 Warp 1.20.1 和 NumPy 的 Python 3.12 从仓库根目录运行，输出使用新目录。默认执行 CPU，加 `--mode all` 可遍历本次构建的全部通用设备。`--stress` 用另一组随机输入和梯度权重再跑一轮。第二条命令可离线复核已有日志。

```sh
python3 -I benchmark/parallix/atomic-dispatch.py --output /tmp/parallix-dispatch --stress
python3 -I benchmark/parallix/atomic-dispatch.py --check /tmp/parallix-dispatch --stress --require CPU
```

[测试入口](../../benchmark/parallix/atomic-dispatch.py)用独立进程分别执行 Warp 默认分派和显式重载，分别核对编译器实际选中的注册编号。确认两条路径的输入输出逐字节相同后，再让 Parallix 逐字复算。固定批的 `dispatch.log` 可以[单独加入统计](warp-coverage.md#单独计入显式选择的原子重载)。其中每条显式重载都会标记来源。

#### 单独检查随机采样和噪声梯度

用装有 Warp 1.20.1 和 NumPy 的 Python 3.12 从仓库根目录运行，输出使用新目录。默认检查 CPU。加 `--mode all` 可遍历本次构建的通用设备。第二条命令离线检查每个结果字，无需安装 Warp。

```sh
python3 -I benchmark/parallix/field.py --output /tmp/parallix-field --stress
python3 -I benchmark/parallix/field.py --check /tmp/parallix-field --stress --require CPU
```

[测试入口](../../benchmark/parallix/field.py)先检查 67 组向量参数，`--stress` 另跑 8,193 组展开为标量的参数。每组检查随机流、每次抽样后的状态、噪声、旋度场和各自的反向传播。对含三角函数的采样，`MathMode::WARP_CPU` 只在 CPU 及两种 CPU JIT 上执行。默认 `PORTABLE` 在八条实测路径上与 Parallix CPU 一致，但每条路径都有 1,142 个字和 Warp CPU 不同。复核分别报告两种模式，详情见[逐项结果](warp-coverage.md#合并随机采样和噪声梯度结果)。

#### 单独检查多精度诊断和线程坐标

使用装有 Warp 1.20.1 和 NumPy 的 Python 3.12，从仓库根目录执行。默认只跑 CPU，加 `--mode all` 会遍历通用设备。输出目录必须为空。第二条命令可离线核对，不需要 Warp 或 xmake。

```sh
python3 -I benchmark/parallix/utility.py --output /tmp/parallix-utility --stress --rejections
python3 -I benchmark/parallix/utility.py --check /tmp/parallix-utility --stress --rejections --require CPU
```

[复查工具](../../benchmark/parallix/utility.py)按设备报告两批 `expect_near` 诊断的差异字节数、六种启动形状的线程坐标、聚合长度及两种模式的宽度，还核对非二次幂宽度下的线程块编号和组内下标。`--stress` 增加 65 行输入并使用直接 C++ 接口。`--rejections` 执行 Warp 原生编译诊断和 Parallix 构图拒绝测试，仅用于错误记录。[合并注册统计](warp-coverage.md#合并诊断与线程坐标结果)需保留 `near.log`、`launch.log` 及可选的 `rejections` 目录。

#### 单独检查泛型代数与梯度

[对照程序](../../benchmark/parallix/aggregate.py)检查向量、矩阵、四元数、变换和空间代数的 104 个程序。用装有 Warp 1.20.1 和 NumPy 的 Python 3.12 从仓库根目录运行。第一条命令需要空的输出目录。默认只跑 CPU，`--mode all` 遍历已启用的通用设备，`--stress` 增加另一批 4,097 行输入。

```sh
python3 -I benchmark/parallix/aggregate.py --output /tmp/parallix-aggregate --mode all --stress
python3 -I benchmark/parallix/aggregate.py --check /tmp/parallix-aggregate --stress --require CPU
```

第二条命令只依赖 Python 标准库。可以追加 `--require Metal --require Vulkan --require "WebGPU (Dawn)"` 等参数，缺少指定设备时检查失败。固定批保留每个返回分量和输入梯度的原始字。压力批在运行时逐字比较，离线只能复核各程序的设备、行数、种子、差异计数和总数。[合并注册统计](warp-coverage.md#合并泛型代数与梯度结果)只使用固定批。

#### 单独检查双精度数学

在安装 Warp 1.20.1 和 NumPy 的 Python 3.12 环境中，从仓库根目录运行[对照程序](../../benchmark/parallix/double-math.py)。默认检查 8,193 行，另可用不同种子跑 100 万行。每行对照 20 个双精度返回值和 40 个输入梯度。每个函数单独求导，非二元函数的第二个输入应得到正零。百万组是固定的 20 个函数，未随机生成表达式树。

```sh
python3 -I benchmark/parallix/double-math.py >/tmp/double-host.log
python3 -I benchmark/parallix/double-math.py --check /tmp/double-host.log --require CPU
python3 -I benchmark/parallix/double-math.py --million >/tmp/double-million.log
python3 -I benchmark/parallix/double-math.py --million --check /tmp/double-million.log --require CPU
```

校验命令只依赖 Python 标准库。若需强制三条路径同时出现，请再加 `--require "CPU JIT" --require cpp-jit-llvm`。固定批记录全部原始字，百万组记录每列不相等的数量，在执行时比较全部原始字。参考文件的摘要来自本机 Apple M4。其他系统上 Warp 结果若有变化，先单独复核原版差异。只有固定批可用于[合并注册统计](warp-coverage.md#合并双精度标量结果)。

#### 单独检查泛型标量与矩阵按位运算

从仓库根目录使用安装 Warp 1.20.1 和 NumPy 的 Python 3.12 运行。[通用测试](../../benchmark/parallix/generic.py)默认运行 CPU，`--mode all` 遍历可用通用设备。使用空输出目录。`--stress` 增加 4,097 行不同种子的输入。第二条命令只需 Python 标准库，支持多次指定 `--require`。第三、四条命令验证主机专用的 38 条泛型 f32 调用。

```sh
python3 -I benchmark/parallix/generic.py --output /tmp/parallix-generic --mode all --stress
python3 -I benchmark/parallix/generic.py --check /tmp/parallix-generic --stress --require CPU
python3 -I benchmark/parallix/scalar-adjoint.py --generic >/tmp/scalar-generic.log
python3 -I benchmark/parallix/scalar-adjoint.py --generic --lanes 1000000 --seed 2198741293 >/tmp/scalar-generic-million.log
python3 -I benchmark/parallix/scalar-compare.py --mode host --case million /tmp/scalar-generic-million.log
```

[注册清单](warp-coverage.md#合并泛型标量和矩阵按位运算结果)区分普通调用与显式选择。原版对某些类型会优先选择具体重载，测试通过 `wp.static` 单独选中被遮住的泛型注册。显式选中只能验证这次实例化的输入及梯度，不能证明将来移植 Python 时会自动匹配到同一重载。

#### 单独检查原子视图和分块计算

使用安装了 Warp 1.20.1 和 NumPy 的 Python 3.12，从仓库根目录运行。把结果写入新目录。默认运行 CPU，换成 `--mode all` 会遍历构建中可用的通用设备。`--stress` 增加一组独立的原子输入和每个 Tile 程序 513 个工作组的扩大测试。

```sh
python3 -I benchmark/parallix/tile-atomic.py --output /tmp/parallix-adjoints --stress
python3 -I benchmark/parallix/tile-atomic.py --check /tmp/parallix-adjoints --stress --require CPU
```

第二条命令无需 Warp 或构建工具。可重复传入 `--require` 指定设备，例如 `--require Metal` 和 `--require 'WebGPU (Dawn)'`。固定样例和第二批视图日志含原始结果。扩大版 Tile 在执行时逐字核对，离线检查只核对程序、设备、种子、组数和差异计数。

定位单个程序时可以使用固定输入。例如只重跑二维掩码写入。单项日志不能用作整套测试的验收依据。

```sh
python3 benchmark/run-clean.py --parallix_only=y -- bash -ec \
    'xmake build parallix_tile_adjoint && xmake run parallix_tile_adjoint all benchmark/parallix/tile-adjoint-reference.txt scatter_masked2'
```

#### 单独检查多精度刚体运算

[测试程序](../../benchmark/parallix/rigid-precision.py)用 Warp 1.20.1 CPU 生成输入、前向结果及每个输入的梯度，再用指定设备执行相同表达式。默认只运行 CPU。`--mode all` 遍历本次构建可用的通用设备。使用装有 Warp 和 NumPy 的 Python 3.12 从仓库根目录运行。

```sh
python3 -I benchmark/parallix/rigid-precision.py --mode all >/tmp/rigid.log 2>/tmp/rigid.err
python3 -I benchmark/parallix/rigid-precision.py --check /tmp/rigid.log
python3 -I benchmark/parallix/rigid-precision.py --mode all --lanes 4097 --seed 3826497157 \
    >/tmp/rigid-large.log 2>/tmp/rigid-large.err
python3 -I benchmark/parallix/rigid-precision.py --lanes 4097 --seed 3826497157 --check /tmp/rigid-large.log
```

当前共 141 个程序，覆盖三种精度的 3×3 和 4×4 矩阵转四元数及 FP32 刚体矩阵转换与复合。默认的 37 组会保存原始结果，可离线逐字复核。使用其他行数或种子时，在执行时逐字比较，日志只保留每个程序的差异计数。`--check` 可追加 `--require Metal` 等设备要求，防止把漏跑的设备当成通过。另一批扩大测试使用 `--lanes 8193 --seed 1044309227`。

#### 单独检查单精度标量与梯度

[测试程序](../../benchmark/parallix/scalar-adjoint.py)先运行 Warp 1.20.1 CPU 的 kernel 和 Tape，再用同一批输入、权重和输出顺序运行 Parallix。每组有 38 个算子，每个比较 1 个前向值和 3 个输入梯度。没有参与运算的输入也要验证零梯度。脚本会检查任务图的数学模式，遇到结果差异会返回非零状态。使用安装了 Warp 和 NumPy 的 Python 3.12。

```sh
python3 -I benchmark/parallix/scalar-adjoint.py >/tmp/scalar-host.log 2>/tmp/scalar-host.err
python3 -I benchmark/parallix/scalar-adjoint.py --lanes 65536 --seed 3921467951
python3 -I benchmark/parallix/scalar-adjoint.py --lanes 1000000 --seed 2198741293
```

在本机 Apple M4 上，CPU、asm CPU JIT 和 LLVM JIT 以 `WARP_CPU` 模式通过固定样本、65,536 组和百万组逐位比较。百万组一批合计 456,000,000 个结果字。固定种子为 735219，首条命令保存所有 4,097 行原始结果，可用于[按签名审计](warp-coverage.md#合并单精度标量结果)。大批次仅记录各算子的分列差异数。参考数据的校验值来自本机，换系统后若原版输出改变，脚本会拒绝继续。

新增的 `--edges` 用 4,097 组输入覆盖 FP32 的全部符号与指数组合，含次正规数、无穷、静默与信号 NaN。三条 CPU 路径在 `WARP_CPU` 模式下均通过。以下命令可独立重算每个算子与每个梯度的差异数，输出路径需空闲。

```sh
python3 -I benchmark/parallix/scalar-adjoint.py --edges >/tmp/scalar-edge-host.log 2>/tmp/scalar-edge-host.err
python3 -I benchmark/parallix/scalar-adjoint-reference.py --edges /tmp/scalar-edges.bin
python3 -I benchmark/parallix/scalar-compare.py --case edges --mode host \
    --reference /tmp/scalar-edges.bin /tmp/scalar-edge-host.log
```

默认可移植数学使用同一份输入核对两个目标。每条路径和 Warp CPU 比一次，再与同一轮的默认 Parallix CPU 比一次。`--mode all` 会运行可用的通用设备，可在 `--` 后追加 xmake 后端选项。`--mode cpu` 仅跑默认 CPU。

```sh
python3 -I benchmark/parallix/scalar-adjoint.py --mode all >/tmp/scalar-all.log 2>/tmp/scalar-all.err
python3 -I benchmark/parallix/scalar-adjoint.py --mode all --lanes 1000000 --seed 2198741293 >/tmp/scalar-million.log 2>/tmp/scalar-million.err
python3 -I benchmark/parallix/scalar-adjoint.py --mode all --edges >/tmp/scalar-edge.log 2>/tmp/scalar-edge.err
```

**这三条命令目前都因与 Warp 有差异而返回非零。** [独立复核脚本](../../benchmark/parallix/scalar-compare.py)默认要求对齐 Warp。`--anchor cpu` 单独检查本轮跨设备一致性，仍打印与 Warp 的差异。可用 `--require Metal` 等参数指定必须出现的设备。

```sh
python3 -I benchmark/parallix/scalar-compare.py --anchor cpu /tmp/scalar-all.log
python3 -I benchmark/parallix/scalar-compare.py --anchor cpu --case million /tmp/scalar-million.log
python3 -I benchmark/parallix/scalar-compare.py --anchor cpu --case edges \
    --reference /tmp/scalar-edges.bin /tmp/scalar-edge.log
```

八条通用路径在普通固定样本和百万组中与默认 CPU 逐位一致。百万组里每条路径有 21 个算子的前向值和输入梯度与 Warp 完全相同，剩余 17 个算子合计 283,749 个字不同。边界样本的最后一条命令在 Apple M4 的 GPU 路径上仍会失败，涉及次正规数和非有限值等。明细见[单精度标量结果](warp-coverage.md#合并单精度标量结果)。

#### 单独检查反正切的舍入和梯度

`--polar` 用 1,024 个次正规商的精确中点及两侧相邻输入，加上 1,025 个覆盖四象限的同指数坐标对，检查全部 38 个算子的原始字。三条主机路径在 `WARP_CPU` 模式中全部通过。默认模式下八条路径的 `atan` 和 `atan2` 前向与梯度都和 Warp CPU 逐位相同，其他算子仍有差异，整组命令会返回非零。

```sh
python3 -I benchmark/parallix/scalar-adjoint-reference.py --polar /tmp/scalar-polar.bin
python3 -I benchmark/parallix/scalar-adjoint.py --mode all --polar >/tmp/scalar-polar.log 2>/tmp/scalar-polar.err
python3 -I benchmark/parallix/scalar-compare.py --case polar --reference /tmp/scalar-polar.bin \
    --csv /tmp/scalar-polar.csv /tmp/scalar-polar.log
```

另一个专项用 `Computer.MapHost` 穷举 `atan2(y, 2.0f)` 的 8,388,608 个正中点，包含最大次正规数与最小正规数之间的中点。它还用解析值检查 `y = ±1` 时的二阶导数，检查零种子和 NaN 载荷。每条设备记录的最后一列是前向差异数。生成参考时使用 Warp 1.20.1 和 Apple M4，文件名需空闲。其他系统可以复用此二进制文件。实机后端按[常规构建选项](#验证)启用。

```sh
python3 -I benchmark/parallix/polar-midpoints.py /tmp/polar-midpoints.bin
python3 benchmark/run-clean.py --parallix_only=y -- bash -ec \
    'xmake build parallix_scalar_adjoint && xmake run parallix_scalar_adjoint /tmp/polar-midpoints.bin midpoints'
```

#### 单独检查射线和网格梯度

```sh
python3 -I benchmark/parallix/ray-stress.py --case fixed > ray-fixed.log 2>ray-fixed.err
python3 -I benchmark/parallix/ray-stress.py --case edges > ray-edges.log 2>ray-edges.err
python3 -I benchmark/parallix/ray-stress.py > ray.log 2>ray.err
```

默认先对照 CPU。需要跨设备时加 `--all`，并在 `--` 后传入与常规测试相同的构建选项。三种输入均由 [Warp 1.20.1 CPU](../../benchmark/parallix/ray-reference.py) 重新生成，检查完整文件的 SHA-256。每条射线核对 39 个结果字，含命中、面号、朝向、法线、距离、重心坐标、速度和位置、原始网格属性，以及 11 个梯度分量。

- `fixed` 保存 4,097 条射线的逐字日志，用 `--ray-log` 关联到[验收矩阵](warp-coverage.md#合并射线和网格属性结果)。
- `edges` 在 65,536 条射线中集中测试共享边和相邻的两个可表示坐标，也穿插限距、反向和平行射线。
- 默认的 `million` 测试 100 万条射线。每条执行路径分别用主机树和设备树执行，比较 78,000,000 个字。单次最多处理 196,608 条，避免一次绑定超大结果数组。每批设备建树后直接执行查询和反传。

#### 跨机器复核专项日志

将六个脚本的标准输出和错误输出分别保存到文件。下面使用同一构建配置生成的常规 `smoke.log` 和六个专项日志。路径根据本机日志位置替换。

```sh
python3 -I benchmark/parallix/shaped-stress.py --all > shaped.log 2>&1
python3 -I benchmark/parallix/mesh-stress.py --all > mesh.log 2>&1
python3 -I benchmark/parallix/gradient-stress.py --all > gradient.log 2>&1
python3 -I benchmark/parallix/fabric-stress.py --all > fabric.log 2>&1
python3 -I benchmark/parallix/float64-stress.py --all > float64.log 2>&1
python3 -I benchmark/parallix/ray-stress.py --all > ray.log 2>ray.err
python3 -I benchmark/parallix/special-audit.py smoke.log shaped.log mesh.log gradient.log --fabric fabric.log --float64 float64.log --ray ray.log
```

[专项审计](../../benchmark/parallix/special-audit.py)使用固定种子和默认规模。它先校验常规测试的 CPU 基线，再检查六个 Warp 参考文件的长度和 SHA-256、每台设备的结果数及差异数。漏跑、重复或未列出的设备都会报错。常规测试若使用 `--selected`，而六个专项另外执行了 LLVM，可在最后一条命令追加 `--require cpp-jit-llvm,0`。这个选项只增加必测设备。MoltenVK 和 SwiftShader 都记录为 Vulkan，需要分别在各自配置下审计。

#### 单独检查百万组半精度随机梯度

在装有 `warp-lang==1.20.1` 和 NumPy 的 Python 环境里，从仓库根目录执行。第一条只跑 CPU。第二条先核对 CPU，再逐台检查本次构建可用的通用设备。

```sh
python3 -I benchmark/parallix/gradient-stress.py
python3 -I benchmark/parallix/gradient-stress.py --all
```

[测试脚本](../../benchmark/parallix/gradient-stress.py)默认使用种子 `738199357`。从 8 种指令的全部 16,777,216 条八步序列中无放回抽取 100 万条。每一步选择加、减、乘、除、最小、最大、绝对值或取负。输入中有相等值与正负零，乘除操作复用非零因子。原版 Warp 执行分支，通过 `wp.Tape.backward()` 得到三个输入梯度。[C++ 图](../../benchmark/parallix/gradient-stress.cc)用 `Select` 和 `Gradients` 计算相同结果。两种精度使用相同的指令序列。每台设备分别从 C++ 节点和显式 IR 构图，每种入口都在开启和关闭公共 IR 优化时逐位核对 200 万个前向值和 600 万个梯度，合计 3,200 万次比较。专项审计要求两种入口和两种优化设置的所有记录。此项独立于下面的十六批。该命令还会按每台设备 37 行、每行 4 个导数，核验 FP32 的 `asin`、`acos` 和 `atan2`。可用 `python3 -I benchmark/parallix/angle-reference.py --output /tmp/angles.txt` 重新生成这 148 个参考值。

可以传 `--lanes 4097 --seed 123` 快速试跑。完整输出列出三步、四步组合覆盖数、原版参考数据的字节数与 SHA-256，以及每台设备的差异数。失败时按种子、线程号、程序编码、列号和原始位定位。程序编码从最低三位开始，每三位代表一步，指令按上面的次序从零编号。列号 0 代表前向值，1 至 3 对应三个输入的梯度。额外构建选项放在 `--` 后面。

#### 一次跑完十六批压力测试

先在当前 Python 环境安装 `warp-lang==1.20.1` 和 NumPy。从仓库根目录运行以下命令。

```sh
python3 -I benchmark/parallix/smoke.py
```

[测试脚本](../../benchmark/parallix/smoke.py)调用 `benchmark/run-clean.py`，在一次临时构建中执行简单接口、常规冒烟和十六批差分。默认枚举本次构建能发现的通用设备，张量专用设备在常规测试中跑全连接层。开头的 `Evidence in` 给出独立日志目录。指定 `--logs 目录` 可保存到指定目录下的新子目录。用 `--selected` 限定为 CPU、可用的 asm JIT 和显式设置的 `PARALLIX_TEST_*` 后端。额外的 xmake 配置放在 `--` 之后，例如 `-- --parallix_vulkan=y`。

每批先逐位核对 Parallix CPU 与 Warp CPU。CPU 出错会停止当前批的设备重放并保留错误位置，脚本继续检查其他批次，最后返回失败状态。五种随机程序在 CPU 通过后，保存其每一步的结果作为其余设备的直接比较目标。每批的 `.log` 保存数值记录，另有诊断时写入同名 `.stderr`，可查看失败的线程号、列号和原始位。脚本要求每批的设备和卡号与常规冒烟相同，并核对分布、种子、线程数和结果数量。显式指定却不可用的设备会使测试失败。未编译或未发现的设备仍需单独验证。

| 负载 | 每种形状的线程数及种子 | 每个通用设备的比较次数 |
| --- | --- | ---: |
| 二进制分数网格 | 4,097 用种子 12001，16,385 用种子 29273 | 14,808,486 |
| 均匀随机 f32 | 257、4,097、16,385 用种子 12001，65,535 用种子 319017 | 62,376,102 |
| 对抗样本 | 4,097 用种子 190721，16,385 用种子 352943，65,536 用种子 17179869 | 62,191,014 |
| [八步弹簧与碰撞](../../benchmark/parallix/particle.cc) | 种子 190721，39 次调用共 215,215 个粒子 | 1,291,290 |
| [四元数和刚体变换](../../benchmark/parallix/rigid-reference.py) | 种子 41717，每组 65,536 个样本，31 个重载含 30 组独立反向求导 | 24,444,928 |
| [整数链](../../benchmark/parallix/integer-reference.py) | 100 万条程序，8 种整数类型各 125,000 条，每条 32 步与 4 次浮点转换 | 44,000,000 |
| [原子更新链](../../benchmark/parallix/atomic-reference.py) | 100 万条程序，u32、i32 各 25 万条，f32 共 50 万条。每条 32 步，逐步保存旧值和新值 | 64,000,000 |
| [低精度随机运算](../../benchmark/parallix/float16-reference.py) | FP16 和 BF16 各 100 万条，每条 7 个原始位检查和 32 步连续运算 | 78,000,000 |
| [随机表达式](../../benchmark/parallix/combo-reference.py) | 100 万条不同程序，从 32 种计算中随机选 16 步 | 16,000,000 |
| [带历史状态的随机计算图](../../benchmark/parallix/combo.cc) | 100 万条程序，从 48 种计算中随机选 64 步，四个寄存器交叉读写 | 64,000,000 |
| 合计 | 16 批 | **431,111,820** |

五种随机程序默认各取一个新的 32 位种子。设置 `PARALLIX_INTEGER_SEED`、`PARALLIX_ATOMIC_SEED`、`PARALLIX_FLOAT16_SEED`、`PARALLIX_COMBO_SEED`、`PARALLIX_FEEDBACK_SEED` 可以指定种子。固定回放的种子依次为 `2458797528`、`3562184091`、`1938415217`、`2794044225`、`314601799`。`--replay` 使用清单中的固定种子，忽略这五个环境变量。射线修正改变了 CPU 基线中的两个字，64 步程序使用更新后的完整日志生成输入，种子不变。跨机器回放时使用同一版本的 CPU 基线与[压力测试清单](../../benchmark/parallix/stress-reference.csv)。

[整数程序](../../benchmark/parallix/integer.cc)每步随机选择 24 种整数操作或 8 种复合表达式之一，使用上一步的结果和历史值。位移覆盖有效位数，除法覆盖正负号组合与非整除输入。每步记录一至两个原始字，每八步额外检查一次浮点转换。可单独运行 `python3 -I benchmark/parallix/integer-reference.py --stress 1000000 --seed 2458797528 --output /tmp/parallix-warp.bin`，程序条数须为 8 的倍数。

[原子程序](../../benchmark/parallix/atomic.cc)给每个线程两个独立位置，旧值参与下一步的目标和操作数选择。整数各有 9 种更新，浮点有 6 种。前 24 步指令序列互不重复。百万条程序覆盖了每种整数的 729 种有序三步组合和浮点的 216 种组合。冲突写入另用 4,097 个线程检查，累加量选用能精确相加的 0.25。

[低精度程序](../../benchmark/parallix/float16.cc)对两种格式分别遍历 65,536 个输入位模式。每条程序核对原始位、转 FP32、绝对值、取负、FP32 转回窄格式、窄格式和 FP32 取余。转换输入包含正负两侧的所有有限舍入中点、各中点旁的两个 FP32 值、特殊值与随机位模式。随后从十种操作中随机选择 32 步，上一次输出参与下一次操作数的生成。两种格式共 200 万条程序的前 24 步指令序列互不重复。

单独生成此批数据可运行 `python3 -I benchmark/parallix/float16-reference.py --stress 1000000 --seed 1938415217 --output /tmp/parallix-warp.bin`。这里的数量是每种精度的程序数。减少数量可以缩短复测时间，但可能无法覆盖全部编码和舍入边界。

16 步程序使用连续随机数、不同指数的浮点数、正负零和边界输入，生成器和执行器都检查重复序列。64 步程序使用与 Warp 相同的每线程随机流，逐步混入此前三个结果和已验证的样例。先记录本步原始位，再将传给下一步的数值限制在 `[-16, 16]`。生成器要求 100 万个前 16 步序列唯一，并检查每种计算都出现在每个位置。

[指令统计](../../benchmark/parallix/program-coverage.py)按程序逐行计数，允许重复和重叠，禁止跨行拼接。百万级测试要求每种指令出现在每个位置，每种有序三步组合至少出现一次。低精度程序还要求每种格式分别覆盖全部 1,000 种三步组合和 10,000 种四步组合。其余程序的四步组合只报告覆盖量。本轮每种整数类型及 16 步浮点程序都覆盖了 32,768 种三步组合，64 步程序覆盖了 110,592 种。这些是上述指令集的组合，不能外推到全部 Warp 类型或任务。

`producers.csv` 记录 303 个可用名称所属的测试组及各组的输出区间，另列已移除的 `select`。64 步程序从完整日志中取得 937,619 个结果字，打乱顺序，折叠成有限数值。前 937,619 条程序依次使用各个字初始化累加器。每一步还会在整个输入表中随机抽取两个字。原子计数取确定的最终状态，诊断按输出字节核验，BVH、Tile、纹理等保留各自的资源与同步约束。每个名称关联的是整个测试组，不能据此断言每个重载都有独立的随机输入或数值输出。Warp CPU 重新执行 64 步程序，起始数据中也有本地断言和带容差的专项结果。

单独测试 64 步程序时使用同一轮通过验收的 `smoke.log`，再执行下方的运行和审计命令。

```sh
python3 -I benchmark/parallix/combo-reference.py --feedback /tmp/smoke.log \
    --seed 314601799 --output /tmp/parallix-warp.bin
```

去掉 `--feedback /tmp/smoke.log` 即可改测 16 步程序。用 `--operators 16` 可复现较小的指令集，默认 32 种。`--stress` 可将随机程序数缩小到 1 至 1,000,000。失败信息中的程序号、步号和操作编号从零开始。

[粒子参考程序](../../benchmark/parallix/particle-reference.py)使用 Warp CPU 和 Tape 得出末位置、末速度、能量与三个输入的梯度。测试包含擦边接触、重复反弹、正负零，数组长度从 0 到 65,537，经过多个工作组边界后缩回小数组。只复现这批可运行 `python3 -I benchmark/parallix/particle-reference.py --output /tmp/parallix-warp.bin`，然后执行下例的运行与审计两步。

#### 检查测试能否发现错误

```sh
python3 -I benchmark/parallix/fixture-test.py
```

[故障测试](../../benchmark/parallix/fixture-test.py)先用原版 Warp 生成参考文件，确认原始文件通过，再逐次修改临时副本。154 项故障注入包括射线文件头、线程数、面角索引、截断、尾部附加字节和全部 39 个结果列的单比特改动，以及双精度乘加与随机链的高低字、分段地址越界、重叠、重复索引、分段数组的返回值和完整存储，网格命中面、重心坐标、位置、距离，矩阵求逆、向量归一化和空间变换的前向与梯度，随机程序的 FP16 与 BF16 输入梯度、FP16 扩展结果、BF16 最后一步的值、原子更新返回值、整数与浮点写入状态、整数的首步、末步高字和浮点转换、逆矩阵和刚体梯度、粒子导数、随机程序首步和末步的单比特篡改，以及重复指令序列和损坏的输入表。单比特故障要求 CPU 报告出错位置或差异数，且后续设备没有开始重放。其他检查覆盖版本、形状、零长度与超大线程数、截断、尾部附加数据和损坏的粒子批次。每种错误都要求指定的诊断，意外退出也会导致测试失败。

#### 单独复现一批

在安装了 Warp 的环境中生成二进制样本。运行 Parallix 时只读样本，不依赖 Python Warp 运行时。下面选择 CPU、可用的 asm JIT、LLVM JIT 和 Metal。使用其他设备时，沿用各后端的构建和测试开关。

```sh
python3 -I benchmark/parallix/linear-reference.py --stress 16385 --seed 29273 \
    --output /tmp/parallix-warp.bin
PARALLIX_WARP_STRESS=/tmp/parallix-warp.bin \
    PARALLIX_TEST_CPP_JIT_LLVM=1 PARALLIX_TEST_METAL=1 \
    python3 benchmark/run-clean.py --parallix_only=y -- sh -ec '
        xmake build parallix_test
        xmake run parallix_test
    ' > /tmp/parallix-stress.log
python3 -I benchmark/parallix/audit.py --stress-log /tmp/parallix-stress.log
```

`--stress` 指定每种形状的线程数，范围 10 到 65,536。每个形状一次提交，11 种形状合计每组 723 个前向值和梯度值。前 9 个线程沿用边界样例，其余由种子控制，涵盖不同指数、非零除数、可逆矩阵和重复行。

- `--distribution grid` 是默认分布，从小整数和二的幂构成的网格取值，便于检查相等分量和抵消。
- `--distribution uniform` 将连续均匀分布的随机数转为 f32，再调整指数。生成样本时加上该参数，可重点检查舍入、乘加顺序和余子式计算。种子 `12001` 配合 `--stress 257` 可复现此前的矩阵反向累加和 4×4 精度回归。
- `--distribution adversarial` 重点检查符号零、相邻浮点数、抵消、重复列、三角矩阵和只差一个浮点间隔的近重复行。

16,385 组在每台设备上比较 **11,846,355 个原始结果字**。测试输出种子、形状、线程、列号和不一致的两端十六进制位值。任何一位不同都会失败，包括正负零。多个日志分别传 `--stress-log`，种子、规模和分布必须一致。

压力模式使用独立的完成标志，单次只验证指定样本对应的工作负载。想运行完整的常规用例，需取消 `PARALLIX_WARP_STRESS`。所测数据没有穷举全部 f32 模式。其他数学、矩阵分解和几何用例中仍有按容差比较的部分，见[验收矩阵](warp-coverage.md)。

### 测量连续积分开销

```sh
PARALLIX_BENCHMARK=1 PARALLIX_TEST_METAL=1 python3 benchmark/run-clean.py --parallix_only=y -- sh -ec '
    xmake build parallix_test
    xmake run parallix_test
'
```

[积分计时用例](../../benchmark/parallix/main.cc)使用 65,536 个独立弹簧，连续积分 16 步。两条路径运行同一组内核并回读最终位置和速度。预热后交替执行，检查全部结果，记录 7 次主机端耗时的中位数，包含提交、数据传输和同步，不含重置与校验。以下是启用严格浮点选项并为四则运算保留 NaN 载荷后的一次 Apple M4 本机测量，未与 NVIDIA Warp 或手写着色器比较。

下表的首次耗时含两个尚未缓存的内核，按 32 次独立启动测量。LLVM 路径需要启动编译器，首次耗时和后续缓存命中的差别很大。

| 执行路径 | 首次运行 | 预热后 32 次独立 Run | 预热后一次 Run 整图迭代 |
| --- | ---: | ---: | ---: |
| CPU | 18.21 ms | 19.37 ms | 18.20 ms |
| CPU JIT（asm） | 15.94 ms | 15.99 ms | 15.69 ms |
| cpp-jit-llvm | 985.90 ms | 1.39 ms | 1.25 ms |
| Metal | 35.86 ms | 24.39 ms | 0.84 ms |
| WebGPU（Dawn） | 38.28 ms | 32.96 ms | 1.20 ms |
| Vulkan（MoltenVK 1.4.1） | 29.60 ms | 20.31 ms | 1.32 ms |

这组小内核对提交与同步开销很敏感。调度方式、编译缓存和机器负载会影响结果。LLVM 在本机对弹簧循环做了 4 路向量化，其他内核是否适合向量化需要单独检查。

### 测量建树和查询

设置 `PARALLIX_BENCHMARK=1` 并启用对应的 GPU 测试。[动态几何基准](../../benchmark/parallix/device-bvh.cc)每轮改变一个三角形的位置，在一次提交里重新构建全部 4,095 个三角形的 BVH，查询一条射线的最近距离、面号和交点数。预热后测量 11 次主机端总耗时并逐轮检查结果。该用例测试建树和提交开销，不能用于估算批量光追吞吐量。

在包含体数据和协作查询的回归测试中，Apple M4 上这项建树与单射线查询的中位数为 Metal 0.69 ms、Dawn 0.91 ms、MoltenVK 1.66 ms。该基准使用三角形数组，未测量新增的索引网格属性复制开销。

此前对 MoltenVK 单独测试时，优化前为 4.92 ms，复用映射缓冲区并合并描述符池后为 2.20 ms。随后每个线程用四个记录完成相邻两轮比较，将该规模的排序调度从 78 次减至 42 次。不同轮次的数据只作本机调优参考。
