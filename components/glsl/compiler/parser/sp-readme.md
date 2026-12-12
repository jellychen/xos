# GLSL / ESSL 语法分析器

生产库目标是 `glsl-parser`。唯一的解析器包装头文件是 `parser-cxxwrap.h`，其中的 `GLSL::Parser` 接收预处理文本与配置好的 `GLSL::LexicalAnalyzer`，也可以读取同一文本对应的 token 数组。读取树时按需包含 `../ast/ir-nodes.h`。下一次 `Parse()` 会使先前借出的节点失效。预处理文本应一直存活到节点文本读取结束。不同线程各自使用一个解析器和词法分析器。

```cpp
GLSL::Preprocessor preprocessor;
preprocessor.SetGlslangCompatibility().SetEscapedOutputStrings().SetSeparatedOutputPragmas();

GLSL::LexicalAnalyzer lexer;
lexer.SetVersion(110);
GLSL::Parser parser;

if (preprocessor.Process(shader_source)) {
    const auto* root = parser.Parse(preprocessor.GetSource(), lexer);
    if (root != nullptr) {
        // 通过 IrAggregate::GetChild() 遍历翻译单元。
    }
}
```

传入实际 shader 阶段，并让预处理器和词法分析器使用相同的初始语言家族和版本。保留的 `#version` 会更新词法配置。`SetEscapedOutputStrings()` 为二次词法读取转义扩展字符串中的引号、反斜线和控制字节。`SetSeparatedOutputPragmas()` 保留 pragma 参数之间的 token 边界。需要参考预处理器的原始文本格式时，可以关闭这两个选项。

符号、常量、运算符和控制流使用 `compiler/ast` 的节点。聚合节点的 `IrSyntaxKind` 保留函数原型、布局、声明和初始化列表等源码构造。`span_` 指向预处理文本的物理字节范围，`location_` 跟踪常见 `#line` 指令指定的逻辑位置。`GetDirectives()` 可查看保留的预处理指令。`GetError()` 提供首次解析错误。

各非终结符在独立的 `sp-*.cc` 中实现。多个二元优先级层合并为一张绑定强度表，循环处理同级左结合运算，递归只进入更高的优先级。赋值和条件表达式有单独的右结合规则。解析器最多保留两个显著 token 的前瞻，数组构造器和声明共用已读的类型前缀，无需回退扫描。版本固定的上游 Bison 文法保存在 `syntax.y`，生产构建不运行 Bison，也不链接 glslang。

`Parser` 重复使用分页内存池。节点、常量组件、数组维度和结构体字段数组共用同一组页。向量和矩阵折叠在有界的栈缓冲区上计算，结果只占用实际组件数所需的内存池空间。重置时只析构有所有权的载荷，然后复用整页。聚合子节点使用链表尾部指针追加。长标识符、长字符串字面量和部分扩展的元数据仍可能触发普通堆分配。

常量数组和结构体按成员顺序展开到一段连续内存池空间。多组件字段和下标访问共享原来的组件段，单组件结果保留独立存储供后续原地折叠。解析器从构造器或花括号初始值推断省略的数组长度，同时保留原始声明的源范围。`parser-tests` 同时记录 256 个常量结构体构造的首次解析耗时和复用耗时。

```sh
xmake build parser-tests
xmake run parser-tests
xmake parser-differential
xmake parser-differential --target=vulkan1.2
xmake parser-shadertoy --compare-interfaces --archive=.cache/shadertoy/shaders21k.zip
```

差分测试使用固定版本 glslang。对参考前端接受的着色器，核对本项目能否构造树，并比较可执行节点中的运算符、类型形状、数组各维长度、采样器种类、参数方向、接口块成员访问、常量值、调用和控制流。带初始值的 uniform 另行比较声明的默认值，读取该 uniform 仍是普通符号引用。

`parser-differential` 同时验证用户声明的输入、输出、uniform、buffer 和 shared，即使这些符号未被使用。接口投影包含存储及内存限定符、位置、组件、绑定、图像格式、字段顺序，以及接口块和直接成员的有效布局。已覆盖 `gl_FragCoord` 的坐标约定和 `gl_FragDepth` 的深度限制。报告分别保留函数体和接口的差异及未覆盖项。其他内建接口重声明、缓冲区引用的接口投影和特化维度仍有未覆盖项。未覆盖节点、本地拒绝和投影差异均使任务失败。报告单列参考前端拒绝和崩溃的输入。

