# 从 GLSL AST 生成着色器

四个后端直接读取 `GLSL::Program`。可以在不附带原始源码的情况下生成输出。生成器不调用外部编译器，也不依赖 SPIRV-Cross、Vulkan SDK 或 Metal SDK。

| xmake 目标 | 接口 | 输出与入口 |
| --- | --- | --- |
| `glsl-spir-v` | `SpirvEmitter::Generate` | Vulkan SPIR-V 字数组，入口 `main` |
| `glsl-glsl` | `GlslEmitter` | 桌面 GLSL 或 ESSL，入口 `main` |
| `glsl-hlsl` | `HlslEmitter` | HLSL Shader Model 5 子集，入口 `main` |
| `glsl-msl` | `MslEmitter` | MSL，入口 `main0` |

`codegen/literals.h` 统一存放各生成器的字符串、字符、诊断和 C++、JavaScript 运行时模板。测试输入和预期值独立保存在 `benchmark/glsl-compiler`，不引用这些常量。

## 调用

链接 `glsl-compiler` 和所需的生成目标。编译器管理 AST 的生命周期。再次调用同一个编译器的 `Compile` 前完成所有生成操作。不同线程可并行读取稳定的 AST，各自使用独立的输出和诊断对象。

```cpp
#include "compiler.h"
#include "glsl-emitter.h"
#include "spirv-emitter.h"

GLSL::Compiler compiler;
GLSL::CompileOptions options;
options.stage_ = GLSL::IrShaderStage::EShLangVertex;
options.target_ = GLSL_TARGET_VULKAN_1_2;
const auto program = compiler.Compile(shaderText, options);
if (program) {
    GLSL::Codegen::Diagnostic error;
    std::vector<std::uint32_t> words;
    std::string text;
    XOS::Glsl::GlslEmitter es(XOS::Glsl::GlslProfile::ES, 310);
    if (XOS::Glsl::SpirvEmitter::Generate(program, words, &error) &&
        es.Generate(program, text, &error)) {
        // Both outputs now belong to the caller.
    }
}
```

前端失败时读取 `compiler.GetDiagnostics()`。生成失败时读取 `error.message_`、`file_` 和 `line_`。失败的调用会保留原有输出。只有在 `GLSL::Program::CheckLink(&program, 1)` 已成功且树未修改时才可使用 `SpirvEmitter::GenerateValidated` 跳过重复检查。复用输出向量可避免重复申请容量。每次生成使用 16 KiB 栈上临时存储，较大模块按需申请额外内存。

## 版本与接口约定

- 桌面 GLSL 可选 110、120、130、140、150、330、400、410、420、430、440、450、460。默认 450。
- ESSL 可选 100、300、310、320。默认 300。100 省略 `es` 后缀。
- 不支持显式位置或绑定的旧版本按变量名链接，应用需按名称配置属性和纹理单元。旧版片元输出限一个位置为零的 `vec4`。
- HLSL 和 MSL 使用显式 location 映射阶段接口。组合采样器拆为相同 binding 编号的纹理和采样器。缓冲区支持集合零内含单个 std430 标量运行时数组的命名块。Metal 的工作组大小由宿主设置，生成的内核会注明 GLSL 的尺寸。
- 源码后端保留坐标计算，不自动调整裁剪空间、深度范围、纹理方向或绕序。跨图形 API 时需配合宿主的管线约定。

## 当前覆盖

SPIR-V 覆盖前端的 14 个阶段。传统图形和计算阶段发射 SPIR-V 1.0。光追和任务、网格阶段发射 SPIR-V 1.4，并声明对应的 KHR 或 EXT 扩展。GLSL 与 ESSL 覆盖版本允许的六个传统图形及计算阶段。HLSL 和 MSL 首版支持顶点、片元、计算阶段。

各后端支持的类型、语句和资源子集不同。主要覆盖布尔值、32 位数值、向量、部分矩阵运算、函数调用、分支和循环。SPIR-V 还覆盖部分结构体、数组、switch、缓冲区和光追操作。双精度、完整的采样器与图像集合、各类扩展、复杂嵌套缓冲区布局及跨阶段链接均未全面验证。阶段支持不构成完整的语言兼容性保证。

## 验证

在仓库根目录执行全部组件回归。组件的构建目标统一定义在 `components/glsl/xmake.lua`。

```sh
python3 benchmark/run-clean.py --glsl_compiler_only=y -m release -- xmake test
```

使用 C++20 编译器和 Node.js 执行同一片元着色器生成的两份宿主代码，逐例验证四个颜色分量和丢弃状态。

```sh
python3 benchmark/run-clean.py --glsl_compiler_only=y -m release -- python3 benchmark/glsl-compiler/check-host.py
```

下列命令需要 PATH 中有 `spirv-val` 和 `glslangValidator` 或 `glslang`。外部工具仅供测试。省略 `--source` 可仅校验 SPIR-V。在具备 Metal 设备和 Swift 的 macOS 上加 `--metal` 可编译 MSL 并运行计算内核。

```sh
python3 benchmark/run-clean.py --glsl_compiler_only=y -m release -- python3 benchmark/glsl-compiler/validate.py --source
```

在 Linux 或 macOS 上可添加 `--vulkan`，执行原始 GLSL、直接生成的 SPIR-V 和重新编译的 GLSL 450、ESSL 310、HLSL。测试程序需要 C++20、Vulkan-Hpp 头文件、Vulkan 加载器和可用的计算队列。`VULKAN_SDK` 可指定 SDK 根目录，`GLSL_VULKAN_LIBRARY` 可指定加载器动态库。此选项已包含 `--source`。

```sh
python3 benchmark/run-clean.py --glsl_compiler_only=y -m release -- python3 benchmark/glsl-compiler/validate.py --vulkan
```

计算测试分别关闭和开启默认优化，比较 AST 序列化前后的生成结果。每次执行都与独立的 CPU 计算结果逐字比较，包含小整数、32 位边界、固定种子的伪随机值和两个尾部保护字。Vulkan 检查器还故意改错两个参考值，确认能报告正确的错误位置。结构体、矩阵、数组、switch 和工作组共享内存的专项用例只对照原始 GLSL 和直接生成的 SPIR-V。非计算阶段主要验证结构、编译和接口，未在设备上逐阶段执行。

性能测试只统计已检查的顶点 AST 到 SPIR-V 的转换，重复 30000 次。测试禁止临时内存池回退到堆，并检查输出缓冲区是否复用。该数值不含解析、语义检查、文件读写或独立校验。
