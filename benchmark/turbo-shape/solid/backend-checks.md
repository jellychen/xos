# 后端记录和精确壳交换

[验证结果](results/release/backend-checks.json)对应 SolidCraft `2e34587e1c246dbce92b509ae07a7022344798c8` 的 `crates/kernel-api/src/lib.rs` 和 `crates/kernel-solidcore/src/backend/mod.rs`。这组接口描述应用如何选择和调用内核。几何算法的 SMLib 验收仍按各自的专项对照执行。

| 方法 | 本地实现和与原版的差异 |
| --- | --- |
| `Version` | 返回 `turbo-shape (solidcraft-kernel 0.68.0)`，原版返回 `solidcore (solidcraft-kernel 0.68.0)`。区分内核身份，版本号指向兼容基线 |
| `Supports` | 按原版的 38 个稳定名称查询。原版全为 Yes。本地 box 和 cylinder 为 Yes，33 组为 Some，torus、wedge、mesh_fit 为 No。这里表示有无对应的原生实体入口，未逐个证明该组所有算法一致 |
| `Import`、`Export` | 通过 `HeldKernel::Import` 和 `HeldBody::Export` 读写独立 `BodyRecord`，保留顶点公差和放置容差。拒绝空记录和离散网格导出 |
| `TakesExact` | 两边均为 false。路由优先使用记录，调用方仍可显式使用精确接口 |
| `ImportExact`、`ExportExact` | 接受含原生几何支撑和完整连接关系的单个闭合 `Boundary`，保留缝合顶点已有的误差范围。普通顶点按本地默认公差重建。需要逐顶点定制公差时使用记录路径 |

```cpp
const auto form = Backend::Import(record);
if (!form) {
    return false;
}
const auto exact = Backend::ExportExact(*form);
return exact && Backend::ImportExact(exact->geometry_).has_value();
```

## 对照范围

- 通过 Git 对象 ID 校验五个原版文件，提取实际 `Backend` 默认方法、`Solidcore` 适配器、`solid_record`、`exact_of`、`assemble` 和 `exact_exported`。Rust 直接链接原版 `solidcore-ops`、`solidcore-record`、`solidcore-step`。对照驱动仅保留已就绪的记录和网格标志，省略应用包装层的延迟计算、序列化、错误转换及历史映射。盒体提供了平面修剪曲线，独立装配未传入缺失曲线拟合器。
- 对 256 个原点和尺寸各异的盒体执行记录导入、记录导出、精确导出、精确重建和再次记录导出。逐行比较点边面计数及按坐标排序的全部顶点。坐标来自八分之一单位网格。原版另外检查其记录往返相等。本地另外检查闭合、来源不变及顶点容差。两边各拒绝 256 个含 NaN 的顶点记录、256 个越界面引用、一个空记录和离散网格的两种导出请求。原版破坏壳到面的引用，本地破坏环到面的引用。
- 本地另测圆柱的精确往返、真实切分的 `SplitRecord` 共享及错误来源的拒绝。调用方显式提供切分历史时，导出检查结果快照身份及来源索引范围。未支持任意操作的完整历史重编号、自由顺序松散边界的重装配、空腔、多壳、线框或缺失修剪曲线的重拟合。两端没有逐字节比对内存布局、曲面参数、边编号或全部面环顺序。
- 串行、Common oneTBB 和 AddressSanitizer 加 UndefinedBehaviorSanitizer 三组编译均复用串行基础内核。检测器覆盖本轮适配器与测试程序，不覆盖预编译静态库。版本和支持矩阵的差异单列在报告中，未计入几何签名失败数。

## 复测

将 `SC` 指向原版固定提交的源码，`SUITE` 指向本文档目录，`OUT` 指向独立临时目录。准备原生 Rust 对照程序时，使用同一个新建的 Cargo 输出目录以确保各依赖只有一个版本。

```bash
set -e
python3 -B "$SUITE/backend-checks.py" prepare "$SC" "$OUT/backend"
export CARGO_TARGET_DIR="$OUT/target"
cargo build --locked --manifest-path "$SC/solidcore/Cargo.toml" -p solidcore-step
D="$CARGO_TARGET_DIR/debug/deps"
CARGO_PKG_VERSION=0.68.0 rustc --edition=2024 "$OUT/backend/main.rs" \
    -L dependency="$D" \
    --extern solidcore_ops="$(find "$D" -name 'libsolidcore_ops-*.rlib' -print -quit)" \
    --extern solidcore_record="$(find "$D" -name 'libsolidcore_record-*.rlib' -print -quit)" \
    --extern solidcore_step="$CARGO_TARGET_DIR/debug/libsolidcore_step.rlib" \
    -o "$OUT/backend-native"
python3 -B "$SUITE/backend-checks.py" compare \
    --reference "$OUT/backend-native" --serial "$OUT/backend-local" \
    --tbb "$OUT/backend-tbb" --sanitized "$OUT/backend-san" \
    --output "$OUT/backend-checks.json"
```

本地测试程序使用 `solid-backend-compare.cc`。仅复核串行配置时可省略 `--tbb` 和 `--sanitized`。
