# 构建、验证与维护

[回到内核文档](README.md) · [函数清单](functions.csv) · [测试和参照数据](../../../benchmark/turbo-shape/README.md)

## 编译并运行示例

从仓库根目录执行。`components/turbo-shape` 是 C++ 头文件搜索根目录。普通内核目标为 `turbo-shape`，独立展开器为 `ts-uv-unfold`。示例覆盖全部模块，需启用默认配置下的完整内核。构建使用项目已有的 GLM、Eigen 和 C++20 工具链。

```sh
python3 benchmark/run-clean.py -y -m release --turbo_shape_only=y --turbo_shape_threads=y -- bash -ec '
    xmake build turbo-shape
    bin="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    python3 benchmark/turbo-shape/doc-examples.py "$bin"
'
```

上面的产物路径适用于 macOS arm64。串行构建把 `--turbo_shape_threads` 设为 `n`，同时给示例检查器传 `--serial`。检查器从所有 `start.md` 和 `example-*.md` 中读取 C++ 代码，每个文件单独编译、链接并执行。示例函数返回 `false`、编译失败或超时都会使检查失败。没有安装在默认 xmake 路径的 GLM 和 Eigen 可以分别通过 `-I` 指定头文件目录。

## 文档入口与维护位置

| 文件 | 内容如何维护 |
| --- | --- |
| [首页](README.md)、本页与各模块的 `start.md`、`example-*.md` | 手写。一个示例文件包含一个 `cpp` 代码块和一个无参数的 `bool Example…()` 函数。要检查的结果必须写入返回条件。第一个正文段落概括任务和验收，生成器按显式引用的内核头文件反向链接到示例 |
| [模块说明](../../../benchmark/turbo-shape/doc-modules.json) | 修改模块职责、数据约定和使用提示。添加顶层模块时同步更新构建配置、说明、首页及示例 |
| 目录页、[可运行示例索引](examples.md)、源码对应的函数页、[建模算子](operators.md) 和[逐项清单](functions.csv) | 从源码、注释和实际调用生成。修改函数签名、默认值、错误语义或示例后重新生成 |
| 模块内的 `guide.md` | 从源模块说明同步，生成时转换相对链接。维护入口在每份指南开头 |
| [建模缺口](modeling-gaps.md)、[Blender 修改器](blender-modifiers.md)和 [Cinema 4D 对照](cinema-4d-geometry.md) | 直接维护文档根目录下的三份清单 |
| [压力回归](../../../benchmark/turbo-shape/README.md) | 单独记录样本、输入范围、性能基准和已知差异。源码文档数量与执行覆盖率独立统计 |

## 更新和复核

以下工具使用 Python 3.10 或更高版本和本机 Clang 的 C 接口。扫描器直接加载 `libclang`，不会向内核引入运行时依赖。macOS 默认使用 Command Line Tools，可以通过 `--libclang` 指定库。测试和内核的编译参数需与本地 GLM、Eigen 一致。

```sh
python3 benchmark/turbo-shape/doc-build.py --compile -j 4
python3 benchmark/turbo-shape/doc-build.py --check -j 4
python3 benchmark/turbo-shape/doc-build.py --links
```

- 第一条命令从 [编译配置](../xmake.config.lua) 读取模块开关，解析模块头文件、实现及测试，校验可构造独立参数环境的公开非模板调用片段，然后更新生成页和清单。
- `--check` 在临时目录重新解析，将页面与仓库逐项对照。函数缺少说明、缺页、内容过期和应删除的生成页会返回非零退出码。`--links` 只检查本地链接目标及跨页、页内的函数锚点，不要求编译。
- 需要重复调整排版时，可以先运行 `python3 benchmark/turbo-shape/doc-index.py /tmp/ts-doc.json`。随后给生成器传 `--index /tmp/ts-doc.json` 复用同一份完整索引。改动 C++ 后应重新解析。临时索引包含本机路径，不提交到源码库。

## 统计边界

扫描采用全部内核组件开启、Release、C++20。修改默认开关不会让相应组件的文档消失。目录根据现有源码层级生成。声明与实现按 Clang 符号标识合并，模板实例归回声明，重载各自计数。仅编译器隐式生成的方法、匿名 lambda、外部依赖和测试程序本身的函数不列作内核入口。源码没有说明某个前置条件时，先读实现或补充回归，再更新注释。

[算子索引](operators.md) 将每个公开重载的头文件、行号和函数名对照[执行清单](../../../benchmark/turbo-shape/operator-signatures.csv)。算子声明移动后，按[覆盖率复测命令](../../../benchmark/turbo-shape/README.md#逐项验证移植算子)更新执行清单，再生成文档。

真实调用展示已解析的表达式。声明片段展示参数与对象的组合方式。类型检查可以发现错误的接收对象、参数类型、访问权限和重载匹配问题。它不运行这些片段，也不证明数值精度、历史回滚或流形正确性。模板实例、私有接口及复杂操作的行为应结合[专项测试](../../../benchmark/turbo-shape/README.md)验证。
