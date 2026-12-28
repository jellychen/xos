# 保留实体缓存的双向验证

`HeldBody::Store()` 与 `HeldKernel::Restore(stored)` 当前均为部分对齐。基线为 SolidCraft 提交 `2e34587e1c246dbce92b509ae07a7022344798c8` 中的 Loopback 形体缓存。SMLib 没有对应的应用缓存协议。具体输出见[本轮报告](results/release/stored-checks.json)。

```cpp
const auto body = HeldKernel::Hold(Box({2., 3., 4.}));
if (!body) {
    return false;
}
const auto stored = body->Store();
if (!stored) {
    return false;
}
const auto restored = HeldKernel::Restore(*stored);
return restored && restored->Native().Shell().IsClosedManifold();
```

## 互操作范围

- 交换字段是 `StoredBody::version_` 与 `bytes_`，分别为 `loopback (solidcraft-kernel 0.68.0)` 和未压缩的 `SCBREP05` 二进制。实体缓存在写出时去掉颜色、面来源、历史和显示数据。应用需要自行保留这些信息。缓存协议版本与本地内核版本分开。
- 原版恢复时沿用记录中的编号。原生串行化按首次出现分配编号，本地构造器的初始编号可能不同。传入 `StoredBody{version, bytes}` 时恢复记录中的编号。整项保留本地 `Store()` 的返回值还可以恢复本地顶点和边编号及放置公差。两份索引映射和放置公差属于本地附加数据，不进入原版字节流。读取时要求每份非空映射都是完整排列。
- 当前只支持单个闭合平面壳，允许孔环。要求直线边的参数域为 [0, 1]，线性修剪曲线，规范字段顺序及边、顶点首次出现顺序，面按正向排列，两个区域共用同一个壳，无线框。记录的整体公差固定为 2e-5。未覆盖曲面、曲边、独立缝线、多个壳、其他参数域或非规范排列。缓存无法表达时返回空值，调用方可保留原有的 `Export()` 和 `Import()` 记录路径。
- 解析限制为每条记录 256 MiB、每个集合 100 万项和总计 2,000 万个值。检查线端点、面环、方向、双侧使用关系、修剪及顶点引用后，再交给内核检查闭合、流形与几何有效性。无效、取消及不支持在本地均返回空值，未复制原版错误字符串和完整的错误分类。

## 样本和结果

1. Rust 对照驱动校验六个上游文件的 Git 对象 ID。它提取原版 `Loopback::store`、`restore`、记录检查和原生编解码入口，链接实际的 `solidcore-ops` 与 `solidcore-record`。外围应用对象只保留本测试需要的字段，使用空元数据适配器，省略嵌套持有、界面、异常转换等应用逻辑。
2. 两端分别创建 128 个位置和尺寸不同的盒体，尺寸使用二进制可精确表示的分数。Rust 写出的每条记录由 C++ 读回并重新写出，C++ 写出的每条记录由 Rust 读回并重新写出。两方向均逐字节保持接收的记录。两端独立建模时的面序、局部坐标系和初始编号可以不同，因此两组初始文件的摘要不同。双方还独立检查全部顶点坐标以及面、边计数。本地额外检查面积、体积、流形及局部索引和参数域，面积和体积容许差为 `1e-12 * max(1, abs(expected))`。
3. 每份本地程序对第一个盒体逐字节检查 11,487 种截断，并在每个字节位置翻转一位，总计 11,487 次单比特修改。截断必须全部失败。修改后仍被接受的记录必须通过几何和闭合流形复检。另测错误版本、文件头、尾部剩余字节、无效编号、NaN 放置公差、双贯穿孔、独立顶点公差、圆柱不支持和取消。Rust 对每条记录额外检查错误版本、截断和尾部字节。
4. 一个已确认的行为差异是把第一个盒体的一处顶点沿 X 方向移动 0.5，但保持边的直线端点不动。原版可写出并接收这条记录。本地拒绝不一致的端点，防止发布错误实体。
5. 已用串行及 oneTBB 两套完整 Release 内核复测，结果与全量 AddressSanitizer 加 UndefinedBehaviorSanitizer 构建一致。缓存编解码本身没有并行分支。检测版使用同一工具链对基础内核和驱动全部插桩。混用未插桩的基础库和插桩程序曾报告容器越界，统一插桩后，在未关掉容器检查的条件下未复现。macOS `leaks --atExit` 另测串行读取原版 128 个盒体的进程，报告 0 字节泄漏。本轮没有测速。

## 复测

将 `SC` 指向上述固定提交的完整源码，`SUITE` 指向本目录，`OUT` 指向临时输出目录。将 `benchmark/turbo-shape/solid-stored-compare.cc` 分别链接对应配置的完整本地内核，生成以下三个 C++ 程序。将 Rust 源码和构建产物保存在临时目录。

```bash
set -e
python3 -B "$SUITE/stored-checks.py" prepare "$SC" "$OUT/native"
export CARGO_TARGET_DIR="$OUT/target"
cargo build --locked --manifest-path "$SC/solidcore/Cargo.toml" \
    -p solidcore-ops -p solidcore-record
D="$CARGO_TARGET_DIR/debug"
CARGO_PKG_VERSION=0.68.0 rustc --edition=2024 "$OUT/native/main.rs" \
    -L dependency="$D/deps" \
    --extern solidcore_ops="$D/libsolidcore_ops.rlib" \
    --extern solidcore_record="$D/libsolidcore_record.rlib" \
    -o "$OUT/stored-native"
python3 -B "$SUITE/stored-checks.py" compare \
    --reference "$OUT/stored-native" --serial "$OUT/stored-compare-serial" \
    --tbb "$OUT/stored-compare-tbb" --sanitized "$OUT/stored-san" \
    --output "$OUT/stored-checks.json"
```
