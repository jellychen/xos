# 雕刻会话

使用 [Session](sculpter.h) 持有一份非空、已通过拓扑检查的 Surface 网格。`--turbo_shape_sculpter=n` 可关闭这个模块。笔刷与预设统一放在 [brushes](brushes/) 下。

```cpp
#include <sculpter/sculpter.h>

using namespace XOS::TS::Sculpter;

Session editor(mesh);
Brush brush(Tool::DRAW, 0.1);
brush.mirror_.x = true;
auto saved = editor.TakeSnapshot();
bool changed = editor.Apply(brush, Sample{{0.2, 0.1, 0.0}});
if (changed) {
    bool restored = editor.Rollback(saved);
}
```

`mesh` 为共享的半边网格。位置、半径、拖动距离和镜像原点均使用模型局部坐标。命中点可由调用者提供，也可用会话的射线拾取。没有命中、网格已被外部修改或候选无效时，检查操作返回值。

连续笔画先调用 `BeginStroke`，随后向 `Dab` 传入采样。`Preview` 返回独立 COW 版本。`EndStroke` 把整笔作为一个历史步骤提交，`CancelStroke` 丢弃预览。空闲状态下可调用 `Undo`、`Redo` 或 `Rollback`。默认保留 64 步自动历史，显式快照需由调用方持有。外部算子更换网格版本后应重建会话。

[预设和笔画回归](../../../benchmark/turbo-shape/sculpter-test.cc) 包含对称、密度细分和历史检查。已测的 Blender 笔画与千万面性能范围见[测试记录](../../../benchmark/turbo-shape/README.md)。

## 拾取和对称

`session.Raycast(origin, direction)` 返回可选的 [RayHit](ray-hit.h)。最近正向交点的 `point_`、单位法线 `normal_` 和距离 `distance_` 均按模型局部坐标给出。`face_` 属于当前显示的网格，笔画中属于预览。射线可从背面命中，法线方向仍按网格绕序计算。无命中、方向为零、非有限参数或会话过期时，结果为空。将世界空间射线先转换到模型空间。

```cpp
auto hit = session.Raycast({0, 0, 3}, {0, 0, -1});
if (hit) {
    Brush pen(Tool::DRAW, .12);
    pen.mirror_ = {true, true, true};
    pen.origin_ = {0, 0, 0};
    pen.invert_ = true;
    pen.strength_ = .08;
    bool changed = session.Apply(pen, Sample{hit->point_, hit->normal_});
}
```

`mirror_` 分别控制 X、Y、Z，反射平面经过 `origin_`。重叠区域按权重混合方向，以最大权重限制强度。平面上的点保留对应分量。`invert_` 在开始笔画时翻转一次有符号强度，负强度再反向会恢复正向。密度细分只插入新点。

## 遮罩和历史

`Tool::MASK` 在 `v:sculpt:mask` 里绘制 0 到 1 的权重，反向笔刷擦除权重。绘制遮罩本身始终可用。通过 `SetMaskMode` 在两笔之间切换，`GetMaskMode` 读取当前规则。

| 模式 | 可操作点 |
| --- | --- |
| `MaskMode::PROTECT` | 默认按 1 减去权重衰减，满权重受保护 |
| `MaskMode::DISABLED` | 全部点，保留已画权重 |
| `MaskMode::INSIDE` | 仅权重大于 0 的点 |
| `MaskMode::OUTSIDE` | 仅权重为 0 的点 |

`ClearMask()` 删除遮罩属性并保留当前规则。没有遮罩属性时按全零处理。绘制、清空和切换模式均可撤销。外部修改网格后应重建会话。

`SetHistoryLimit(n)` 立即调整撤销和重做合计容量，优先保留离当前版本最近的步骤，等距时优先撤销。`HistoryLimit()`、`UndoCount()`、`RedoCount()` 分别查询上限和两侧可用步数。上限为 0 时清空并关闭自动记录。之后仍可增大上限。已丢弃的步骤不会重新出现。`TakeSnapshot()` 的结果由调用者持有，不计入上限。`Rollback` 可恢复同一会话中的快照，保留版本的内存在最后一个持有者释放后回收。

## 动态细分

```cpp
Brush adaptive(Tool::DRAW, .08);
adaptive.dynamic_topology_ = true;
adaptive.detail_ = .012;
adaptive.mirror_.x = true;
bool changed = session.Apply(adaptive, sample);
```

每个笔印对笔刷及其对称副本范围内的长边细分一代，再按新顶点计算笔刷效果。长度阈值 `detail_` 为 0 时采用半径的四分之一。按边中点判定覆盖，保护边界和遮罩仍然生效。共享边只插入一个中点，相邻面按原绕序连接，角 UV 在各自图表中插值。无法安全构造面扇时，拒绝该笔印。动态细分和变形在同一笔提交，取消预览或撤销时一起恢复。`Tool::DENSITY` 可单独使用。这条路径只做局部细化，不做自动减面或体素重建。

## 连续笔画和体素重建

```cpp
using namespace XOS::TS::Sculpter;

Session session(mesh);
const auto original = session.TakeSnapshot();
Brush pen(Tool::DRAW, .125);
pen.strength_ = .04;
bool drawn = session.ApplyStroke(pen, samples, .25);
bool rebuilt = session.VoxelRemesh(.025f);
```

[ApplyStroke](sculpter.cc) 在模型空间按弧长布置笔印。上例的最大间距为笔刷半径的四分之一，压力、法线、拖动与旋转在相邻输入间插值。一次完整笔画占一个撤销步骤。每个有效笔印只检验受影响的局部面，整网自交检查由调用者按需运行 Doctor。锚定笔刷使用初始命中与最终位移，密度笔刷保留离散采样。需要每个事件独立显示预览时仍可用 BeginStroke、Dab、EndStroke。

[VoxelRemesh](voxel-remesh.cc) 需要 sculpter、voxels、convert 和 bvh 同时启用。参数为模型单位的体素边长。输入必须是通过 Doctor 的闭合实体。重建在私有网格上完成，使用窄带有符号距离、等值面四边形和新的空间索引。生成的表面再通过完整检查后才进入历史。首次提取失败时，检查体素面上的交替符号和体对角接触，最多进行四轮局部修正。仅调整距零面小于 0.6 个体素的活动采样，复用原有网格间距，再提取一次并重新执行 Doctor。会话失效、笔画进行中、网格坐标溢出或预计表面积超过 1600 万个体素截面时返回 false。

颜色与遮罩按最近源三角形的重心坐标插值，面组按面心投影继承。位移参考重置为新表面。原 UV 图表和任意自定义属性保留在旧版本。Undo、Redo 和 Rollback 可恢复包括旧属性在内的整个历史版本。小于采样间距的薄片、间隙和孤立组件可能消失，选择体素尺寸时应考虑最小特征。

[重建回归](../../../benchmark/turbo-shape/sculpter-voxel-test.cc) 核对体积、法线方向、闭合拓扑、蒙版、颜色、面组、后续笔画及撤销。与 Nomad 逐笔和逐模型对照仍需原始笔迹及导出样本。
