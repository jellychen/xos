# Surface 修改器栈

[ModifierStack](modifier-stack.h) 按顺序在 COW 快照上求值，回调接收可修改的候选网格。返回 `false` 会终止本次求值。使用 `--turbo_shape_modifier=n` 可在构建时关闭修改器栈，其他 Surface 算子仍可使用。

```cpp
#include <surface/modifier/modifier-stack.h>
#include <surface/operator/deformation/op.h>

using namespace XOS::TS::Surface;

ModifierStack stack(true);
stack.Append([](auto& work) { return DeformationOps::OP(work).MirrorX(); });
auto original = mesh->MakeSnapshot();
auto preview = stack.Preview(*mesh);
if (preview && stack.Apply(*mesh)) {
    auto committed = mesh->MakeSnapshot();
    *mesh = *original;
    *mesh = *committed;
}
```

示例中的 `mesh` 是 `std::shared_ptr<Mesh>`。传入 `true` 要求输入和每个中间结果均为非空闭合流形。默认允许具有简单边界的曲面。桥接从开放边界开始，可以使用默认栈，同时把 [BridgeOptions](../operator/edge/bridge-options.h) 的 `require_closed_` 设为 `true` 约束桥接后的结果。

- `Append` 返回从零开始的位置。`Insert`、`Replace`、`Remove`、`Move`、`MoveUp` 和 `MoveDown` 都按当前位置操作。删除和重排后位置会变化。`Move(from, to)` 中的 `to` 是移动后的最终位置。
- `SetEnabled` 和 `IsEnabled` 管理单项开关。`Count` 包含停用项。`IsEmpty` 和 `Clear` 用于检查和清空栈。
- 插入、替换、移动和开关会清掉受影响的后缀缓存。源网格属性或几何发生变化时会重新求值。回调优先按值捕获参数。借用的外部数据变化时由调用者执行 `Invalidate(first)`。
- `Preview` 返回可独立修改的版本。栈在输入和连接发生变化时验证半边拓扑。仅修改坐标或属性会沿用已有连接关系。需要检查几何时，对预览结果调用 `Doctor::Inspect`。`Apply` 复用中间结果，成功后一次性发布并清空栈。失败保留原网格和栈配置。回调抛出的异常向调用方传播。
- 使用单一拥有线程，回调只改传入的工作版本。回调在外部产生的副作用无法自动回滚。需要保留可编辑历史时，在应用前复制栈并保存网格快照。替换活动版本后重新取得属性句柄。

[顺序、失效和回滚测试](../../../../benchmark/turbo-shape/modifier-stack-test.cc) 与 [几何相交测试](../../../../benchmark/turbo-shape/surface-intersections-test.cc) 分别验证预览和提交。

## 移植算子的提交与回撤

- [整模镜像](../operator/deformation/op-mirror.cc) 的 `MirrorX()`、`MirrorY()`、`MirrorZ()` 以及行列式为负的 [Transform](../operator/deformation/op-transform.cc) 会反转面环和边界环，保留原有外壳朝向。原半边 `h` 的角点属性移到反射前的 `NextHalfedge(h)`。需要对应旧角点时，在操作前保存快照。提交后重新取得属性句柄。
- [提取面](../operator/face/op-extract.cc) 需要绑定当前网格的 `OPExtractContext`。成功调用 `Extract` 后，重合的副本只存在于会话内。首次成功调用 `SetOffset` 时，提取的面才进入活动网格。`SetOffset` 的参数是相对原始位置的绝对位移。零位移、非有限位移或过期会话返回 `false`。调用方可对移动后的面单独查询自交。
- [面中心拆分](../operator/face/op-center-split.cc) 的 `CenterSplit` 按原始面环计算中心，分别插值顶点和角点的 UV、颜色。单面和整网拆分都在候选版本上完成。凹面中心落在不可见区域而使三角扇相交时，整次操作失败。用同一网格创建 [OPCenterSplitContext](../operator/face/op-center-split-context.h) 后，`SetOffset` 接收相对初始中心沿原面法线的有符号距离。拖动只更新中心坐标和已有法线缓存。距离不变、非有限或中心已被其他操作改写时，返回 `false`。
- [边倒角](../operator/chamfer/e/patch-builder.cc) 在一条直边中途收口时，保留原分段点，在相邻面上分别偏移，并补一个端面。如果分段点还接有共面对角线，伸向保留侧的对角线保留原端点，伸向切除侧的对角线改接到新倒角边。组面结束前不回收已删除的槽位。镜像模式在接缝两侧一起计算倒角，再从通过检查的整模恢复控制侧。
- 调用方可显式选择 [TryCommit](../mesh.cc) 进行严格的几何验收。固定拓扑的拖动不扫描关联面或全局接触。闭合实体可在确认前检查 `Doctor::Inspect(*work).IsClean()`，允许开口时改用 `IsCleanSurface()`。

