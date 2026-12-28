# 任务取消与进度

[计数与停止](../../../components/turbo-shape/solid/runtime/cancel-token.h) · [嵌套任务](../../../components/turbo-shape/solid/runtime/stop.h) · [作用域](../../../components/turbo-shape/solid/runtime/work-scope.h) · [进度接口](../../../components/turbo-shape/solid/runtime/watch.h) · [集成测试](../solid-runtime-test.cc) · [C++ 对照](../solid-runtime-compare.cc) · [Rust 对照](runtime-reference.rs)

## 使用

```cpp
#include <solid/solid.h>

using namespace XOS::TS::Solid;

Geometry ReadPart(std::string_view bytes, const Stop& job, std::shared_ptr<Watch> progress) {
    const WorkScope task(job);
    const WorkScope observer(std::move(progress));
    return LoadGeometry(bytes, GeometryFormat::STEP);
}
```

界面线程持有同一个 `Stop` 的副本，调用 `job.Request()` 停止任务。工作线程在下一个检查点响应。STEP 取消返回 `ReadStatus::CANCELLED`，曲线、曲面、实体、网格及装配均为空。观察者可传空，回调在报告进度的线程执行。实现 `Watch` 时应保证回调线程安全且不抛异常。

```cpp
std::optional<std::vector<Body>> JoinParts(std::span<const Body> parts) {
    const auto budget = CancelToken::WithFuel(10000);
    const WorkScope limit(budget);
    return UnionAll(parts);
}
```

- `CancelToken` 的副本共享同一标志。默认令牌不计数。`AfterPolls(n)` 在第 n 次检查起停止，n 为 0 或 1 都在首次检查停止。`WithFuel(n)` 允许 n 次检查，再一次才报告耗尽。阈值在 64 位无符号上限饱和。读取 `Polls()`、`IsExplicitlyCancelled()` 和 `OutOfFuel()` 不增加计数。
- `a.Either(b)` 按原顺序轮询全部信号，重复出现的信号重复计数。前面的分量已停止，后面的分量仍计数。合并句柄的 `Cancel()`、`Reset()`、`Polls()` 只作用于首项。请在任务之间重置计数。
- 嵌套 `WorkScope(token)` 将内层操作令牌排在外层之前。嵌套 `WorkScope(job)` 按任务关系传播停止请求。同一任务复用信号，不同任务分别登记对共同子任务的弱引用。通过 `StopToken()` 取得当前任务的信号。外部发起停止应调用 `job.Request()`，这样已经登记的子任务也会收到请求。
- 使用 `WorkScope::Current()` 捕获上下文，在线程入口用 `WorkScope scope(context)` 安装。退出时恢复原环境，包括异常退出。`WorkScope scope(WorkContext{})` 暂时清空上下文。内核的 [ForRows](../../../components/turbo-shape/solid/execution.h) 自动传递上下文。带计数令牌的调用保持单线程检查顺序。

## 接入范围

| 工作 | 取消边界与返回值 |
| --- | --- |
| STEP 文件与内存 | 读取记录和逐项转换时可停止。文件读取在已知 STEP 格式时另查一次。进度的 `reading` 以正文的字节数计算，`converting` 以独立几何记录或根对象数计算 |
| `Boolean`、`UnionAll` 及对应的持有对象入口 | 在候选构建、分组、合并及返回时检查。取消返回空可选值。已验证的空交集或空差集返回有值的空数组 |
| `HeldKernel::ExtrudeSheet` 与 `SweptSheet::Triangulate` | 取消后放弃未完成的侧壁或网格。前者返回空可选值，后者返回 `MeshStatus::CANCELLED`，不保留半套渲染数据 |

单次系统读文件、单条复杂记录解析和某些内部几何求解必须先运行到下个检查点。其余算子尚未逐个接入。进度通知目前用于 STEP。现有建模接口的空可选值也可能表示几何失败。未对齐通用错误码、全部算子的检查位置或原版导入进度的逐条时序。

## 证据

- [10 万组原版回放](results/release/runtime.json)使用 [SolidCraft 2e34587e](https://github.com/tangency-labs/solidcraft/tree/2e34587e1c246dbce92b509ae07a7022344798c8) 的 `solidcore-kernel` 库、`solidcore-ops/src/cancel.rs`、`crates/smlib/src/stop.rs` 与 `kernel-api/src/watch.rs`。对照进程按原文编译这三个模块。产品不链接 Rust。固定种子 274061，每组 12 轮操作，输出 93 个字段。串行、oneTBB 与参考程序的完整输出逐字节一致。SMLib 未找到同功能运行时入口，这批只计入 SolidCraft 对照。
- 两种 Release 构建分别测试 10,000 次并发登记与停止。对双实体装配、129 条独立曲线、磁盘样本的每次轮询及回调逐一中断，共 305 个位置。对布尔、批量并集、整圆拉伸和三角化逐一中断，共 51 个位置。每次都检查失败结果，随后重做，核对重新编码的 STEP、体积、实体检查和输入快照。
- ASan 与 UBSan、Clang 21 的 TSan 分别对 166 个链接源文件和测试入口插桩，均通过 2,048 次并发登记及上述中断回归。ASan 与 UBSan 另重放 10 万组令牌。两种 Release 在 512 次登记下的 macOS leaks 检查均为 0 字节泄漏。系统提示受限进程只显示只读内存内容。
- [建模复验](results/release/operations-runtime.json)包含 2,200 组混合操作和 4,095 种非空倒角选边。两种本地构建的输出与[原存档](results/release/operations.json)的本地摘要一致。SMLib 这轮分 3 个进程执行，批量并集的部分末位数值仍会变化，保留原始统计。倒圆、圆形端口等既有差异见[建模记录](operations.md)。[拉伸片体](swept-sheet.md)的 10 万组对照和五个反例也已重放。
- [布尔计时](results/release/runtime-time.json)使用同一对照入口，比较接入前后两份串行 Release 静态库，均未安装令牌。每批 4,000 个操作，包含批量并集和二元并交差。两轮预热，交替顺序测八轮，核对完整输出。操作总耗时中位数由 93.584 变为 93.646 毫秒，约增加 0.07%。体积、面积与质心另按占用的单位立方体独立验算，最大归一化误差 7.22×10⁻¹⁶。未将这组波动计作性能提升。

## 复现

按[构建说明](README.md)准备串行和 oneTBB 的 `ts-solid-runtime-test`、`ts-solid-runtime-compare`，使用原版固定提交与已缓存的 Cargo 依赖。下列命令在本目录执行。`SERIAL` 和 `TBB` 是两套可执行文件目录。

```sh
export CARGO_TARGET_DIR="$OUT/runtime-cargo"
python3 -B runtime.py "$OUT/runtime-reference" --build "$SOLIDCRAFT" \
    --serial "$SERIAL/ts-solid-runtime-compare" --tbb "$TBB/ts-solid-runtime-compare" \
    --output "$OUT/runtime.json"
"$SERIAL/ts-solid-runtime-test" 10000
"$TBB/ts-solid-runtime-test" 10000
cmp "$OUT/runtime.json" results/release/runtime.json
```

若保留两套串行静态库，用相同参数分别编译 [solid-operation-compare.cc](../solid-operation-compare.cc)，再以这两个可执行文件为输入运行 [runtime-time.py](runtime-time.py)。

```sh
python3 -B runtime-time.py "$BEFORE" "$AFTER" "$OUT/runtime-time.json"
```
