# STEP 导入检查与字节缓存

本页对应 SolidCraft `2e34587e1c246dbce92b509ae07a7022344798c8` 的两个应用接口。SMLib 没有对应的应用缓存或任务句柄。原版只参与测试。

| 接口 | 本轮验证内容 |
| --- | --- |
| `ImportCheckRun::Issues`、`Wait`、`IsRunning` | 默认空句柄、待执行、取消请求、正常完成、取消完成、完成后取消、拷贝共享和重复取结果 |
| `ImportStore::Identity`、`Read`、`Write` | 标识、缺失或不合法的键、空内容、二进制内容、大小写十六进制键、跨实现双向读取 |

[原版与本地回放结果](results/release/import-checks.json)记录了 10,000 个键、4,097 组任务状态、两个方向各 128 个缓存条目和 4,096 个独立解码样本。检查原版与本地输出时逐行比对字段，完整比对后才记录摘要。

## 接入

```cpp
const auto geometry = LoadGeometry(source, GeometryFormat::STEP);
const auto checks = ImportCheckRun::Start(geometry);
const auto issues = checks.Wait();
if (issues && issues->empty() && geometry) {
    const ImportStore store(cacheDirectory, "project-step-text-v1");
    const bool stored = store.Write(store.Key(source), source);
    return stored;
}
return false;
```

示例刻意使用独立的文本格式标识。调用方可保存自己编解码的转换结果，每种不兼容的编码应使用不同的标识。应用应使用专用可信缓存目录。缓存写入失败时仍可以使用已经验证的几何数据。

串行构建的 `Start` 在调用线程执行。并行构建在工作线程上执行，创建线程失败时回到调用线程。已有任务队列可调用 `Prepare` 获取句柄和一次性任务，只有任务有效时才入队。丢弃未执行的任务会使等待方得到停止结果。最后一个句柄离开时请求协作停止。

| 状态 | `IsRunning()` | `Issues()` | `Wait()` |
| --- | --- | --- | --- |
| 无检查任务 | 否 | 空列表 | 空列表 |
| 运行中，含尚未处理的取消请求 | 是 | 空指针 | 等待结束 |
| 成功完成 | 否 | 共享列表 | 同一份共享列表 |
| 已停止 | 否 | 空列表 | 空指针 |

## 验证边界

- 原版对照程序按 Git 对象 ID 检验六个 Rust 源文件，提取原生 `ImportChecks::running_for_tests`、共享和完成逻辑、三个任务接口、`StepStore`、读写和淘汰实现以及 `store::key`。对照程序用整数代表诊断内容，省略未激活的几何证明观察器，用临时文件替代外层原子写入钩子，将膨胀上限设为 64 MiB。任务对照只覆盖状态和共享行为。
- C++ 额外检查实际 STEP 立方体读写、局部 `Body::Check`、失效实体与装配、引用次数、源文档销毁、八个等待读者、外层取消、队列放弃、符号链接、损坏或截断、尾随数据、容量淘汰、500 条上限和四个句柄并发覆盖同一键。未保留原始 STEP 实体编号的 `Geometry` 无法恢复 `item_`。诊断文案、自动修复和完整的 SolidCraft `StepImport` 二进制对象解码均未作等价声明。
- `Key` 使用 `SCSTEPI4`、原始输入字节、身份、可选实体下标、修复开关及当前线程精度。标识由调用方提供。外层设计文件缓存规范化时间戳的另一套键不适用于此接口。
- 缓存直接交换 RFC 1951 数据流。C++ 写入时使用固定前缀码和无压缩块，读取也接受动态前缀码。压缩字节序列与文件占用可能不同。C++ 将压缩和展开长度均限制在 64 MiB，拒绝尾随字节，返回写入状态，仅在替换成功后淘汰专用目录的 `.step-import`，不会清理应用设计缓存 `.sc`。与原版混合目录、容量边界和损坏输入的行为可能不同。
- 三个构建分别验证串行适配器、Common oneTBB 适配器、AddressSanitizer 与 UndefinedBehaviorSanitizer 下的串行适配器。三者共用已编译的串行几何内核静态库。消毒器只覆盖本轮编译的导入适配器、压缩解码器和测试驱动。未测量速度提升。

## 复测

将 `SC` 指向上述版本的 SolidCraft 根目录，`SUITE` 指向本文档目录，`OUT` 指向临时工作目录。Rust 对照程序只依赖轻量缓存相关包。C++ 测试目标为 `ts-solid-import-compare`。按各配置分别生成测试程序后执行以下命令。

```bash
set -e
python3 -B "$SUITE/import-checks.py" prepare "$SC" "$OUT/reference"
cargo build --manifest-path "$OUT/reference/Cargo.toml" --target-dir "$OUT/target"
python3 -B "$SUITE/import-checks.py" compare \
    --reference "$OUT/target/debug/import-replay" \
    --serial "$OUT/compare" --tbb "$OUT/compare-tbb" --sanitized "$OUT/compare-san" \
    --output "$OUT/import-checks.json"
```

只复核串行构建时，可省略 `--tbb` 和 `--sanitized`。
