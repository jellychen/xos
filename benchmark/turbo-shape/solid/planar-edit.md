# 平面片体的建面、裁剪和偏移

[公开接口](../../../components/turbo-shape/solid/held/held-kernel.h) · [构建与加厚](../../../components/turbo-shape/solid/held/planar-edit.cc) · [延伸及取消裁剪](../../../components/turbo-shape/solid/held/planar-trim.cc) · [独立回归](../solid-planar-edit-test.cc) · [SMLib 对照程序](../solid-planar-edit-compare.cc) · [输入与核对脚本](planar-edit.py) · [对照数据](results/release/planar-edit.json)

## 调用

```cpp
#include <solid/solid.h>

using namespace XOS::TS::Solid;

std::optional<HeldBody> Plate(std::span<const PlacedSegment> boundary) {
    const auto sheet = HeldKernel::PlanarFaces(boundary);
    if (!sheet) {
        return {};
    }
    return HeldKernel::Thicken(*sheet, .5, true);
}
```

`PlanarSheet` 持有完整的有界曲线、支撑面、面环和 UV 曲线。它可以单独建面，生成渲染网格，并经加厚得到闭合实体。创建独立片体不需要临时封闭体。所有编辑返回独立候选，传入的 `PlanarHistory` 只在成功时更新，面和边的来源按输出拓扑顺序排列。

| 调用 | 已验证行为 | 限制 |
| --- | --- | --- |
| `HeldKernel::PlanarFaces` | 离散输入边排序，孔、岛和岛内孔，保留支撑与有理曲线 | 边界必须能唯一配对且共面 |
| `HeldKernel::ExtendEdges` | 单面外环直边按点外移，相邻直线求交，拒绝折返、塌陷及自交 | 单环、直边、正距离。没有直接 SMLib 对照结果 |
| `HeldKernel::Untrim` | 移除全部孔、按点去孔、恢复外框，单独提取或保留同片其他岛 | 默认移除全部孔。显式空点集只在恢复外框时有效。独立片体支持保留其余面，实体或选面返回提取的平面片体 |
| `HeldKernel::OffsetSurface` | 平面沿法向平移，零偏移可提取片体，支持多张分离的共面片 | 只接收同向且能保持环归属的独立面。接缝容差在入口检查，尚未实现跨支撑偏移和按容差缝合 |
| `HeldKernel::Thicken` | 从独立单面直边轮廓及其孔生成实体，支持单侧或对称厚度 | 曲边分支仅尝试已有封闭曲线挤出，曲边带孔和多岛加厚仍未覆盖 |

## 实现与对照

采用 [NVIDIA SMLib 3fd5b954](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src) 为参考，产品构建独立于原库。选边延伸对照 [SolidCraft 的 surfaces.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/surfaces.rs) 的 33 点拾取、5% 尺度加 1e-6 的可达距离与相邻直线交点公式。平行边无法连续连接时拒绝。

- `SmBrep::CreatePlanarFacesWith3DCurves` 构造的平面先建立自然参数域，再按输入曲线裁剪。恢复外框时根据该域生成四条参数线。实体平面没有这个独立建面记录，提取后按其原面局部参数范围处理。
- 单一片体去孔参照 `SmFace::DeleteInnerLoop` 的关联关系，移除孔及其独占边和顶点，保留外环、其他孔的曲线与 UV，不重新拟合支撑。多岛原位编辑重新检查环的嵌套和每条边的面归属，拒绝用填孔覆盖原岛。
- 偏移直接对照 `SmPlane::CreateOffsetSurface`，并用 `SmBrep::Transform` 平移原始裁剪。按原库顺序平移控制点，再以 1、10、100、1000 的角度倍率依次调用平面识别，首个成功分支生效。空间点平移与控制点重建分开核对。
- `PlanarSheet::VertexPoint` 根据最先建立共享顶点的端点取值。环可以改变起点或方向，顶点来源保持不变。历史中按参数域新建的边使用 `PlanarHistory::generated_`。

## 结果