[有序布尔与孔口选区](../boolean/README.md) 支持多输入运算、结果预览、接缝选区和属性传递。

## 多轴镜像编辑

[Mirror](mirror.h) 支持 X、Y、Z 的任意组合，选择一个、两个或三个轴分别生成最多 2、4、8 份几何。模型坐标中的 `origin_` 决定各镜像平面的位置。以 X 为例，镜像面是 `x = origin_.x`。同一个接缝顶点只保留一个句柄，相邻面共用一条边，在两条或三条镜像面的交线上也逐轴复用。UV 可以在共用顶点两侧保留各自的角点值。

```cpp
#include <surface/modifier/mirror.h>
#include <surface/modifier/modifier-stack.h>

using namespace XOS::TS::Surface;

Mirror mirror;
mirror.axes_ = {true, true, false};
mirror.clipping_ = true;
mirror.require_closed_ = true;

ModifierStack stack;
auto stage = stack.Append(mirror);
auto preview = stack.Preview(cage);

mirror.clipping_ = false;
bool updated = stack.Replace(stage, mirror);
```

这里的 `cage` 是只包含一个象限、沿两个镜像面开口的 `Mesh`。默认栈允许这样的控制网格。`require_closed_` 要求所有镜像拼完后闭合。原网格本身闭合时，即使该参数关闭，结果也必须闭合。关掉所有轴会保留原几何。栈按值保存参数，改变开关后要用 `Replace` 更新对应阶段。

### 跨中缝内插和挤出

只传入控制网格一侧的选面。下例的 `selection` 是控制面句柄数组，选区位于顶面。操作更新控制网格，返回独立的完整镜像。原选中面的句柄继续指向移动后的面。

```cpp
mirror.clipping_ = true;
auto branch = cage.MakeSnapshot();
if (auto inset = mirror.Inset(*branch, selection, 0.125)) {
    if (auto raised = mirror.Extrude(*branch, selection, Point(0, 0, 0.5))) {
        cage = *branch;
        preview = raised;
    }
}
```

- `Inset` 默认跳过开放边界，在接缝处沿原边界滑动端点，避免在中间多出一道内插带。第四个参数设为 `true` 对应打开 Boundary，开放边也会产生内插带。该选项独立于 Clipping。
- `Extrude` 接受模型空间位移。打开 Clipping 后，两端处于同一镜像平面容差内的选区边界不生成侧墙。关闭时控制面可以独立拉出侧墙。求值时剔除接缝内墙，防止两侧共用边出现第三个面。
- `Edit(cage, vertices, targets)` 用逐点绝对坐标提交平移、旋转或缩放后的顶点。拖动预览时保存开始版本，每帧从它创建快照，防止上一帧夹到平面的点意外锁死。只需要计算约束坐标时使用 `ClipPosition(start, target)`。
- `clipping_` 默认关闭。打开时，变换开始就在 `merge_distance_` 以内的分量锁在镜像面。其他点尝试越过该面时停在面上。其余分量仍可自由移动。关闭后允许移离中缝，依然检查镜像求值的几何合法性。直接调用网格的底层 `SetPosition` 不会触发修改器交互约束。
- `merge_distance_` 默认 0.001。求值时比较原点和反射副本的间距，严格小于阈值时合并。距离为零的同位点仍共用句柄。该阈值和单平面 `Symmetry::weld_distance_` 的定义不同。已有精确接缝边时，若焊接会吞掉与它相邻的内部采样点，当前轴会把有效半径收紧到该点距离以下。这能保留窄倒角的分段，也会影响同轴上其他接近阈值的点。此时拖动回退到完整求值。
- 对横跨镜像面的控制网格，在对应轴开启 `bisect_`，例如 `mirror.bisect_ = mirror.axes_`。默认保留正侧，`flip_` 在对应轴上改为保留负侧。切割使用[无限平面](../operator/face/knife.md)。未开剖切的轴需要控制点位于同一侧。已经有封面的半体会在求值时去掉拼接面。跨缝编辑使用沿接缝开放的控制面，适合只编辑一侧并反复求值。
- `Preview` 保持原控制网格。`Apply` 把镜像结果写回。编辑、预览和应用都在候选版本上检查，失败不替换控制网格或属性。仅一点相触、异常扇区、退化及穿插都不能提交。当前支持模型空间轴和可平移的中心，未接入外部对象的旋转坐标系。