使用 `--target` 可重跑同一套语料并分别记录普通源码、OpenGL SPIR-V、Vulkan 1.0 至 1.4 的结果。目标配置影响预处理宏、词法关键字和解析内置量。对比范围是各目标下的前端 AST。

差分概要保留在 JSON 中，逐例明细以 `.jsonl.gz` 保存，性能基准可直接读取。

缓冲区布局在构造声明类型时计算，普通数组尺寸与字段类型继续共用内存池。几何输入、细分控制输出及网格输出若先于阶段布局出现，会在布局解析后更新同一份数组形状。细分输入尺寸使用参考资源配置中的 `gl_MaxPatchVertices = 32`。

Shadertoy 测试使用相同的 ESSL 300 片元宿主编译每个 pass，包括共享的 `Common` 源码和输入纹理类型。支持 Shadertoy API JSONL、[Shaders21k ZIP](https://github.com/mbaradad/shaders21k/blob/main/scripts/download/download_shader_codes.sh) 和 [Reinder Nijhoff 的源码备份](https://github.com/reindernijhoff/shadertoy/tree/2def3ce132b4f5d9590e9eee0c17bd37a011835c)。源码备份的着色器 ID 和各 pass 的输入类型来自 README，其他归档使用 API 兼容的元数据。默认归档是 [2024-07 公开快照](https://github.com/Vipitis/shadertoys-dataset/tree/main/data/raw_test)，放在 `.cache/shadertoy/2024-07.jsonl`。快照与各自的源码许可由原作者维护。

归档中的 Image pass 如果自带 `#version` 和 `main`，并且没有 Common 源码或通道输入，就会按原字节作为独立片元着色器比对。报告用 `source_format: standalone` 标记这些输入。

也可以直接传入 [Vipitis 的固定公开归档](https://codeload.github.com/Vipitis/shadertoys-dataset/tar.gz/7a5d34083b03501a4d42238bbe65183b0b531f00)。校验归档后，测试程序读取其中 143 份标注数据，从每条记录还原共享源码和各 pass 的通道配置。报告附带归档文件名及原始记录行号。相同着色器 ID 在不同月份的记录按各自版本保留。

如果归档记录明确提供空 Image 源码和空通道列表，而 Common 定义了 `mainImage`，则使用该 Common 源码运行 Image pass。报告记录入口函数来自 Common。源字段缺失或缺少入口定义的记录继续标为宿主输入未还原。

设置 `SHADERTOY_KEY` 后，可以从官方 API 下载其索引中可访问的着色器。重新运行会继续下载归档中缺少的项目。归档与报告保留在本地。

```sh
python3 benchmark/sp-shadertoy-fetch.py .cache/shadertoy/api.jsonl
xmake parser-shadertoy --archive=.cache/shadertoy/api.jsonl --compare-expression-precision
```

`--source 3dcodeverse` 从固定快照下载原始 `shader.json`，保留多 pass 源码和通道配置。`--prefix` 可选择一个或多个两字符目录，`--limit` 可限制单次新增的程序数。省略这两个参数会遍历整个 Shadertoy 子目录。`--jobs` 可并行等待响应，`--interval` 控制相邻下载的启动间隔，归档仍按索引顺序写入。下载中断后，使用同一归档路径即可续跑。 [3DCodeVerse 固定快照](https://huggingface.co/datasets/3dcodeverse/3dcodeverse-2m/tree/e9a260e6491abad36c70a3447a70f6e1f9a433f2)

如果快照缺少 `shader.json`，元数据明确标为单 pass 的记录可从 `code.glsl` 恢复。差分报告保留源码路径，并单列缺少完整源码或通道元数据的程序及 pass。无法还原的输入会使差分检查失败，已还原的 pass 继续比对。

可用 `--shader-id` 重复指定需要补查的程序，并通过 `--revision` 指定另一个固定快照。各快照分别归档，报告记录来源提交。

```sh
python3 benchmark/sp-shadertoy-fetch.py .cache/shadertoy/3dcodeverse-e9a260e.jsonl \
    --source 3dcodeverse --prefix lc --limit 96
xmake parser-shadertoy --archive=.cache/shadertoy/3dcodeverse-e9a260e.jsonl \
    --compare-expression-precision
```
