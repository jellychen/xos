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

`mesh` 为共享的半边网格。位置、半径、拖动距离和镜像原点均使用模型局部坐标。命中点由调用方提供。没有命中、网格已被外部修改或候选无效时，检查操作返回值。

连续笔画先调用 `BeginStroke`，随后向 `Dab` 传入采样。`Preview` 返回独立 COW 版本。`EndStroke` 把整笔作为一个历史步骤提交，`CancelStroke` 丢弃预览。空闲状态下可调用 `Undo`、`Redo` 或 `Rollback`。默认保留 64 步自动历史，显式快照需由调用方持有。外部算子更换网格版本后应重建会话。

[预设和笔画回归](../../../benchmark/turbo-shape/sculpter-test.cc) 包含对称、密度细分和历史检查。已测的 Blender 笔画与千万面性能范围见[测试记录](../../../benchmark/turbo-shape/README.md)。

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

[ApplyStroke](sculpter.cc) 在模型空间按弧长布置笔印。上例的最大间距为笔刷半径的四分之一，压力、法线、拖动与旋转在相邻输入间插值。一次完整笔画占一个撤销步骤，提交前执行 Doctor。锚定笔刷使用初始命中与最终位移，密度笔刷保留离散采样。需要每个事件独立显示预览时仍可用 BeginStroke、Dab、EndStroke。

[VoxelRemesh](voxel-remesh.cc) 需要 sculpter、voxels、convert 和 bvh 同时启用。参数为模型单位的体素边长。输入必须是通过 Doctor 的闭合实体。重建在私有网格上完成，使用窄带有符号距离、等值面四边形和新的空间索引。生成的表面再通过完整检查后才进入历史。首次提取失败时，检查体素面上的交替符号和体对角接触，最多进行四轮局部修正。仅调整距零面小于 0.6 个体素的活动采样，复用原有网格间距，再提取一次并重新执行 Doctor。会话失效、笔画进行中、网格坐标溢出或预计表面积超过 1600 万个体素截面时返回 false。

颜色与遮罩按最近源三角形的重心坐标插值，面组按面心投影继承。位移参考重置为新表面。原 UV 图表和任意自定义属性保留在旧版本。Undo、Redo 和 Rollback 可恢复包括旧属性在内的整个历史版本。小于采样间距的薄片、间隙和孤立组件可能消失，选择体素尺寸时应考虑最小特征。

[重建回归](../../../benchmark/turbo-shape/sculpter-voxel-test.cc) 核对体积、法线方向、闭合拓扑、蒙版、颜色、面组、后续笔画及撤销。与 Nomad 逐笔和逐模型对照仍需原始笔迹及导出样本。
