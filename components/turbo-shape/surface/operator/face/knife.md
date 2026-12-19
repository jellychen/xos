# 无限平面切割、自由切割与投影切割

## 用一点和法向切整个模型

```cpp
#include <surface/operator/face/knife.h>

using namespace XOS::TS::Surface::FaceOps;

const glm::dvec3 point{0, 0, 2};
const glm::dvec3 normal{0, 0, 1};
auto status = Knife::CutPlane(mesh, point, normal);
```

这个例子在模型空间用无限平面 `z = 2` 切割。内核直接计算平面方程，遍历所有和它相交的部件，包括被遮挡和彼此分离的部分。无需尺寸、相机、刀片网格或布尔模块。法向无需单位化，不能为零。可选的第五个参数为附加的平面距离容差，单位与模型一致。

| 第四个参数 | 编辑结果 |
| --- | --- |
| `KnifeSide::BOTH`（默认） | 在相交面上插入完整切线，保留两侧共用的顶点和边。闭合体保持闭合，开口曲面保留原边界。 |
| `KnifeSide::POSITIVE` | 在闭合实体上保留法向指向的一侧并封口，例中为 `z >= 2`。 |
| `KnifeSide::NEGATIVE` | 在闭合实体上保留另一侧并封口，例中为 `z <= 2`。 |

正负半体需要分别从原网格的快照计算。单侧模式会移除另一侧的整块独立实体。如果切面完全位于模型外，即使所选半空间为空，也保留输入。封口按轮廓方向和包含关系处理空腔、多个孔及孔中岛。带孔区域用额外连接边拆成简单面环，避免支持边。

| `PlaneCutStatus` | 调用方处理 |
| --- | --- |
| `CUT` | 已完成切割。调用方可以记录一次编辑。 |
| `UNCHANGED` | 无需操作。包括未命中、只相切、已有相同切线，或切割后没有可保留的实体。 |
| `INVALID_INPUT` | 检查参数和原网格。开口曲面只支持保留两侧。 |
| `UNSAFE_RESULT` | 无法构造所需的切口或流形连接，保留原网格。 |

只有 `CUT` 更新版本。`Knife::Bisect` 和兼容入口 `EdgeOps::OP::Cut(plane)` 只在实际提交时返回 `true`。需要区分未命中与失败时请调用 `CutPlane`。未命中会快速返回，不能用来代替原网格检查。

每个原顶点只作一次侧别分类，双精度计算平面常数并补偿远处定义点的抵消误差。重复切割考虑顶点写回时的舍入区间。近角点切割若产生不可用的极短边，会尝试复用容差内原有角点。发生歧义时可沿原有建模对角线拆分受影响面。封口时在新增的面内选择对角线以避开极薄三角形。插入对角线会改变后续剖分的顺序，因此只继续处理受影响的子面，周边顶点和角点属性保持不变。

## 贴面和投影路径

```cpp
bool cut = Knife::Cut(mesh, surfaceStroke);
bool outline = Knife::Project(mesh, wire, {0, 0, -1}, {.closed_ = true, .through_ = true});
bool perspective = Knife::ProjectFrom(mesh, wire, eye, {.closed_ = true});
```

路径使用模型空间的 `std::span<const glm::vec3>`，闭合时省略重复终点。自由切割的每一段沿曲面行进，跨折角时需给出折线与折角的交点。正交投影使用从观察者指向模型的平行射线。透视投影从 `eye` 向路径发射射线，排除观察点后方。默认仅切可见层，`through_` 打开时贯穿所有深度。该接口处理几何，交互吸附、角度约束和鼠标事件由上层负责。

相邻面共享分边顶点。重走路径会合并重复线段。孤立闭环用两条可见连接边接入原边界，悬空端点尝试合法连线。分边时在各自图表内插值角点 UV，封面的角点属性取自对应边界，面属性继承相邻侧壁。切割在独立写时复制版本中进行，维持半边拓扑和边界关系，更新已有法线缓存。需要排查退化或接触时，调用 `Doctor::Inspect`。

## 拖动预览

```cpp
#include <surface/operator/face/knife-preview.h>

using namespace XOS::TS::Surface::FaceOps;

KnifePreview preview(mesh);
auto candidate = preview.Bisect(point, normal);
if (candidate && preview.IsCurrent(mesh)) {
    mesh = *candidate;
}
```

在拖动开始时构造一次 `KnifePreview`。`Bisect`、`Cut`、`Project` 和 `ProjectFrom` 复用原网格的三角形与空间索引，每次从同一份网格生成独立结果。未生成切口时返回空指针。确认前用 `IsCurrent` 判断源网格及属性是否变化，变化后重新构造预览。

[对照、压力与计时记录](../../../../../benchmark/turbo-shape/README.md#切割和三角化) 包括无限平面、真实视口的正交和透视投影、交互式 Knife 以及仍有差异的用例。
