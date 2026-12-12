# GLSL / GLSL ES 预处理器

本目录为单层结构，实现文件使用 `.cc` 后缀，头文件使用 `.h`；除公共接口 `preprocess.h/.cc` 和 `preprocess-cxxwrap.h/.cc` 外，源码文件统一使用 `pp-` 前缀，其余单词用小写和短横线连接。每个文件最多一个 `struct` 或 `class` 定义，嵌套类型也拆分到独立文件。成员变量统一使用小写下划线并以 `_` 结尾，例如 `current_pos_`、`source_`。构建不需要 Python、Flex/Bison 或完整 glslang。

- `preprocess.h`、`preprocess.cc`：公共 C/C++ 接口、版本选择和预处理输出；选项和结果分别放在 `pp-preprocess-options.h`、`pp-preprocess-result.h`。
- `pp-parse-context.h`、`pp-parse-context.cc`：独立的诊断、扩展和指令上下文。
- `pp-*.cc`、`pp-*.h`：glslang 的扫描、宏展开及条件编译核心。
- `pp-scan.*`、`pp-source-location.h`：字符输入与源码位置。
- `pp-pool-alloc.*`、`pp-pool-allocator.h`、`pp-pool-page.h`、`pp-pool-state.h`、`pp-allocation.h`：内存池及独立的页、状态和分配记录。
- `pp-common.h`、`pp-common-types.h`、`pp-pool-*.h`：基础工具、容器和类型聚合入口。
- `pp-versions.h`、`pp-visibility.h`：版本和符号可见性依赖。
- `pp-test.cc`：命令行入口。静态库和命令行目标在组件根目录的 [xmake.lua](../../xmake.lua) 中定义。

项目根目录执行：

```sh
xmake
xmake run glsl-pp benchmark/preprocessor/glslang/preprocessor.simple.vert
xmake check-preprocesser
```

通过 `add_deps("glsl-preprocesser")` 链接，使用 `#include "preprocess.h"`。`glsl_preprocess` 返回 0 表示成功、1 表示预处理错误、-1 表示参数或内存错误；结果使用 `glsl_preprocess_result_destroy` 释放。选项结构和函数声明见 `preprocess.h`。

CLI 从文件或 stdin 读取，stdout 输出结果，stderr 输出诊断。`--es` 将没有 `#version` 的输入默认为 ES 100，否则为桌面 GLSL 110；显式版本优先。`--extension GL_NAME` 可重复声明宿主支持的扩展。默认提供文件系统 `#include`，源码仍需显式声明包含扩展。

调用方应以 `{0}`（C）或 `{}`（C++）初始化 `GLSLPreprocessOptions`，默认使用严格宿主检查。附加选项与 CLI 对应如下：

- `preprocess_only_` / `--preprocess-only`：将语言版本支持和扩展支持校验交给下游，仍检查指令语法。
- `mesa_compatibility_` / `--mesa`：使用 Mesa glcpp 的预处理数字、`defined`、扩展指令和内置宏拼接规则；默认也允许旧版本注释续行。
- `allow_comment_continuations_` / `--allow-comment-continuations`：单独允许旧版本行注释续行，适用于 WebGL 源码处理。
- `disable_line_continuations_` / `--disable-line-continuations`：关闭反斜线续行，优先于其他续行选项。

空宏实参、数字拼接、拼接结果重扫描和递归宏禁用标记由各模式共用的核心实现处理。包含策略独立配置；所有模式均只执行预处理。

