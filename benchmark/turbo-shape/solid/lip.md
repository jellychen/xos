# 环边凸缘

[接口](../../../components/turbo-shape/solid/held/held-kernel.h) · [逐件对照](results/release/lip.csv) · [本地驱动](../solid-lip-compare.cc) · [原版驱动](lip-smlib.cc) · [比较程序](lip-check.py)

`HeldKernel::RaiseBand` 在带一个开口的平面上沿外环或孔边凸起一圈。当前支持直线与圆弧的部分组合。返回独立的闭合实体。成功时历史包含保留面、修改后的环面、两圈侧壁的源边和顶面的来源。失败时保持输入和传入的历史不变。

```cpp
#include "solid/held/held-kernel.h"

using namespace XOS::TS::Solid;

auto RaisedRim() {
    const auto tube = HeldKernel::Hold(Tube(20., 16., 20.)).value();
    FaceEditHistory origins;
    return HeldKernel::RaiseBand(tube, {18., 0., 20.}, 6., 4., false, &origins);
}
```

示例沿半径 16 的内圈向外扩 6，再升高 4。原外圈半径为 20，越过的 2 个单位形成朝下的悬挑底面。宽度等于环宽时拒绝，局部交叉或偏移曲线自交也拒绝。

## 参照范围

几何构造依据 SolidCraft 固定提交 `2e34587e` 的 [lip.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/feature-plastic/src/lip.rs) 和 [contour.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/feature-sheet-metal/src/flat/contour.rs)。根据法向、宽度和模型尺度确定光滑转折，用相邻偏移支撑的交点重新裁剪尖角。保留完整越界时的底面方向。没有执行整套 Rust 凸缘操作的逐位对照。

NVIDIA SMLib `3fd5b954` 没有对应的凸缘入口。原版驱动分别构造底座和凸缘，通过 `CreateBox` 或 `CreateCylinder`、`SM_BO_DIFFERENCE`、`SM_BO_UNION` 取得同形参照体。原版单次圆环原语与合并调用曾超时，保留上述可重放的分步构造。原版和本地使用不同的组装方法。

| 验收项 | 结果 |
| --- | --- |
| 方管与圆管、上下端、内外圈、常规宽度与悬挑、六种半径 | 96 组均取得闭壳，焊接后每条三角边恰有一条反向边 |
| 对照原版的最大面积相对差 | 1.461 × 10⁻⁹ |
| 对照原版的最大体积相对差 | 2.257 × 10⁻¹² |
| 顶点、棱、面计数 | 96 组均不同。方管原版 24/36/15，本地 28/44/19。圆管原版 6/9/6，本地 14/22/11 |
| 独立检查 | 正体积、解析面积与体积、残余面朝向、历史逐面来源、旋转平移后的圆管、直线和圆弧锐角的裁剪位置 |
| 失败检查 | 24 个整件拒绝，覆盖取消、无孔面、错误拾取、宽高非法、偏心孔相切与穿越、整圈重合及其邻域。另查弧端反向 |

本地按用途保留墙面及圆柱半圈接缝，原版合并处理会改变分面。任意多孔面、椭圆边、多壳与混合自由曲面没有完成对照。这里只把闭壳和质量属性记为已检查，未认定拓扑一致。

## 重放

下列命令从本文档所在目录执行。令 `SM` 指向原版 SMLib 源目录，`ARCHIVE` 指向独立编译的静态库，`BIN` 指向 xmake 构建结果。

```sh
work=$(mktemp -d)
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -I "$SM/inc" -w \
  lip-smlib.cc "$ARCHIVE" -o "$work/native"
python3 -B lip-check.py "$BIN/ts-solid-lip-compare" "$work/native" --csv "$work/lip.csv"
cmp "$work/lip.csv" results/release/lip.csv
```
