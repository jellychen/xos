# GL 状态快照

依赖 xmake 静态库目标 `gl-context`，包含 `components/gl-context/context.h`。
库无 GL SDK 和链接依赖。在仓库根目录的 `xmake.config.lua` 中设置 `XOS_GL_CONTEXT_PROFILE`，默认 `"gl33"`。
例如改为 `XOS_GL_CONTEXT_PROFILE = "gles30"` 后执行以下命令。
`config` 使用文件配置，也可以清除之前缓存的命令行版本覆盖。

```sh
xmake f --gl_context_only=y --gl_context_profile=config
xmake build gl-context
```

桌面配置为 `gl10`–`gl15`、`gl20`、`gl21`、`gl30`–`gl33`、`gl40`–`gl46`。
嵌入式配置为 `gles11`、`gles20`、`gles30`、`gles31`、`gles32`。
每次只编译所选目录里的函数表和查询目标，快照字段及读写代码按该版本裁剪。
例如 `gles/2.0` 不包含查询对象入口，`gles/3.0` 增加了 `glGetQueryiv`。
切换版本后重新构建库，宿主应提供与该配置匹配的原生上下文。

由宿主提供 `XOS::GL::Proc Resolve(const char* name)`，同时覆盖基础库导出和动态入口，找不到时返回空指针。
同一进程有多个驱动时，按对应上下文选取加载器。

```cpp
XOS::GL::Context snapshot(Resolve);
if (!snapshot.Save()) {
    return false;
}
DrawOverlay();
return snapshot.Restore();
```

构造后可用 `IsSupported()` 检查所需入口。一个对象保留最近一次快照，可以重复恢复。
嵌套使用时每层各用一个实例。对象析构只释放 CPU 内存。
在同一个原生上下文当前的线程调用，保持上下文、函数地址和引用的 GL 对象有效。
不要跨线程并发使用。调用期间不会读取或清空 GL 错误。
ES 3.1 和 3.2 构建在 Save 和 Restore 前检查上下文版本，避免加载器提供了高版本符号但实际驱动不支持。
Restore 写回后再次读取快照覆盖的字段并逐项比较。发现差异时返回 false，原快照仍可用于重试。
这会增加驱动查询和同步开销。首次回读可能分配内存并抛出 std::bad_alloc，失败后不能假定宿主状态已恢复。

## 范围

- 桌面 GL 1.0–3.0 按传统管线处理，3.1 按去除废弃功能的接口处理，3.2–4.6 按核心模式处理。
  ES 支持 1.1 Common、2.0、3.0、3.1、3.2。ES 1.0 缺少完整状态回读，不提供该构建配置。
- 按版本保存视口、裁剪、混合、深度、模板、光栅化、采样、像素布局、程序与管线、
  顶点数组绑定、通用属性格式、数据源、步长、指针和启用位、读写帧缓冲与路由、渲染缓冲、纹理单元与采样器、图像单元、
  通用和索引缓冲绑定。传统管线额外保存矩阵栈顶、当前颜色和法线、透明度测试、雾参数、各灯启用位及全局环境光。
- 在绘制边界操作，先结束 Begin/End、条件渲染、查询和变换反馈。可检测的活动核心查询
  或变换反馈会让 Save 和 Restore 返回 false，原快照保持有效。GL 3.x 无法可靠检测活动反馈。
- 快照引用对象名称。隔离代码应使用自己的 VAO、FBO 和程序。不会回滚对象删除、缓存与纹理内容、
  uniform、未声明类型的现代常量属性、附件修改、查询结果、错误队列、调试回调或扩展状态。
  传统管线的矩阵栈深度、灯光材质参数、纹理环境和客户端数组等也未完整覆盖。
  桌面 GL 4.1 和 4.2 无法通过核心查询辨别双精度属性传递方式。
  若第三方可以任意修改资源或未跟踪状态，应使用独立且不共享对象的原生上下文和独立渲染目标。

## 常量顶点属性