[Blender 镜像编辑回归](../../../../benchmark/turbo-shape/README.md#多轴镜像和控制网格编辑) 分别比较控制网格和求值网格。Clipping 参照 [Blender 变换约束](https://github.com/blender/blender/blob/v5.1.2/source/blender/editors/transform/transform_convert.cc#L1049-L1103)，挤出参照[边界处理](https://github.com/blender/blender/blob/v5.1.2/source/blender/editors/mesh/editmesh_extrude.cc#L40-L90)，内插参照[区域边界](https://github.com/blender/blender/blob/v5.1.2/source/blender/bmesh/operators/bmo_inset.cc#L626-L684)。

### 普通算子接入镜像

[MirrorEditor](mirror-editor.h) 绑定一个由调用方持有的 `std::shared_ptr<Mesh>` 变量。这个变量必须比编辑器活得久。每个编辑器各自保存镜像设置，原来的 `VertexOps::OP`、`EdgeOps::OP`、`FaceOps::OP` 等入口仍按原流程执行。构造时省略配置、调用 `SetMirror(std::nullopt)` 或关闭三个轴，都会直接调用原算子。仅关闭 `clipping_` 时仍会生成镜像。

下面对沿 X 轴镜像平面开口的半体做两次连续操作。先保留快照，整组成功后才交给调用方更新历史。顶面选区 `faces` 的控制面句柄可在内插后继续用于挤出。

```cpp
#include <surface/modifier/mirror-editor.h>

using namespace XOS::TS::Surface;

MirrorEditor editor(mesh);
Mirror mirror;
mirror.axes_ = {true, false, false};
mirror.clipping_ = true;
mirror.require_closed_ = true;
editor.SetMirror(mirror);

auto before = mesh->MakeSnapshot();
if (!editor.Inset(faces, 0.125f) || !editor.Extrude(faces, 0.25f)) {
    *mesh = *before;
}
auto display = editor.Preview();
editor.SetMirror(std::nullopt);
```

| 编辑需求 | 对应入口 | 镜像开启时的处理 |
| --- | --- | --- |
| 点、边、面变换，沿边滑动，平面化 | `Transform`、`Drift`、`Planarization`、`Positions` | 保留原连接，只对移动点施加 Clipping。点变换使用去重后的选区，直接传点时要求句柄互异 |
| 区域内插、挤出 | `Inset`、`Extrude` | 共用边不重复造墙。按距离挤出时，每个连通选区使用自己的平均法线。指定统一平移向量时使用 `Mirror::Extrude` |
| 控制侧拓扑变化 | `CenterSplit`、`Connect`、`Dissolve`、`Collapse`、三类 `Delete`、`Triangulate`、`RingCut`、`CoplanarSubdivision`、`Control` | 在独立控制版本上操作一次，完成反射后再检查流形和实体闭合性 |
| 需要接缝两侧邻接关系 | `Bevel`、`CatmullClark`、`Smoothing`、`Joined` | 扩展选区，接缝共用点和边只处理一次，在完整几何上运行算子，再恢复控制侧并重新验证 |

自定义回调仅编辑传入的独立版本。镜像开启时，`Positions` 拒绝拓扑变化。`Control` 适合切割或其他由调用方指定新元素位置的操作。`Joined` 的回调要对扩展后的整组选区作对称操作，恢复时以原控制侧为准。原控制跨越镜像面且启用 Bisect 时，`Joined` 会拒绝丢弃另一侧的原数据，此时可以用 `Control` 编辑原控制。重新生成拓扑后需重新获取选区和属性句柄。关闭镜像时三个回调直接收到原指针和原选区，遵循传入算子自己的提交与失败约定。

```cpp
bool ok = editor.Control([](auto& control) {
    return FaceOps::Knife::Bisect(*control, {0, 0, 0}, {0, 1, 0});
});
```

上述切割示例另需包含 `<surface/operator/face/knife.h>`。已有算子清单中还包含查询、统计和选择管理等入口，接入这三个回调不代表所有重载都做过逐项镜像对照。

### 连续拖动顶点

可在按下鼠标时调用一次 `PrepareTransform()`。拖动过程中反复向 `PreviewTransform(vertices, matrix)` 传入相对于未修改控制网格的绝对矩阵。松开时用最终矩阵调用一次 `Transform(vertices, matrix)`，取消时只需调用 `FinishTransform()`。预览返回的是独立的完整显示网格，失败时返回空指针，控制网格及其历史不变。

预计算会在拖动期间保留原控制和各轴的空间索引、顶点对应表。它适合不需要剖切或去盖的单侧控制网格。未准备、准备返回 `false`、控制版本或属性发生变化、点进入或脱离焊接范围时，仍可直接预览，按需重新完整求值。正常提交和变更镜像设置会释放索引。完全没有位移时，`Preview()` 可复用对应版本的显示网格。

## 平面对称

[Symmetry](symmetry.h) 保留原半壳，生成反向绕序的副本。平面方程为单位化后的法向量与位置的点积等于 `offset_`。容差 `weld_distance_` 使用模型长度单位。位于容差带内的边界点投影到平面，中缝共用顶点和边。默认要求输出通过 [Doctor](../doctor/README.md) 的闭合、退化、自交、壳方向和体积检查。允许开放布片时显式设置 `require_closed_ = false`，剩余边界必须组成简单闭环。

```cpp
#include <surface/modifier/modifier-stack.h>
#include <surface/modifier/symmetry.h>
#include <surface/operator/face/weighted-subdivision.h>

using namespace XOS::TS::Surface;

ModifierStack stack;
stack.Append(Symmetry{.normal_ = {0, 0, 1}, .weld_distance_ = 1e-6, .flip_u_ = true});
stack.Append([](auto& work) {
    return FaceOps::WeightedSubdivision::Apply(*work, {.levels_ = 2, .require_closed_ = true});
});
auto preview = stack.Preview(cage);
```

这里 `cage` 为单侧的 `Mesh`，开口沿 Z 等于零的平面。栈允许输入开口，两个修改器都要求输出闭合。所有离开平面的点须在同一侧。跨平面输入需要先剖切。只有一点接触的镜像、面内焊接、重合面和反向实体会被拒绝。远离平面的完整闭壳会产生一对分离部件。

- 用 `SymmetryMap map` 和 `auto result = mirror.Preview(cage, &map)` 可读取[对应表](symmetry-map.h)。`vertices_` 与 `faces_` 按原槽位索引，焊接点映回自身。`reversed_` 按原半边索引，镜像边方向反转。要按相同几何角点传递选区，用 `map.Corner(cage, h)`。下一次拓扑修改后需更新对应关系。
- `mirror.Apply(cage, &map)` 一次发布，失败保留原网格和传入的映射。需要历史和旧角点查询时在应用前保存 `cage.MakeSnapshot()`。
- 复制自定义标签、材质、折痕和面角属性。顶点与面法线按已有列重算，雕刻基准位置随平面反射。默认保留纹理值，`flip_u_` 和 `flip_v_` 分别对副本取 1 减原值。只有顶点 UV 且中缝两侧数值不同时，自动补对应角点层。任意自定义向量列只按值复制。

## 实体加厚

[Solidify](../operator/deformation/solidify.h) 可以单独使用，也可以直接传给 `ModifierStack::Append`。开放曲面会沿每条边界生成四边面，闭合曲面会生成反向内壁。已有孔洞沿各自的边界贯通。默认使用角度加权顶点法线，开启 `even_thickness_` 后按相邻面平面做最小二乘拟合。在约束不能同时满足的角点，厚度是拟合值。位移倍率超过 `max_miter_` 时拒绝整次操作，默认上限为 8。

```cpp
#include <surface/operator/deformation/solidify.h>

using namespace XOS::TS::Surface::DeformationOps;

Solidify shell{.front_ = 0.05f, .back_ = 0.125f, .even_thickness_ = true};
SolidifyMap map;
auto preview = shell.Preview(*mesh, &map);
```

- 两侧距离使用模型单位，取非负值，至少一侧大于零。`Apply(*mesh, &map)` 直接提交。拒绝时保留输入和上一次成功的映射。成功后重新获取属性句柄。
- 正面沿用原句柄，`back_vertices_` 和 `back_faces_` 按原来的槽位索引，已删元素的对应句柄无效。`walls_` 按边界顺序记录原空半边和新侧面。背面角点属性按目标点复制，边属性按反向边复制。侧壁继承邻接面的材质属性，每圈根据弧长单独展开至单位方形。有顶点 UV 时生成对应面角层，已有接缝保留。无 UV 时不创建纹理属性。
- 兼容入口 `OP::Substantialize` 仍只接收有边界的网格，负距离按零处理。创建成功后可用 [TrySetOffsets](../operator/deformation/op-substantialize-context.h) 同时更新正反距离。每次都从初始位置重新计算。失败保留上一次合法状态。回撤或外部编辑改变版本后，旧会话不能覆盖新版本。
- 加厚保留正反两层及围壁的连接关系。连续调整厚度时只更新受影响的坐标和已有法线属性。很小的厚度可能在写入浮点坐标后使两层重合，过大的厚度可能产生穿插。需要打印时应独立验收预览结果。详见[算子复测](../../../../benchmark/turbo-shape/operator-retest/README.md)。

## 几何阵列

[MeshArray](mesh-array.h) 直接生成可编辑的 Surface 网格。线性阵列可以用固定距离，也可以按控制网格的包围盒尺寸重复。以下示例的输入 `tile` 是左右两圈边界能准确拼接的带孔平板，沿 X 轴拼接成一排，再封成带有四个通孔的实体。

```cpp
#include <surface/modifier/mesh-array.h>
#include <surface/modifier/modifier-stack.h>
#include <surface/operator/deformation/solidify.h>

using namespace XOS::TS::Surface;

MeshArray row;
row.count_ = 4;
row.relative_offset_.x = 1;
row.merge_ = true;
row.require_closed_ = false;
row.uv_offset_.x = 0.25;

ModifierStack stack;
stack.Append(row);
stack.Append(DeformationOps::Solidify{.front_ = .125f, .back_ = .125f, .even_thickness_ = true});
auto preview = stack.Preview(tile);
```

环形阵列使用 `MeshArray::Radial(12, {0, 0, 0}, {0, 0, 1})`。输入网格已位于所需半径，副本绕指定直线排列。要拼成闭环，先准备两端截面匹配的开口扇段，再同时打开 `merge_` 与 `merge_ends_`。两个互相垂直的线性阵列可组成矩形网格。

- `count_` 包括原件。第 i 个成员绕 `center_` 和 `axis_` 旋转 `i * angle_` 弧度，再在模型空间平移 i 个步长。步长是 `offset_` 加上 `relative_offset_` 与原始包围盒尺寸的分量乘积。所有位置均从原件直接计算。沿转轴添加平移可生成螺旋分布。
- `merge_distance_` 使用模型单位。只匹配相邻成员仍开放的边界，闭环时最后一份还会匹配原件。共享位置和边属性沿用较早的成员，两侧角点独立。没有匹配时保留分离部件。多解焊接、接触、重合面、反向边和自交不能提交。实体相接需要另行布尔合并。缺省要求成品闭合，开放片需明确关闭 `require_closed_`。
- `uv_offset_` 是每份副本在已有纹理层上的偏移。焊接时将顶点纹理补充到角点，防止接缝串值。自定义字段原值复制，雕刻基准位置执行同一刚体变换，已有顶点和面法线缓存重新计算。
- `ArrayMap map` 配合 `row.Preview(tile, &map)` 或 `row.Apply(tile, &map)` 可追踪[原始槽位到各副本](array-copy.h)的顶点、半边和面。第 0 份沿用原句柄。失败时原网格和传入的对应表保持不变。需要限制输出规模时设置 `max_faces_`。省略映射可复用单份副本的工作缓冲区。
