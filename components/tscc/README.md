# TSCC 前端

独立 C++20 静态库。当前入口返回语法树和优化结果，尚未实现类型检查和 C++ 代码生成。

```cpp
#include "program/program.h"

XOS::TSCC::Program program;
const auto& file = program.Compile("demo.ts", "#define N 3\nconst x = N + 4;\n");
const auto* original = file.original_;
const auto* optimized = file.optimized_;
```

`Program` 持有源文件、节点池和临时存储。引用及指针在所属程序销毁时失效。每个并发任务使用独立实例。

## 编译过程

1. `preprocesser` 展开宏并记录原文映射。编译入口不加载外部包含文件。
2. `lexical` 扫描 UTF-8 源码。`parser` 按语法上下文解析，生成 `ast` 中的节点。
3. `program` 将节点和诊断映射回原文。展开文本中的 `pos_`、`start_`、`end_` 使用 UTF-16 单位。`file.Locate(node.origin_)` 将原始字节偏移转换为从零开始的行号和 UTF-16 列号。
4. 若无语法诊断，依次执行 `opt` 中的优化。默认只折叠部分安全整数表达式。无改动时共用原树。传入空的第三参数 `{}` 可禁用优化。

## JavaScript 和 JSDoc

JavaScript 与 TypeScript 共用语法树和识别器。解析 JavaScript 时，`sp-documentation.cc` 在词法单元之间读取 JSDoc 标签，`sp-doc-type.cc` 使用临时内存池扫描类型，再将位置换算为文件内的 UTF-16 偏移。临时词法单元在注释解析结束后释放，生成的节点由程序节点池持有。

- `sp-doc-annotation.cc` 将类型注解附加到变量、赋值、函数和表达式。变量声明中的局部注解优先于整条语句的注解。
- `sp-doc-alias.cc` 处理类型别名以及对象和数组属性。例如 `items[].meta.label` 只有在声明了中间字段 `meta` 时才挂在该字段下。
- `sp-doc-template.cc` 和 `sp-doc-signature.cc` 处理泛型约束、默认值和参数。重载与回调分别由 `sp-doc-overload.cc` 和 `sp-doc-callback.cc` 构建。

## 语法错误恢复

