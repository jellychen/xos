# 运行时保护与失败记录

[入口](../../../components/turbo-shape/solid/runtime/runtime.h) · [C++ 驱动](../solid-runtime-failure-compare.cc) · [Rust 驱动](runtime-failure-reference.rs) · [构建与核对](runtime-failures.py) · [结果](results/release/runtime-failures.json)

## 已测范围

对照 [SolidCraft 2e34587e](https://github.com/tangency-labs/solidcraft/tree/2e34587e1c246dbce92b509ae07a7022344798c8) 后端的 9 项运行时入口。状态读写、失败码和异常保护属于应用适配层。SMLib 未找到同语义的运行时接口，这些观察仅计入 SolidCraft 对照。

- 串行 Release、TBB Release 及 ASan、UBSan 联合插桩回放均与原版逐字节一致。插桩覆盖保护调用、异常转换、停止令牌和工作上下文。这组状态回放没有测量建模算子耗时。
- 固定种子 274061，连续执行 100,000 次操作，24 种动作之间保留线程状态。逐行比较原版和本地的完整输出，包括异常文字、拒绝值、取消轮询数、几何策略和失败码各字段。
- 直接链接原版 `solidcore-ops`。对照脚本检查固定版本文件的 Git 对象 ID，从 Rust 后端提取被测方法，保留 `session::run_declining`、`session::set_thread_certify` 和原生失败记录。独立驱动仅保留参与测试的错误变体，传入已经格式化的底层错误文本，省略日志和未测试的后端入口。
- C++ 另核对线程隔离。子线程从独立的认证策略与空记录开始，不能读取或覆盖父线程的策略、待取代码与保留记录。

## 状态边界

`Runtime::Guarded` 把异常转换为带操作名的内部错误。普通失败不自动写入几何适配层的记录。支持拒绝的入口 `Runtime::GuardedRefusable` 保留调用方的原始拒绝值，取消时丢弃候选结果，同线程递归进入受保护操作会得到错误。

| 读取入口 | 记录来源 | 失效条件 |
| --- | --- | --- |
| `TakeFailureCode` | 受保护操作的拒绝或异常 | 读取后清空，后续操作失败可覆盖。原版后端实现中，成功和取消不会清掉尚未取走的代码 |
| `LastFailure`、`FailureCodeIn` | `RecordFailure` 记录的原始错误文字和稳定代码 | 后续适配层失败覆盖，或调用 `ClearFailures`。文字匹配要求原文非空且完整包含 |
| `FailureCodeFor` | `WithCode` 记住的单条译后错误，未匹配则回查原文 | 新关联、空关联或 `ClearFailures` 会替换旧关联。错误类型与文字都须相等 |

`CornerEdgesNotComputed` 只检查原版的稳定种类号 134。此测试未覆盖所有错误变体、全局失败回调及序列化。线程精度设置仅验证策略保存与切换。现有建模算子是否按该策略改变几何证明方式，仍需逐个接入和验证。

## 复测

按[项目说明](README.md)准备独立 Rust 源码、串行和 TBB 构建。令 `SC` 指向固定版本的 SolidCraft 根目录，`SUITE` 指向本目录，`OUT` 为临时输出目录。使用独立 Cargo 目标目录，确保每个依赖只有一个版本。

```bash
set -e
export CARGO_TARGET_DIR="$OUT/runtime-target"
CARGO_PROFILE_DEV_DEBUG=0 CARGO_INCREMENTAL=0 cargo build --locked \
    --manifest-path "$SC/solidcore/Cargo.toml" -p solidcore-ops
python3 -B "$SUITE/runtime-failures.py" --source "$SC" \
    --library "$CARGO_TARGET_DIR/debug/libsolidcore_ops.rlib" \
    --serial "$OUT/runtime-failure-serial" --tbb "$OUT/runtime-failure-tbb" \
    --save-reference "$OUT/runtime-native" --output "$OUT/runtime-failures.json"
```

两份本地程序均为目标 `ts-solid-runtime-failure-compare`。另加 `--sanitized` 可核对插桩版本。重放时用 `--reference "$OUT/runtime-native"` 取代 `--source`、`--library` 和 `--save-reference`，复用已编译的原版驱动。