768 组带缺角和双孔的平面输入，覆盖 12 种法向、倾斜与坐标轴组合，以及二进制精确尺寸和随机小数。每组执行建面、删一个孔、删全部孔、恢复外框、平行偏移五项操作。Python 将全部三维角点和拾取点按双精度位模式写入同一批输入，避免编译器把夹具中的乘加合并成不同坐标。

每行包含成功状态、四个支撑控制点、环数、各环点数和按方向排列的拓扑顶点。去掉耗时字段后，串行、oneTBB 和 SMLib 的 3,840 行原始数据摘要一致。该结论不涵盖全部曲线极值、UV、容差、历史或一般曲面。删单孔的原库端直接选取已知孔环，没有对照通用拾取过程。外框对照使用复制原支撑后调用 `SmBrep::CreateFaceFromSurface` 的组合路径。

两种 Release 构建各完成 100,000 组固定种子的平面随机编辑，核对面积、角点归属、各段 UV 及有向连通性。固定用例另含多层岛、孔内点、凹口塌陷、圆环、翻面、加厚实体的流形和体积，失败后保留原支撑和历史。原 [4,096 组平面回归](results/release/planar.json) 的两次输出均与已记录摘要一致。ASan 和 UBSan 执行 2,048 组独立随机编辑及全部原库输入的本地分支。macOS `leaks` 对 2,048 组 Release 测试报告 0 字节泄漏。

## 耗时

Apple Clang 17，C++20 Release。每轮分别取 768 次成功调用的中位数，预热一轮，再对[三轮测量](results/release/planar-edit-timing.json)取中位数。单位为微秒，计时排除输入和输出序列化。两端的拾取、对象构建和检查范围不同，不能据此推算内核整体加速比。

| 操作 | 本地串行 | SMLib |
| --- | ---: | ---: |
| 建面 | 5.334 | 135.500 |
| 按点删除一个孔 | 2.625 | 2.166 |
| 删除全部孔 | 1.667 | 4.083 |
| 恢复外框 | 2.458 | 4.000 |
| 平面偏移 | 5.667 | 7.792 |

上表保留了首次测量。随后减少了选孔时的临时折线分配，先做包含判断，按需计算最近投影。连续编号的边直接索引，小表在 16 个元素内顺序查找，超过后转为哈希索引。

[同批复测](results/release/planar-edit-optimization.json)对两个本地串行构建和原库预热一轮，交替顺序测五轮，每轮核对 3,840 条记录。表内为每轮中位数的中位数，单位为微秒，原始数据为纳秒。

| 操作 | 优化前 | 优化后 | SMLib |
| --- | ---: | ---: | ---: |
| 建面 | 7.041 | 5.542 | 145.375 |
| 按点删除一个孔 | 4.208 | 2.084 | 2.667 |
| 删除全部孔 | 2.250 | 1.542 | 4.500 |
| 恢复外框 | 3.875 | 2.792 | 4.542 |
| 平面偏移 | 8.333 | 6.000 | 10.188 |

[另一批五轮记录](results/release/planar-edit-load.json)中，单孔删除依次为 8.438、5.188、3.167 微秒。本地计入按点匹配，原库直接删除已选孔环。两批本地复测均有改善，与原库的耗时排序随负载变化。

## 复验

按照[独立构建说明](README.md)生成 `ts-solid-planar-edit-test` 和 `ts-solid-planar-edit-compare`。下面在本目录执行，`NV` 是固定版源码的 SMLib 根目录，`SMLIB` 为其静态库路径，`SERIAL` 和 `TBB` 为两个构建的可执行文件目录。

```sh
xcrun clang++ -std=c++20 -DNDEBUG -O3 -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$NV/inc" ../solid-planar-edit-compare.cc "$SMLIB" -o "$TMPDIR/reference-planar"
"$SERIAL/ts-solid-planar-edit-test" 100000
"$TBB/ts-solid-planar-edit-test" 100000
python3 -B planar-edit.py "$SERIAL/ts-solid-planar-edit-compare" "$TMPDIR/reference-planar" \
    "$TMPDIR/planar-edit.json" --other-native "$TBB/ts-solid-planar-edit-compare" \
    --timing "$TMPDIR/planar-edit-timing.json"
```
