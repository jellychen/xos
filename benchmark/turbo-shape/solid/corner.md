# 平面实体的顶点倒角

[公开接口](../../../components/turbo-shape/solid/blend/vertex-chamfer.h) · [原版规划](corner-reference.rs) · [实体对照](../solid-corner-compare.cc) · [原始样例与摘要](results/release/corner.json)

`HeldKernel::ChamferVertices` 从同一原始实体拾取凸角。三条直边中，方向最接近世界 X 轴的边取第一个退距，剩余两条按 Y 轴选第二条，最后一条取第三个退距。可以指定多个顶点。调用失败返回空值，并保持输入和已有的历史映射不变。

```cpp
#include <solid/held/held-kernel.h>
#include <array>

using namespace XOS::TS::Solid;

auto CutCorners(const HeldBody& source, VertexChamferHistory& history) {
    const std::array tips{glm::dvec3(0., 0., 0.), glm::dvec3(8., 0., 0.)};
    return HeldKernel::ChamferVertices(source, tips, {1., 2., 3.}, &history);
}
```

[规划器](../../../components/turbo-shape/solid/blend/corner-cut.cc)仅返回退距、接触点和刀具等几何信息。它不会检查完整的材料干涉。实际编辑通过[实体倒角](../../../components/turbo-shape/solid/blend/vertex-chamfer.cc)一次构造共享接触点，保留原面的外环和孔环。某个切平面还经过远处材料时，另用有限四面体求交检查切除区域。重新检查闭壳、面积、体积和来源映射后才提交。曲面、曲边、非三边顶点、凹角、无法确认的干涉和有位移的接缝仍可能被拒绝。

## 规划对照

[SolidCraft 2e34587e](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-local/src/vertex_chamfer.rs) 的 `solidcore_local::vertex_chamfer::plan` 提供参考规划。两端对边使用相同的端点标号，按序输出顶点、三条边、三个接触点、切平面、四个刀具半空间、切除体积和新面面积。浮点数按二进制位比较，保留正负零。拒绝只比是否拒绝，不比较错误字符串。

[首轮记录](results/release/corner-before-sign.json)有 315 组不一致。GLM 的向量取负会改变部分零分量的符号。切平面和刀具改用逐分量取负后，串行、TBB 和原版的完整规划输出摘要一致。种子为 502917，覆盖轴对齐、随机旋转、45 度、斜切、三轴偏斜、倾斜、接近端点、重复拾取、过远、负值、零值、过长和共享边退距相遇的情况。

| 100,000 组输入 | 串行 | TBB |
| --- | ---: | ---: |
| 规划字段逐位相同 | 50,239 | 50,239 |
| 双方都拒绝 | 49,761 | 49,761 |
| 状态或字段不同 | 0 | 0 |

## SMLib 实体对照

未找到与拾取顶点并分配三个退距完全相同的 SMLib 原生入口。按 [SolidCraft 的操作顺序](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/vertex_chamfer.rs)从原版规划生成放大的四面体，调用 [NVIDIA SMLib 3fd5b954](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmMerge.cpp) 的 `SmMerge::ManifoldBoolean(SM_BO_DIFFERENCE)`。本地走公开入口。两端的算法路径和原始枚举顺序有差异，审计保留为部分实现。

在 12,000 个仿射长方体上切除 39,000 个角，每个实体一次选 1、2、3、4、6 或 8 个顶点。比较前只统一面顺序、环起点和顶点标签，禁止反转面环。SMLib 使用面向空域的面使用记录。独立检查每条有向边恰好出现一次、存在反向边、各点三价、欧拉数为 2、有限正体积和解析切除量。此处三价及欧拉数仅适用于这批样本。

| 指标 | 结果 |
| --- | ---: |
| 有向面环、顶点数、边数、面数一致 | 12,000 |
| 规范化后所有顶点坐标逐位一致 | 3 |
| 其余坐标在 1e-9 内 | 11,997 |
| 体积逐位一致，独立计数 | 2,039 |
| 未重排的整条实体记录逐位相同 | 0 |
| 最大坐标分量差 | 1.5632e-13 |
| 最大绝对体积差 | 9.4588e-11 |
| 相对解析切除量计算的剩余体积最大绝对误差，本地 | 5.4570e-12 |
| 相对解析切除量计算的剩余体积最大绝对误差，SMLib | 9.4588e-11 |

两次完整对照的输入、刀具和三路实体输出摘要一致，摘要排除耗时。两种本地构建的实体记录逐位相同。第二次的单实体耗时中位数是串行 29.666 微秒、TBB 31.375 微秒、SMLib 522.5005 微秒。SMLib 累加逐刀布尔时间，排除制刀、后置流形检查和质量属性计算。本地包含规划、成批裁剪、校验和历史。此数据仅用于定位开销，不能据此得出通用内核加速比。

[独立回归](../solid-corner-test.cc)在两种构建各执行 100,000 个随机实体。另查凹形外轮廓、孔洞、端点重合、重复和无效拾取、取消、历史不变、撤销后共享原壳和显示网格逐项还原。macOS `leaks` 在两种构建各 1,000 组上均报告零泄漏。串行全内核 ASan 和 UBSan 构建另跑了 100,000 组，没有报告错误。这些检查尚未覆盖任意曲面实体。

## 复现

在本目录运行。`SM` 和 `SMLIB` 指向固定版本的 SMLib 源目录及其静态库。`SC` 指向 SolidCraft，`CARGO_TARGET_DIR` 指向独立的 Rust 构建目录。`OUT` 指向[两种 xmake 构建的输出目录](README.md)。原库只链接到独立对照程序。本机 Rust 归档因临时空间不足中断，对照程序直接链接了相同编译产生的内核目标文件和原版 local 库。以下为有足够归档空间时的常规命令。

```sh
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$SM/inc" ../solid-corner-compare.cc "$SMLIB" -o "$TMPDIR/corner-ref"
(cd "$SC/solidcore" && cargo build --locked --release -p solidcore-local)
d="$CARGO_TARGET_DIR/release/deps"
rustc --edition 2024 -O -L dependency="$d" \
    --extern solidcore_local="$CARGO_TARGET_DIR/release/libsolidcore_local.rlib" \
    --extern solidcore_kernel="$(ls "$d"/libsolidcore_kernel-*.rlib | head -1)" \
    corner-reference.rs -o "$TMPDIR/plan-rs"
python3 -B corner.py "$TMPDIR/plan-rs" "$TMPDIR/corner-ref" \
    "$OUT/corner-serial" "$OUT/corner-tbb" \
    "$TMPDIR/corner.json" --plans 100000 --bodies 12000
"$OUT/corner-test-serial" 100000
"$OUT/corner-test-tbb" 100000
```
