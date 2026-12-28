# Parallix 可行性评审

**结论：可以采用 C++ 建图和多后端编译架构。不能承诺任意 Warp 程序都能原样在六个后端执行。** 本文记录架构选型依据。当前实现和验证范围见[快速上手](README.md)。

| 待判断的问题 | 结论 | 依据 |
| --- | --- | --- |
| 普通 C++20 能生成带类型的 kernel 吗 | 可行。值用运算符组合，动态分支和循环用显式构造器 | [LuisaCompute](https://github.com/LuisaGroup/LuisaCompute) 已用 C++ 重载记录 AST，并支持 CUDA、DirectX、Metal、Vulkan 和 C++ 回退 |
| 节点能覆盖 Warp 的使用模式吗 | 需要扩展到结构化程序和任务图。单棵表达式树不足 | [Warp 编程模型](https://nvidia.github.io/warp/stable/user_guide/programming_model.html) 区分宿主、单线程和线程块协作。赋值、查询迭代、屏障、跨启动求导都需要额外语义 |
| 一份程序能编译到多个目标吗 | 有工程先例。目标能力和数据布局需在转换为目标代码时检查 | [Slang](https://github.com/shader-slang/slang) 已有多目标代码生成与自动微分能力。它和 LuisaCompute 都不能单独证明 Warp 兼容性 |
| 六端都能覆盖 Warp 的全部原生行为吗 | 无法无条件成立 | Warp 可直接嵌入 [CUDA 与内联 PTX](https://nvidia.github.io/warp/stable/user_guide/programming_model/cpp_cuda_workflows.html#inline-ptx)。浏览器 WebGPU 接收 [WGSL](https://www.w3.org/TR/webgpu/#shader-modules)，没有提交任意 PTX 或绑定 CUDA 流的通用接口 |
| 能保持原有 Warp Python 写法吗 | 可为受支持语法另建 Python 前端 | 需要解析装饰器、类型注解、作用域、赋值和控制流，也要提供数组、设备、启动与 Tape 等宿主 API。仅构建 C++ 节点库不足以运行现有 Python 脚本 |

## 先确定兼容承诺

以 [Warp 全量能力清单](warp-coverage.md) 为需求来源，不按最弱后端裁掉算子。按 **具体操作 × 参数和精度 × 设备能力** 做判断，给出原生执行、等价展开、显式转移到其他设备、缺失四种结果。只有前两类计入该后端的语义覆盖。转移要由调用方允许，记录搬运和同步开销；涉及设备身份、外部流、共享地址或原生代码时可能无法转移。任何缺失都应暴露给上层。

例如 `wp.atomic_add` 的浮点版本在 [WGSL 核心原子类型](https://www.w3.org/TR/WGSL/#atomic-types) 上无法直接表达。针对独立的 32 位存储槽，可以评估用整数位模式和 CAS 循环实现。需要核对旧值、别名、NaN、符号零和竞争条件。未经验证不能标为等价，普通的读、加、写也不能代替它。对于用户自定义 PTX，必须有目标专用实现或可分析的等价算法。

## 需要保留的内部结构

```text
C++ 表达式与建图回调                 将来的 Warp Python 前端
            └───────────────┬────────────────┘
                     类型、函数、资源声明
                 ┌──────────┴──────────┐
            kernel 程序               任务图
       值、块、循环、引用、协作        启动、拷贝、事件、库调用
                 └──────────┬──────────┘
                  求导、版本与能力检查
                  目标布局和算法选择
                 代码生成与设备运行时
```

推荐保留可分析的结构化中间表示（IR）。先表示局部变量和循环，随后可以转为静态单赋值形式（SSA）。内存及随机状态的次序单独记录。对 tile、邻居查询、矩阵分解等操作，先保留数学含义和梯度规则，再决定调用库还是展开。这样 Python 兼容层和 C++ 用户共享同一套含义，后端无需理解 Python 语法。

### 六个目标的实际编译路径

| 目标 | 候选路径 | 首要验证点 |
| --- | --- | --- |
| CUDA | CUDA C++ → [NVRTC](https://docs.nvidia.com/cuda/nvrtc/index.html) → PTX → 驱动加载 | 设备函数、结构体布局、动态共享内存、原生扩展链接 |
| Vulkan | 直接生成 [SPIR-V](https://docs.vulkan.org/guide/latest/what_is_spirv.html) 或通过编译器生成 → 计算管线 | 资源绑定、存储布局、能力声明和内存模型 |
| Metal | MSL → [Metal 库](https://developer.apple.com/documentation/metal/mtldevice/makelibrary(source:options:)) → 计算管线 | 参数布局、线程组内存和设备支持的精度 |
| DirectX 12 | 当前使用 HLSL → D3DCompile → DXBC → 计算管线。后续可接 [DXC](https://github.com/microsoft/DirectXShaderCompiler) 生成 DXIL | Shader Model、资源绑定和波操作 |
| WebGPU | WGSL → [着色器模块与计算管线](https://www.w3.org/TR/webgpu/#shader-modules) | 设备限制、可选特性、一致控制流和存储对齐 |
| CPU | 解释器、仓库 asm 和运行时调用 Clang/LLVM 编译 C++20 | 调用约定、SIMD、并行调度和线程块同步。可继续评估进程内 [ORC JIT](https://llvm.org/docs/ORCv2.html) |

这里区分生成代码、编译和提交。MSL、HLSL、WGSL 是源码，PTX 和 SPIR-V 也仍需平台处理。表中列出可选路径，具体依赖以[构建配置](xmake.lua)为准。CPU 后端需要模拟协作时，可以按屏障切分阶段并保存每个逻辑线程的局部状态；逐线程跑完整个含屏障的函数并不能重现块语义。

## 三个可手算的反例

### 1. 二维坐标正确，数组仍可能读错

```cpp
auto scale = g.kernel("scale", [&](auto& k) {
    auto [row, col] = k.template tid<2>();
    dst.store(row, col, src(row, col) * gain);
});
auto work = scale.over(rows, cols);
```

取 `rows=2, cols=3`。线性序号 4 对应 `(1,1)`。若输入视图偏移 8 字节、两维步长为 32 和 4 字节，读取地址偏移应为 44 字节。若硬编码连续数组会得到 24。另一个独立风险是 [WGSL 布局](https://www.w3.org/TR/WGSL/#alignment-and-size) 对 `array<vec3<f32>>` 使用 16 字节步长。紧密排列的三浮点数据每项只有 12 字节。需要按布局选择标量寻址或重排，逻辑 `vec3` 本身不足以决定存储。

### 2. 线程提前退出会破坏分块归约

对 65 个值为 1 的元素做每块 64 线程的归约。第一轮两个块的结果为 64 和 1，第二轮结果为 65。最后一块只有一个有效输入，其他线程仍要参与屏障。应由条件读取产生零填充，随后所有线程执行归约，不能让无效线程先退出。见 [Warp Tiles](https://nvidia.github.io/warp/stable/user_guide/programming_model/tiles.html) 和 [WGSL 一致性要求](https://www.w3.org/TR/WGSL/#uniformity-analysis)。

```text
block_reduce(input, n, width=64)
  i = block_id * 64 + lane_id
  x = if i < n then load input[i] else 0
  s = block_sum(x)
  if lane_id == 0 then store partial[block_id], s
```

这要求图中显式区分运行域、活跃元素和参与同步的线程集合。不同块之间的最后一次加总另起任务。

### 3. 前向正确，梯度仍可能错

任务 A 计算 `y=x*x`，任务 B 计算 `loss=3*y`。当 `x=2` 时，前向为 12，反向应为 `dLoss/dx=12`。若 A 原地写回并用覆盖后的 4 求导，就会得到 24。只有记录了旧版本、能重算旧值或明确拒绝不安全的原地求导，才有条件支持 [Warp Tape](https://nvidia.github.io/warp/stable/user_guide/differentiability.html)。对角度、距离和空间查询还要单独核对不可微点的约定。

## 建议的可行性验收顺序

1. **表达验证**。将上述三个案例、[积分与压缩](design.md)以及真实 SPH 邻居循环分别写成 C++ 草图和规范化图。不得借助某个目标的源码片段才能表示普通算法。
2. **执行验证**。获准开始实现后，先让相同图在可逐步检查的 CPU 参考路径和 WebGPU 上运行，覆盖布局、越界保护、原子与协作。用 Warp CPU 或 CUDA 求对照结果。增加 CUDA 检验 Warp 专有能力，并在真实设备上分别验证其余目标。
3. **上层验证**。以稀疏求解、可微仿真、空间查询和分块矩阵乘为独立验收。记录数值误差、梯度、资源开销、首次编译与重复启动耗时。未经对应设备测试，不能保证性能或完整兼容。

在进入运行时开发之前，若仍需把任意设备指针、CUDA 流或原生 PTX 当成所有后端都必须接受的普通值，应先调整兼容目标。若要求是框架能完整描述这些能力，并对每个目标明确实际支持方式，则可以继续推进。