代码源自 [glslang 16.0.0](https://github.com/KhronosGroup/glslang/tree/16.0.0/glslang/MachineIndependent/preprocessor)，原始版权声明和许可条款集中保存在 `LICENSE.txt`。原始源码归档 SHA-256：`172385478520335147d3b03a1587424af0935398184095f24beab128a254ecc7`。

剥离时去掉完整编译器依赖和 `Scan.cpp` 中的 GLSL 语法分析部分，名称/续行检查改编自上游 `ParseHelper.cpp`；另外统一输入换行，并回移上游 `6cbfdd6` 的 200 层宏展开深度保护。当前仅做预处理，不包含 AST、类型检查、SPIR-V 或完整 WebGL 验证。

API 测试、公开用例和测试运行器统一放在根目录 [benchmark](../../benchmark/README.md)。Python 只用于该目录的测试工具，不参与预处理器构建。

条件表达式在默认模式使用 signed/unsigned 64 位预处理整数及通常算术转换，支持无符号常量和宽整数宏；未选中分支跳过算术求值但检查语法。有符号溢出、非法移位和输入资源边界会诊断。Mesa 兼容模式为复现其 25.0.7 用例保留历史求值行为。

`glsl_preprocess_sources` 接受多个源码片段及可选显式字节长度，无分隔地拼接并保留物理源码编号；允许非 NUL 结尾的显式长度缓冲区，不接受缓冲区内 NUL。CLI 接受多个文件参数，`--default-version` 设置无版本指令时的默认版本。`reject_macro_defined_` / `--reject-macro-defined` 可选择旧 WebGL 对宏产生 `defined` 的拒绝策略；默认不拒绝这种未定义/实现策略输入。

## C++17 包装接口

C++ 调用方只需包含 `preprocess-cxxwrap.h`。`GLSL::Preprocessor` 通过 PImpl 隔离 C 接口、内存池和扫描器头文件；输入和结果使用 `std::string_view`，无需手动释放 C 缓冲区。配置名称和宏值会复制到包装类中；输入视图仅在调用期间借用。

```cpp
#include "preprocess-cxxwrap.h"
#include <iostream>

GLSL::Preprocessor processor;
processor.SetGles()
    .AddDefine("QUALITY", "2")
    .AddDefine("MAX_LIGHTS", "8", false);
if (processor.Process("#if QUALITY >= 2\nMAX_LIGHTS\n#endif\n")) {
    std::cout << processor.GetSource();
} else {
    std::cerr << processor.GetDiagnostics();
}
```

`AddDefine(name, value = "1", allowOverride = true)` 按名称维护外部宏集合，同名再次配置会更新值及保护策略。`false` 会使源码中任何活跃的 `#define` 或 `#undef` 报错，即使替换内容相同；不活跃的条件分支不报错。默认允许源码首次替换外部定义；替换后恢复 GLSL 常规重定义规则。`ClearDefines()` 清空外部宏，`ClearExtensions()` 清空扩展能力。

`ProcessSources({part1, part2})` 无分隔地拼接多段源码，并保留源码编号。允许将上次 `GetSource()` 返回的视图传入下一次处理。结果视图在下一次处理或所属实现被销毁后失效；需要长期保存时复制到 `std::string`。包装类不可复制，支持移动；移动后的原对象可以按默认配置重新使用。不同实例可以并发使用，同一实例需调用方同步。

`pp-test.cc` 仅通过此包装类实现 CLI。`--define NAME[=VALUE]` 配置可覆盖宏，`--locked-define NAME[=VALUE]` 配置保护宏；省略值表示 1，`NAME=` 表示空替换。

## C 接口外部宏

```c
#include "preprocess.h"

GLSLPreprocessDefine defines[] = {
    GLSL_PREPROCESS_DEFINE_INIT("QUALITY", "2"),
    GLSL_PREPROCESS_DEFINE_INIT("MAX_LIGHTS", "8")
};
defines[1].allow_override_ = false;
GLSLPreprocessOptions options = {0};
options.gles_ = true;
options.defines_ = defines;
options.define_count_ = sizeof(defines) / sizeof(defines[0]);
GLSLPreprocessResult result = {0};
int status = glsl_preprocess("QUALITY MAX_LIGHTS\n", &options, &result);
/* Consume source, diagnostics and extension records, then release the complete result. */
glsl_preprocess_result_destroy(&result);
```

C 使用 `GLSL_PREPROCESS_DEFINE_INIT` 获得默认可覆盖策略；C++ 的 `GLSLPreprocessDefine` 聚合初始化本身也默认可覆盖。C 结构体裸 `{0}` 会将布尔值初始化为 false，因此配置宏时不要省略策略初始化。`value_ == NULL` 表示 1，空字符串表示空宏；重复名称、预定义内置宏名称、非法标识符及可能跨越定义行的替换文本返回 -1。数组及字符串需保持到调用结束。

自定义普通成员函数统一大写字母开头，包括 `TPPContext`、`TInput` 及相关扫描器接口。`operator...` 和 `PoolAllocator` 的标准 allocator 协议名称保留语言/标准库规定的拼写。

此库的输入语言范围固定为 GLSL / GLSL ES；C/C++ 是调用接口及实现语言，不代表支持完整 C/C++ 预处理。

所有自有类和结构体名称以大写字母开头，包括 `PoolAllocator`、内部输入类型及 C 接口记录 `GLSLPreprocessOptions` / `GLSLPreprocessResult` / `GLSLPreprocessDefine` / `GLSLPreprocessExtension`。C 函数和头文件名称保持原有拼写；使用旧记录类型名称的调用方需更新类型名。标准 allocator 重绑定使用 C++17 `std::allocator_traits` 自动推导；字符串哈希使用 `GLSL::TStringHash`，不再定义小写名称的嵌套 rebind 结构体或 std::hash 特化。

严格模式的 ES 300 / 310 / 320 显式版本声明必须在原始第一行由真实换行终止。仅传入 `#version 320 es` 而没有末尾换行会报错；普通源码的末尾换行规范化不会补救非法的 ES 版本声明。`preprocess_only_` 和 Mesa 兼容选项仍保留各自的上游宿主策略。

## 文件包含

`SetIncludeEnabled(bool = true)` 默认开启，C 选项 `disable_includes_ = true` 或 CLI `--disable-includes` 可关闭。开启解析能力后，源码仍需在使用前声明 `#extension GL_GOOGLE_include_directive : require`（或 enable）；缺少声明、显式 disable 或关闭配置时，活跃的包含指令报错。不活跃条件分支中的包含不会访问文件。

`SetSourceName(path)` 指定根文件名；CLI 自动使用首个输入文件路径，stdin 可用 `--source-name` 指定。引号包含先搜索包含者所在目录，再搜索按添加顺序排列的 `AddIncludeDirectory(path)`；尖括号只搜索配置目录。对应 C 选项为 `source_name_`、`include_directories_` / `include_directory_count_`。CLI 可重复使用 `--include-directory`。读取时规范化 LF、CRLF、CR、LFCR，接受空文件和无末尾换行的文件，拒绝 NUL 字节；每次请求重新读取文件。

`SetMaxIncludeDepth(n)` / `max_include_depth_` / `--max-include-depth` 控制深度，0 表示默认 64。支持嵌套、相对路径和包含保护宏；无保护循环会触发深度错误。包含文件不能关闭外部条件块，包含内部未闭合条件会报错。诊断、`__LINE__`、`__FILE__` 及 `#line` 随包含切换并在返回时恢复。`SetPreprocessOnly()` 还复现上游 `-E` 对根源码末行包含指令缺少换行的拒绝策略。

这里提供 Google 包含扩展的文件解析约定。OpenGL `GL_ARB_shading_language_include` 的 named-string 对象与相关 OpenGL API 没有实现，不能将文件解析等同于完整 ARB 包含接口。

## 获取扩展指令

`GetExtensions()` 返回 `const std::vector<GLSL::ExtensionDirective>&`，保存活跃、语法有效的 `#extension` 指令，包含 `name_`、`behavior_`、`source_`、`line_`。保持处理顺序及重复记录，包含文件中的指令同样保留；不活跃分支不记录。结果与预处理输出分别保留，`AddExtension()` 配置的是宿主能力，不会自动产生源码指令记录。

数组和字符串由包装类持有，到下一次处理或实现销毁时失效；需要长期保存可复制。C 结果使用 `extensions_` / `extension_count_`，随 `glsl_preprocess_result_destroy()` 一次释放。C 结果记录应整体使用 `{0}` / `{}` 初始化，不能只初始化旧的两个字符串指针。

## 分配与性能

临时 token、宏表节点、输入栈、扫描位置、源码规范化及包含文本使用请求作用域内存池。线程复用普通页，请求结束统一回收；每线程空闲页缓存最多 128 个 8 KiB 页（1 MiB），大块分配及超限空闲页及时释放。这个上限不是活跃请求总内存上限。输出、诊断和公开结果仍独立拥有内存，保证请求结束后可用；不同线程不共享临时池。包装类复用源码指针/长度数组容量。

性能测量见 [benchmark/README.md](../../benchmark/README.md)，普通构建和正确性测试不启用分配计数钩子。
