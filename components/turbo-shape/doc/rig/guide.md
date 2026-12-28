# 网格骨骼动画编辑

[Rig 入口](../../rig/rig.h) · [会话接口](../../rig/session.h) · [压力测试和性能](testing.md) · [Blender 对照](blender.md) · [长期设计](design.md)

`XOS::TS::Rig::Session` 管理一张闭合 `Soup`、一套父子骨架和一段动作。改模型时优先保留已经绘制的权重、动作和姿态修正。每次提交都检查静置模型和当前姿态，失败后 `Preview()` 仍指向上次通过检查的网格。调用者应先判断返回值，避免把上一帧误当成请求的结果。

## 根据编辑选择入口

| 操作 | 使用方式 | 哪些数据保持有效 |
| --- | --- | --- |
| 移动点、雕刻、平滑 | `SetPositions(positions)` | 顶点顺序不变，保留全部权重和 UV，更新已有法线层 |
| 修改 UV 或颜色 | `UpdateRest(mesh)` | 核对顶点数与各面有序索引，新网格提供要使用的属性 |
| 三角化 | `Triangulate()` | 保留逻辑顶点，逐个原面复制角点 UV |
| 细分一级 | `Subdivide()` | 使用原生 Catmull–Clark 的面点、边点和原顶点系数，传递权重、修正量和颜色。UV 走原生细分通道 |
| 在 Surface 上编辑 | `OpenSurface` → 操作 → `CommitSurface` | 原顶点和挤出的复制点携带来源，切边按比例插值。支持的来源通道见下文 |
| 算子已给出点、边、面来源，或重新排列了顶点 | `VertexMap` → `Remap(mesh, map)` | 依照每个新顶点的来源重新排列或插值，包括当前没有激活的修正量 |
| 重建后没有原索引 | `Project(mesh, limits)` | 在原静置表面上投射，满足距离、法线和歧义条件才转移 |
| 只想调整特定弯曲角度的轮廓 | `SetCorrective(bone, points, radius)` | 保持静置点和权重，使用驱动骨骼的局部旋转控制形状 |

只有重新调用 `Bind` 才会重置当前会话的动作和历史。绑定前可另存 `TakeSnapshot()`。直接编辑位置时，调用者负责保证第 i 个点仍代表原来的第 i 个逻辑顶点。即使点数相同，只要重排过索引就应使用来源映射。

## 建骨、绑定与播放

以下函数接受网格局部坐标中沿 +Y 延伸的肢体。关节高度为 1，长度共 2。骨头、骨尾及网格使用同一个局部坐标系。每根骨骼的数组下标是骨骼 ID，父骨排在子骨之前，旋转使用弧度。

```cpp
#include "rig/rig.h"

#include <array>
#include <numbers>

bool Bend(XOS::TS::Rig::Session& rig, const XOS::TS::Soup& mesh) {
    using namespace XOS::TS::Rig;

    const std::array<Bone, 2> bones{{
        {"Upper"},
        {"Lower", {0, 1, 0}, {0, 2, 0}, 0},
    }};
    Pose bend;
    bend.rotation_.z = std::numbers::pi / 2;
    return rig.Bind(mesh, bones) && rig.KeyPose(1, 1, {}) &&
           rig.KeyPose(1, 25, bend) && rig.SetFrame(13);
}
```