GL 2.x 和 ES 2.0 使用浮点常量，自动保存未启用数组的当前值，桌面属性 0 除外。
从 GL 和 ES 3.0 起，常量的原始类型不能从 VAO 的数组格式推断。
[ES 3.2 第 10 章](https://registry.khronos.org/OpenGL/specs/es/3.2/es_spec_3.2.pdf#page=303)
规定用不匹配的类型读取当前值会产生未定义结果。无参数 Save 在这些版本上跳过常量。
如需保留常量，按位置指定宿主上一次设置它们时使用的类型，跳过没有定义或不使用的位置。

```cpp
using XOS::GL::AttributeType;
const AttributeType types[] = {
    AttributeType::SKIP, AttributeType::FLOAT, AttributeType::INT, AttributeType::UNSIGNED_INT};
if (!snapshot.Save(types)) {
    return false;
}
DrawOverlay();
return snapshot.Restore();
```

上例保留位置 1 到 3。类型表由快照复制。DOUBLE 仅适用于桌面 GL 4.1 及以后版本。
桌面 GL 3.0 的位置 0 必须跳过。类型不受支持或位置超出驱动限制时返回 false。

## ES 3.1 和 3.2

非默认 VAO 独立保留属性与绑定槽的关联、相对偏移、64 位缓冲偏移、步长及实例除数。
默认 VAO 使用传统指针入口。宿主必须保持指针指向的内存有效，快照本身不会解引用客户端指针。
ES 3.1 还覆盖存储缓冲、原子计数器、间接调度、图像单元、程序管线和多重采样掩码。
ES 3.2 另外处理纹理缓冲、分输出混合与颜色掩码、采样着色、补丁顶点数及调试输出开关，
还保存图元包围盒，并检查 GL_PRIMITIVES_GENERATED 活动查询。

## 兼容性核对

使用 [Khronos 注册表](https://github.com/KhronosGroup/OpenGL-Registry/blob/main/xml/gl.xml) 核对编译出的入口与枚举，依照状态表选择独立回读测试。
名称存在不能证明某条查询在任意绑定条件下都有效。下表记录本次实际测试范围，未逐字段穷举所有规范表格。

| 编译配置 | 实际驱动或测试方式 | 重点检查 |
| --- | --- | --- |
| gl10 至 gl21 | CGL GL 2.1 | 单读写缓冲、提示、灯光开关、环境光和雾 |
| gl30 | 模拟驱动 | 入口、活动查询、写入失败和重试 |
| gl31 至 gl41 | CGL GL 4.1 | 顶点属性、光栅化提示、适用版本的平面着色约定与曲面细分 |
| gl42 至 gl46 | 模拟驱动 | 压缩像素块布局、GL 4.6 深度偏移限制 |
| gles11 | ANGLE ES 1.1 | 点大小、线平滑、灯光和雾 |
| gles20、gles30 | ANGLE ES 3.0 | 顶点缓冲、浮点及适用的整型常量、纹理和查询 |
| gles31 | ANGLE SwiftShader ES 3.1 | 共享顶点槽、图像、存储缓冲、间接调度和管线 |
| gles32 | 模拟驱动 | 版本拒绝、图元查询、包围盒、混合、补丁和纹理缓冲 |

规范依据包括 [GL 2.1 第 6 章](https://registry.khronos.org/OpenGL/specs/gl/glspec21.pdf)、
[GL 4.6 Core 第 23 章](https://registry.khronos.org/OpenGL/specs/gl/glspec46.core.pdf)、
[ES 1.1 第 6 章](https://registry.khronos.org/OpenGL/specs/es/1.1/es_full_spec_1.1.pdf)、
[ES 2.0 第 6 章](https://registry.khronos.org/OpenGL/specs/es/2.0/es_full_spec_2.0.pdf)、
[ES 3.1 第 20 章](https://registry.khronos.org/OpenGL/specs/es/3.1/es_spec_3.1.pdf) 和
[ES 3.2 第 21 章](https://registry.khronos.org/OpenGL/specs/es/3.2/es_spec_3.2.pdf)。

## 验证

在仓库根目录执行以下命令，替换版本名可验证其他配置。

```sh
python3 benchmark/run-clean.py --gl_context_only=y --gl_context_profile=gles31 -- xmake run gl-context-profiles
python3 benchmark/run-clean.py --gl_context_only=y --gl_context_profile=gles32 -- xmake run gl-context-state
python3 benchmark/run-clean.py --gl_context_only=y --gl_context_profile=gl41 -- xmake run gl-context-test
```

gl-context-profiles 核对入口选择。gl-context-state 对所有编译配置使用模拟驱动验证丢失写入和恢复重试，
并在支持时测试活动查询等版本特性。gles31 和 gles32 也保留原目标 gl-context-es-state。
gl-context-test 在 macOS 上通过 CGL 测试 gl10 至 gl21、gl31 至 gl41，
在安装相应 EGL 和 GLES 开发包的 Linux 上通过 EGL 测试 gles11 至 gles32。
ES 3.1 和 3.2 测试显式请求对应次版本，创建失败返回 2。
