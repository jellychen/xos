# 已持有实体上的偏移面误差证明

[接口](../../../components/turbo-shape/solid/held/proof.h) · [原版驱动](proof-face-reference.rs) · [内核驱动](../solid-proof-face-compare.cc) · [逐项比较](proof-face-compare.py)

`SampledOffset(net, base, distance, bound)` 为双三次多项式面保存同参数偏移定义。先把返回的支撑面放入 `Body::FromPatches`，再用 `HeldKernel::Hold` 持有经过拓扑和几何检查的实体。每次证明只读该实体和它的基面，不依赖当前线程的快速构造设置。

```cpp
const auto pending = body.UncheckedFaces();
const auto all = body.Prove();
const auto selected = body.Prove(std::array<std::uint64_t, 3>{5, 2, 5});
```

无参查询检查全部待证面。传入空列表得到空结果。忽略未知、重复和无待证标记的编号，按本地面编号递增返回。取消返回空可选值。完成证明不修改原面和原声明，重复调用仍会复核。没有待证面只表示没有记录这类构造，不能推出所有几何均已证明。

## 原版和本地的适用范围

固定 SolidCraft `2e34587e1c246dbce92b509ae07a7022344798c8` 的 `kernel-solidcore/src/{loopback,rigor}.rs` 调用 `solidcore_ops::Body::prove_unchecked`，其中偏移分支调用 `OffsetDefinition::prove_in_place`。NVIDIA SMLib 未发现相同的待证面列表和三态重放协议。此项直接核对 SolidCore。使用原版 `offset/construction/sheets.rs` 的 Bernstein 误差多项式，对每个双三次片检查正权、法向正则性和偏移方向，界定径向和切向误差。整片上界和四个子片中的最坏上界取较小值，再取所有片的最大值。声明范围内为 `PROVED`，仅在十倍声明范围内为 `CHECKED`，超过上限或无法证明为 `UNCHECKED`。

本地按同参数的正权夹持基面与双三次拟合面验证。基面结点横穿单个拟合片时不给出证明。未覆盖原版的程序倒圆、焊道、极点消因子或任意参数重映射。已有算子不会自动推断未记录的声明。刚体放置和等比缩放携带定义，非等比变换保留待证状态并返回 `UNCHECKED`。内存 `BodyRecord` 导出及重新导入保留定义。当前 `Store` 的 SCBREP05 只接受平面壳，含待证曲面的实体明确拒绝该格式。外部几何交换格式未做证明元数据往返。

## 参照验证

原版驱动在 SolidCore 的 3 × 3 × 3 实体上按原始面次序和参数方向安装 `sampled_sheet_surface`，本地驱动通过实际 `Body::FromPatches` 和 `HeldKernel::Hold` 建立闭合实体。301 组夹具各执行 5 次查询，涵盖全部、空、重复乱序、未知和部分选取，交替使用快速和认证线程。包括精确平移、法向偏差、切向偏差、局部曲率、非单位权、局部隆起、拟合面和基面不同结点、错误偏移方向与退化基面。

| 结果 | 数量 |
| --- | ---: |
| 逐行一致 | 1,505 |
| 返回的面判断 | 3,000 |
| 原界内通过 | 1,086 |
| 较宽界内通过 | 404 |
| 未证实 | 1,510 |

输出中面编号、三态结果和独立重算的误差上界 binary64 位模式逐项相同。不能计算上界时双方输出正无穷位模式。全量 SHA-256 为 `33d96a7067b5847e8b7bc2ccfd248b58335278de29d84b2dba7e40a0f58288fd`。本地额外自测取消、线程设置不变、输入别名、记录往返、变换、插结点、反向、取子片和历史回滚。原版使用调试库，本轮不作速度比较。

在项目根目录运行下列命令。`D` 为按固定版本构建 `solidcore-ops` 后的 `target/debug`，`LOCAL` 为本地测试可执行文件。

```sh
B=benchmark/turbo-shape
rustc --edition=2024 -L dependency="$D/deps" \
    --extern solidcore_ops="$D/libsolidcore_ops.rlib" \
    --extern solidcore_kernel="$(ls "$D"/deps/libsolidcore_kernel-*.rlib | head -1)" \
    "$B/solid/proof-face-reference.rs" -o "$TMPDIR/proof-face-rust"
python3 -B "$B/solid/proof-face-compare.py" "$TMPDIR/proof-face-rust" "$LOCAL"
```