解析器参考 [TypeScript 7.0.2 官方解析器](https://github.com/microsoft/typescript-go/blob/typescript/v7.0.2/internal/parser/parser.go) 的列表恢复和缺失节点规则，在 C++20 中独立实现。运行时只使用本模块的词法单元和节点池。

- `sp-delimited-list.cc` 用位集合记录嵌套列表。缺少分隔符时保留下一个合法元素。遇到非法词法单元时，`sp-recover-list.cc` 检查外层列表是否能接管，无法接管时才跳过该词法单元。
- 缺失标识符等语法成分会生成零宽节点。诊断使用独立的范围，可能指向下一个真实词法单元。排查差异时需要同时检查诊断位置与节点位置。
- `sp-check-token.cc` 将扫描错误关联到相应节点。`sp-flow.cc` 在绑定时向父节点传播子树错误标志。比较原始树时使用绑定前的观察回调，避免把绑定阶段产生的标志算进解析结果。

## 修改语法和常量

- 在 `compiler/grammar/terminals.tsv` 维护终结符和固定拼写，顺序对应 SyntaxKind 编号。解析器直接比较 Kind。
- 在 `compiler/grammar/typescript.bnf` 维护产生式、节点编号和字段。生成器输出普通 C++ 源文件。上下文相关规则由 `compiler/parser` 下的识别器处理。
- 通用诊断及文件后缀放在 `compiler/compiler-strings.h`。预处理文本、指令组合、扩展名分别放在 `pp-strings.h`、`pp-spelling.h`、`pp-extensions.h`。原子拼写表位于 `pp-atom.cc`。

以下命令从仓库根目录执行。生成文件已随源码提供。更新语法时需要 clang-format，可通过环境变量 `CLANG_FORMAT` 指定路径。

```sh
python3 components/tscc/compiler/grammar/generate.py
python3 components/tscc/compiler/grammar/generate.py --check
```

仅更新 Unicode 数据时运行 `node components/tscc/compiler/grammar/unicode.mjs`。数据版本取决于 Node.js 的 Unicode 版本。

## 对照测试和性能测试

```sh
npm ci --prefix benchmark/tscc
python3 benchmark/run-clean.py --tscc_only=y -- sh -c 'xmake run tscc-test && xmake run tscc-storage'
```

测试端固定使用 TypeScript 7.0.2。对照范围包括词法单元、AST 遍历顺序、节点类型、标志、位置、子节点数量和部分诊断。测试未覆盖全部语法、错误恢复、JSDoc 和复杂宏的来源映射。

## 识别器约定

每个源码非终结符对应一个 `parser/sp-*.cc` 实现或一个可内联的运算符谓词头文件。函数的 Doxygen 注释给出 BNF，`ε` 表示不消费输入。先读公共前缀的规则在注释中说明后续识别器的入口。AST 的文档节点、恢复节点和转换产生的节点只有元数据，不作为源码产生式。

限定名、数组和索引类型、成员访问和二元表达式通过循环累积左操作数。赋值和幂运算在消费运算符之后解析右操作数。语法生成器计算可空集合，再检查不消费任何终结符就能到达的规则是否成环。新增源码规则需要添加同名识别器，执行生成命令同步 BNF 注释，再运行以下检查。

```sh
python3 benchmark/tscc/grammar_test.py
python3 components/tscc/compiler/grammar/generate.py --check
```

## 官方语料对照

使用临时检出的 Microsoft TypeScript 7.0.2 源码，以及该版本锁定的 TypeScript 子模块。测试辅助程序放在临时 Go 模块内编译，以便直接调用官方测试拆分器、解析器和绑定器。需要 Go 1.26 或更新版本。TSCC 静态库不链接 Go。

```sh
work=$(mktemp -d)
git clone --depth 1 --branch typescript/v7.0.2 https://github.com/microsoft/typescript-go.git "$work/official"
git -C "$work/official" submodule update --init --depth 1 _submodules/TypeScript
mkdir "$work/official/tscccompare"
cp benchmark/tscc/official_test.go "$work/official/tscccompare/"
export TSCC_RUNNER="$work/compare.test"
export TSCC_REPORT="$work/ast.csv"
(cd "$work/official" && go test -c -o "$TSCC_RUNNER" ./tscccompare)
python3 benchmark/run-clean.py --tscc_only=y -- xmake run tscc-official
```

`tscc-official` 遍历两份源码中的 compiler 和 conformance 目录，以及 BenchmarkParse 的样本。每个虚拟文件单独解析，区别于编译整个项目并检查类型。测试逐节点比较优化前 AST 的先序序列、子节点数、Kind、UTF-16 的 pos、start、end、全部节点标志，并比较解析诊断的编号和范围。该序列可以还原有序树，不包含 tsc 所有节点专属字段。结果中的 `result` 对应绑定后的官方 AST，`unbound_result` 对应刚解析完成的官方 AST。JSON 配置等辅助文件标记为 `auxiliary`。`expected_diagnostics` 记录官方解析诊断数量。`Parser::Parse` 生成原始树，`Parser::Bind` 原地更新绑定标志。任一阶段有差异或执行错误时，写完 CSV 后返回非零状态。

在同一份检出目录运行官方性能基准的单次冒烟测试。只选择包含 Benchmark 的包，当前平台支持的测试由 Go 构建约束决定。

```sh
(cd "$work/official" && go test -run '^$' -bench . -benchtime=1x -benchmem -count=1 $(rg -l '^func Benchmark' internal -g '*_test.go' | sed 's|/[^/]*$||; s|^|./|' | sort -u))
```