- 省略权重时，单骨骼为刚性绑定，多骨骼用骨热扩散初始化。使用[参考端的距离与热源规则](https://github.com/blender/blender/blob/main/source/blender/editors/armature/meshlaplacian.cc#L440-L499)和[面积加权的拉普拉斯构造](https://github.com/blender/blender/blob/main/source/blender/editors/armature/meshlaplacian.cc#L219-L262)。每次绑定只分解一次稀疏系统，分骨求解，归一化后保存。不可解或缺少权重支持时返回失败。
- 使用 `Bind(mesh, bones, rows)` 导入手工权重。`rows` 是每顶点一个 `Weights` 的数组，组内用 `{bone, weight}`。权重必须有限且在 [0, 1] 内，每行总和大于零，骨骼 ID 不可重复。行内可超过四根骨。
- `SetPose` 临时摆姿，`KeyPose` 写入或替换指定时刻的整根骨骼变换，`DeleteKey` 删除关键帧。`SetFrame` 按关键帧采样局部变换，覆盖临时姿态。默认使用线性插值和 XYZ 欧拉角。支持小数帧、跳帧和逆向采样。`Bake()` 返回当前已验证结果的独立副本。
- `Bones()` 读取骨架，`GetPose(bone)` 读取当前局部姿态，返回的视图和指针只借用到下一次编辑。`GetKeys(bone)` 持有一条独立的只读轨道，后续改键时仅复制被编辑的轨道。
- `SetCorrective` 输入当前姿态下希望得到的完整点位，修正角半径不超过当前驱动骨与静置方向的旋转差。每根骨可保留一个修正，再次提交会重新拟合。`ClearCorrective` 单独移除该修正。

## 扭转、旋转和播放

前臂扭转时，用 `rig.SetSkinning(Skinning::DUAL_QUATERNION)` 启用双四元数混合，检查成功后再刷新显示。默认的 `Skinning::LINEAR` 保持原有动画行为。模式随快照、撤销和重做保存。双四元数模式对每根骨骼提取刚体变换，遇到非均匀缩放或剪切时按极分解提取伸缩量，在静置关节周围单独混合。单骨影响直接应用原始矩阵。它能减轻扭转处的塌陷，不能保证体积恒定。相邻骨之间相对旋转跨过 180° 时，最短弧方向可能切换。

`Pose::quaternion_` 非空时优先于 `rotation_`。区间任一端使用四元数就按最短弧做球面插值。需要连续旋转多圈时，两端都用 XYZ 欧拉角。从四元数姿态改回欧拉角时，先清空 `quaternion_` 再赋值。每个区间采用左键的 `interpolation_`，可选 `LINEAR`、`STEP` 或端点速度为零的三次 `SMOOTH`。平移、旋转和缩放共用该时序。

```cpp
#include "rig/rig.h"

bool Twist(XOS::TS::Rig::Session& rig) {
    using namespace XOS::TS::Rig;

    Pose start, finish;
    start.interpolation_ = Interpolation::SMOOTH;
    finish.quaternion_ = glm::angleAxis(glm::radians(90.0), glm::dvec3(0, 1, 0));
    if (!rig.BeginEdit()) {
        return false;
    }
    if (!rig.SetSkinning(Skinning::DUAL_QUATERNION) ||
        !rig.KeyPose(1, 1, start) || !rig.KeyPose(1, 25, finish) ||
        !rig.SetFrame(13) || !rig.EndEdit()) {
        rig.CancelEdit();
        return false;
    }
    return true;
}
```

循环播放时可调用 `rig.SetPlaybackCache(64 * 1024 * 1024)`，用 64 MiB 预算保存通过检查的网格。默认关闭，传入零释放缓存。`PlaybackBytes()` 返回计入预算的网格数据和条目大小，不包括分配器和容器节点的额外开销。命中要求帧时间完全相同，骨骼仍重新求值。首次访问、未命中或单帧超过预算时，按常规路径求值并检查。超出预算时先淘汰最久未用的帧。提交编辑、重新绑定、取消编辑、回滚、撤销和重做均清空缓存。缓存独立于快照，外部仍持有的预览由调用者负责释放。

## 拖动手腕，记录动作

沿用上例的双骨绑定。把手腕目标挂在末骨 1，向上解到骨 0。所有位置都用网格局部坐标。极点是希望手肘朝向的一个空间点。一个目标就能驱动整条链和链外的子骨。以下操作将前后两次摆姿记作一个可撤销的动作。

```cpp
#include "rig/rig.h"

bool Reach(XOS::TS::Rig::Session& rig) {
    using namespace XOS::TS::Rig;

    IKConstraint arm;
    arm.root_ = 0;
    arm.target_ = {{0, 2, 0}, glm::dvec3(1, 0, 0)};
    arm.clamp_ = true;
    if (!rig.BeginEdit()) {
        return false;
    }
    if (!rig.SetFrame(1) || !rig.SetIK(1, arm) || !rig.KeyIK(1) ||
        !rig.SetFrame(25) ||
        !rig.SetIKTarget(1, {{0, 1.6, 0}, glm::dvec3(1, 0, 0)}) ||
        !rig.KeyIK(1) || !rig.EndEdit()) {
        rig.CancelEdit();
        return false;
    }
    return true;
}
```

上例适用于新约束。已有关键帧时，`SetIK` 改配置，轨道仍优先于默认目标。要改当前帧，先用 `SetIKTarget` 临时摆姿，再用 `KeyIK(tip)` 记录。也可以用 `KeyIK(tip, frame, target)` 直接指定帧和目标。

| 编辑器操作 | 调用方式 |
| --- | --- |
| 按下、拖动、松开 | 按下时 `BeginEdit()`，拖动时多次 `SetIKTarget(tip, target)`，松开时按需 `KeyIK(tip)` 并 `EndEdit()`。只产生一次撤销记录 |
| 取消拖动 | `CancelEdit()` 恢复拖动前的网格、帧、关键帧和骨架。一次拖动失败只拒绝该次更新，仍可继续拖动 |
| 显示操控点和骨架 | `GetIKTarget(tip)` 读取用户要求的位置，`EvaluatedBones()[tip].tail_` 读取实际达到的位置，`Preview()` 读取验证后的网格 |
| 切换手动摆姿 | `EnableIK(tip, false)` 暂停约束并保留 IK 键，传入 `true` 恢复。只有 `ClearIK(tip)` 会连同这条轨道一起删除 |
| 原位切换 IK/FK | `MatchIK(tip, false)` 把求解出的局部旋转写为 FK 四元数。`MatchIK(tip, true)` 用当前末端拟合 IK，双骨同时匹配极点和扭转。失败时保持切换前的版本 |
| 调整时间 | `MoveKey`、`MoveIKKey` 移动指定键，目标帧已有键时返回 `CONFLICT`。删除最后一个 IK 键后恢复默认目标 |
| 绘制动作轨迹 | `Sample(frame, bones)` 只计算已记录的骨骼动作，不改当前帧、网格或撤销历史。失败时保留传入的输出数组 |
| 播放网格 | `SetFrame(frame)` 同时采样 FK 和 IK，重新蒙皮并做几何检查，清除未打键的临时姿态及目标 |

`GetPose` 读取输入的局部变换。`EvaluatedBones` 返回实际求解结果，包括头尾位置、局部到网格矩阵、蒙皮矩阵和相对父骨的旋转。姿态修正按求解后的旋转激活。IK 目标的位置、扭转和影响度使用左键指定的时序。两键都有极点时一起插值，只有一端有极点时先保持左键状态，到右键时切换。建议肘部和膝盖全程显式给极点，避免它穿过根部与目标的连线。

切换操作只更改当前临时姿态和约束开关，保留已有轨道。要保留匹配姿态，切换到 FK 后用 `rig.KeyPose(id, rig.Frame(), *rig.GetPose(id))` 逐骨打键，切换到 IK 后用 `KeyIK(tip)` 记录目标。可用 `BeginEdit` 和 `EndEdit` 合并撤销。要在动作中平滑切换，保持约束开启，在两个 IK 键上把 `influence_` 从 0 设到 1。零影响时直接采用 FK，非零时先完成目标求解，再混合各骨的局部旋转并重建子树。部分影响时末端可以偏离目标，`distance_` 报告混合后的距离。

双骨有有效极点时，弯曲平面决定横轴。`IKTarget::roll_` 在静置扭转上分别附加上臂和前臂的弧度值，默认均为零。极点和目标共线或两端重合时回退到自由旋转。`IKConstraint::bend_` 是可选的双骨最小和最大弯曲角，伸直为 0，完全对折为 π。例如 `arm.bend_ = glm::radians(glm::dvec2(5, 140))`。限制作用于完整 IK 解。部分混合时，FK 分量可以超出此范围。

**约束范围。** 单骨刚性转向，双骨解析求交，多骨使用 FABRIK。迭代没有收敛时按剩余链长的内外半径逐关节求解。默认误差限为 `1e-6` 个模型单位，保持骨长。目标不可达时默认返回 `UNREACHABLE`，启用 `clamp_` 后投到可达范围，`Result::distance_` 返回最大的实际末端偏差。未达精度要求返回 `NOT_CONVERGED`。结果会造成网格相交或退化时返回 `UNSAFE_MESH`，保留原网格和原时刻。

链内相邻骨在静置时必须首尾相接。链根可以平移，内部关节不能另加局部平移，IK 使用正的等比缩放。可同时启用多条互不重叠的链。共享驱动骨会返回 `CONFLICT`。当前不解闭环、任意关节的逐轴限位、完整目标旋转或骨骼拉伸。相同关键帧可乱序采样，退化姿态有确定的回退方向，但极点共线时没有唯一的弯曲平面。

## 画权重和撤销

```cpp
#include "rig/rig.h"

bool Paint(XOS::TS::Rig::Session& rig, const glm::dvec3& origin,
           const glm::dvec3& direction) {
    using namespace XOS::TS::Rig;

    const Brush brush{Tool::DRAW, 0.1, 0.4, 0.75};
    if (!rig.BeginStroke(1, brush)) {
        return false;
    }
    if (!rig.Dab(origin, direction, 1.0)) {
        rig.CancelStroke();
        return false;
    }
    return bool(rig.EndStroke());
}
```

射线在笔画开始的姿态表面命中，笔刷沿原网格边扩散，UV 接缝不会复制权重。`GetWeights` 可读取笔画中的候选值。可以连续调用 `Dab`。`EndStroke` 校验后一次提交，`CancelStroke` 取消整笔。支持指定值、增减、平滑、压力和锁组。`Lock` 保护既有贡献，剩余权重按其他未锁定组原来的比例分配。没有可用接收组时，应先用 `SetWeights` 建立需要的组。

### 查询和裁剪历史

`HistoryCount()` 返回 `UndoCount() + RedoCount()`，最多 64 步。当前版本、未提交的笔画或编辑、调用者单独持有的快照都不计入。切换帧不增加历史。编辑器需要判断按钮是否可用时，用 `CanUndo()` 和 `CanRedo()`。

`RemoveOldestHistory()` 默认移除最旧的一步撤销记录，传入数量可以一次移除多步，返回实际移除的步数。数量超过可撤销步数时只清空撤销分支。参数为零、没有可撤销记录、正在刷权重或处于编辑事务时返回零。

例如，保留最近 20 步可撤销操作，重做分支保持原样。

```cpp
#include "rig/rig.h"

size_t KeepRecentHistory(XOS::TS::Rig::Session& rig) {
    constexpr size_t kKeep = 20;
    const auto count = rig.UndoCount();
    return count > kKeep ? rig.RemoveOldestHistory(count - kKeep) : 0;
}
```

裁剪本身不产生撤销步骤，当前帧、网格、播放缓存和重做顺序都保持不变。用 `TakeSnapshot()` 单独保留的版本仍可通过 `Rollback(snapshot)` 恢复。其他版本仍在引用的 COW 数据页会继续保留。

### 编辑器怎样检测、刷新和撤销权重

| 需要做的事 | 接口与行为 |
| --- | --- |
| 绑定前检查原始数据 | `WeightReport::Inspect(rows, bones.size(), 4)` 对原始值检查，调用者另核对行数是否等于顶点数 |
| 检查当前权重 | `rig.InspectWeights(4)` 包括未提交的笔画，返回每类问题的顶点列表。省略参数时不限制骨骼数量 |
| 刷新权重颜色 | `rig.CopyWeights(bone, values)` 把当前组填入预分配的浮点数组。长度等于顶点数，缺少的组填零 |
| 只重画变更区域 | `rig.ChangedWeights(before)` 返回自快照以来权重或组成员变化的顶点。逐个调用 `GetWeights` 更新颜色 |
| 整表导入 | `rig.SetWeights(rows)` 复用单行归一化和锁定规则。全部通过后只提交一次，检查失败时可查 `Result::vertex_` |
| 重新计算权重 | `rig.RefreshWeights()` 重算整网的未锁定权重，`rig.RefreshWeights(vertices)` 只写回选区。显式空选区不做修改 |
| 查询编辑状态 | `IsLocked(bone)` 查询组锁定。用 `CanUndo()` 和 `CanRedo()` 控制按钮，笔画和编辑事务进行中两者均为假 |

[检测报告](../../rig/binding/weight-report.h)把缺少正权重、总和偏离 1 超过 1e-8、骨骼编号越界、同一骨骼重复、负数、超过 1 或非有限数值列为错误。`IsValid()` 只判断权重表本身。未使用骨骼和正权重组超出预算分别列入 `unused_bones_` 与 `over_limit_`，供导出前筛选。显式零权重保留组成员身份，不占正权重名额。导入接口会归一化正总和，原始数据检查不会改值。

```cpp
#include "rig/rig.h"

bool RefreshSelection(XOS::TS::Rig::Session& rig,
                      std::span<const uint32_t> selected,
                      std::vector<uint32_t>& changed) {
    const auto before = rig.TakeSnapshot();
    if (!rig.RefreshWeights(selected)) {
        return false;
    }
    changed = rig.ChangedWeights(before);
    return true;
}
```

权重页每页 64 个顶点，快照共享未修改的页。比较时先跳过共享页，再逐行核对已分离的页。传入空快照或静置网格发生替换时，返回全部当前顶点，便于重建显示数据。刷权重时在 `BeginStroke` 前保存快照，`Dab` 后可读候选权重。取消笔画后要重新显示已提交权重。

**改动网格后默认保留原权重。** 只有需要覆盖手绘数据时才显式重算。重算只使用当前静置网格和未锁定骨骼作为热源，锁定组保持原值和成员身份，剩余额度按求解结果分配。已经完全锁定的点保持不变。选区仍使用全局热扩散场，不能用它代替每次笔画后的颜色刷新。

一次成功重算只产生一个撤销步骤。无变化和失败均不清除重做分支。要把改形与重算合并为一步，可在 `BeginEdit()` 后调用 `SetPositions` 和 `RefreshWeights`，任一步失败就 `CancelEdit()`，全部成功再 `EndEdit()`。原骨架、当前帧、FK 和 IK 键、蒙皮模式与修形数据保留。重新调用 `Bind` 会建立新会话状态并清空原自动历史。

## 修改拓扑

### 已知来源

假设算子在原 0、1 两点之间插入中点，并已在两个邻面上把边拆开。`edited` 是拓扑编辑后的完整候选模型，旧顶点排在前面，新增点排在最后。

```cpp
#include "rig/rig.h"

bool InsertMidpoint(XOS::TS::Rig::Session& rig, const XOS::TS::Soup& edited) {
    const auto rest = rig.Rest();
    if (!rest) {
        return false;
    }
    XOS::TS::Rig::VertexMap map(*rest);
    return map.Identity() && map.Edge(0, 1, 0.5) && rig.Remap(edited, map);
}
```

映射绑定到 `Rest()` 返回对象的 UID，不能从它的副本创建。逐点重排时不要先调用 `Identity`，按新顶点顺序逐个 `Copy(oldId)`。多源用 `Blend`，系数非负且和为 1。映射只处理绑定和姿态修正，新网格的 UV、颜色等属性由生成候选的算子提供。

### 使用已有 Surface 算子

启用 `turbo_shape_surface` 时，`Rig::OpenSurface(rig)` 返回独立半边网格。对它做编辑后调用 `Rig::CommitSurface(rig, *mesh)`。同一份编辑网格可以执行多次操作后统一提交。成功后继续编辑请重新取得新版本。

来源记录使用可选的 `v:topo:stencil` 属性。面挤出复制来源，`SplitSide` 与环切按边参数混合，刀切内部点使用三角重心坐标，顶点合并与线性面中心取平均，倒角分段链按段参数插值。未接入的算子可能复制最近来源或丢失属性。整网重建、布尔生成的新面和其他来源不明的操作应使用显式映射或投射，不能假定所有算子都保留了对应关系。

### 缺少来源

`rig.Project(rebuilt, {.max_distance_ = 0.01, .ambiguity_ = 0.0001})` 中距离均为网格单位。找原静置网格的最近三角形，再用重心系数传递权重。两个不同位置几乎等距时返回 `AMBIGUOUS`，超过距离或法线偏差返回 `NO_MATCH`。查看 `Result::vertex_` 和 `distance_` 定位问题。空间距离无法保证解剖部位匹配，对贴合的指缝、衣物与身体优先保留来源。

## 范围与构建

`turbo_shape_rig` 依赖 `base`、`soup` 及 Soup 已有的 `tessellation`，使用 GLM 与 Eigen。`turbo_shape_threads` 控制并行。关闭 `surface` 后仍可直接编辑 Soup。关闭 `subdivision` 时 `Subdivide()` 返回 `UNAVAILABLE`。无需 `skin`、渲染器或 Blender。

当前支持单网格、单动作、欧拉角与四元数关键帧、线性与双四元数蒙皮。通用约束栈、可编辑曲线手柄、镜像笔刷、多动作混合与工程文件往返仍在[设计清单](design.md)中。每个新形变都检查实际网格。几何、权重、蒙皮模式、求解矩阵和修正输入完全相同时，复用已经通过检查的预览。验证仅覆盖已求值的时刻，不能据此推断未经采样的整段动作都没有碰撞。

## 复测

在 macOS arm64 上从仓库根目录执行下列命令。只构建一次，直接运行临时目录中的程序，避免每组测试前触发自动编译。保留 `surface` 和 `subdivision` 能覆盖半边和细分适配。另加 `--turbo_shape_surface=n --turbo_shape_subdivision=n --turbo_shape_threads=n` 可独立复测串行的基础绑定。

```sh
python3 -B benchmark/run-clean.py -y -m release --turbo_shape_only=y \
    --turbo_shape_rig=y --turbo_shape_solid=n --turbo_shape_bvh=n \
    --turbo_shape_occlusion=n --turbo_shape_boolean=n --turbo_shape_voxels=n \
    --turbo_shape_tris=n --turbo_shape_uv_unfold=n --turbo_shape_skin=n \
    --turbo_shape_sculpter=n --turbo_shape_modifier=n --turbo_shape_lathe=n \
    --turbo_shape_soup_assist=n --turbo_shape_benchmarks=y -- bash -ec '
        xmake build -j 6 ts-rig-test ts-rig-ik-test ts-rig-chain-test \
            ts-rig-history-test ts-rig-paint-test ts-rig-weights-test ts-rig-perf
        bin="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
        "$bin/ts-rig-ik-test"
        "$bin/ts-rig-chain-test" --stress
        "$bin/ts-rig-history-test"
        "$bin/ts-rig-paint-test"
        "$bin/ts-rig-weights-test" --stress
        "$bin/ts-rig-test" --stress
        "$bin/ts-rig-perf" --large
    '
```

[权重测试](../../../../benchmark/turbo-shape/rig-weights-test.cc)检查逐点诊断、锁定组、选区写回和精确撤销。`--stress` 另外运行 1,000 个改形模型和十万顶点的编辑测试。

[网格测试](../../../../benchmark/turbo-shape/rig-test.cc)先检查肘部权重、姿态修正、曲线、快照、重排、投射、笔画与相交回滚。`--stress` 另生成 1,000 个不同半径、分段数和锥度组合的封闭圆柱。分别对 FK 扭转和 IK 弯曲乱序采样四个时刻，用解析公式独立计算每点期望坐标。

[IK 回归](../../../../benchmark/turbo-shape/rig-ik-test.cc)覆盖多链、弯曲平面、越界、子树跟随、交互撤销、动画跳帧与碰撞回滚。[骨链压力测试](../../../../benchmark/turbo-shape/rig-chain-test.cc)分别验证乱序采样和随机拖动。[完整结果](testing.md)列出每项检查的判据、数据规模和计时范围。
