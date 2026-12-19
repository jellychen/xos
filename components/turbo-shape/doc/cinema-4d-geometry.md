[返回目录](README.md)

# 与 Cinema 4D 的几何能力对照

评估日期为 2026 年 12 月 18 日。范围是多边形建模与相关几何计算。对照依据包括 Maxon 的公开操作说明、当前内核的公开接口和独立测试。没有调用 Cinema 4D 做数值或速度对跑。文中的“对齐原版”指 Layer3D 内核。

## 结论

目前最有价值的基础是可分支的半边网格、倒角倒圆、布尔闭壳和可复用的细分拓扑。最大的工作量在连续编辑。一次打孔后，需要识别哪些边属于新孔口，把原有的 UV 缝、材质、硬边和权重传到新面上，让后续倒圆和细分继续引用正确区域。当用户回到上游修改孔径时，还要能安全重算或明确提示引用失效。

建议先交付**带孔硬表面外壳的完整编辑流程**。这项任务能同时暴露布尔、倒角、细分、属性、选区、回撤和性能问题。单个算子成功率再高，也无法替代跨算子验证。

[双通孔回归](../../../benchmark/turbo-shape/solidify-test.cc)先镜像焊接带孔薄板，再加厚并做一次加权细分。112 个四边面细分为 448 个，两个通孔与两套 UV 均保留。无效厚度不会修改控制网格，修正后可继续应用原栈。这条流程的孔来自控制网格。

[有序布尔回归](../../../benchmark/turbo-shape/boolean-generator-test.cc)从闭合板材出发，依次减去两个实体刀具。按原面来源区分孔壁和外壳，选中四条完整孔口环。分别验证单段倒角、三段倒圆后再细分，以及沿孔口设置折痕后细分。改变后一个刀具可复用已检查的前缀。仍需处理复杂斜孔上的倒圆限幅、跨多次拓扑改变的选区和新面字段。

## 按用户操作对照

“已测”只表示指定场景有回归证据。“部分”表示已有基础算法，整项操作仍有缺口。“缺口”表示在本模块公开接口中没有找到可完成该任务的实现。优先级按多边形内核的目标排序。

| 阶段 | Cinema 4D 的操作 | 现有实现与证据 | 可验收的差距 |
| --- | --- | --- | --- |
| P0 | [Mesh Checking](https://help.maxon.net/c4d/2026/en-us/Content/html/DMODELING-MESH_CHECK.html) 定位网格缺陷 | 已有[网格诊断与事务修复](surface/doctor/guide.md)，可定位开边、退化、自交组和方向错误。另有[三角网格分片](tris/guide.md) | 将提交检查覆盖所有算子，扩大薄壁、相切、狭缝和复杂自交的安全修复范围 |
| P0 | [布尔生成器](https://help.maxon.net/c4d/en-us/Content/html/OBOOLEANGENERATOR.html)组织多个对象的布尔关系 | [有序布尔](../surface/boolean/generator.h)支持逐项切换操作、停用、重排和版本缓存。[对应表](../surface/boolean/map.h)输出面来源、绕向与接缝。面属性继承，新增 UV 角点重心插值，可单独生成细分控制网格 | 继续验证近共面曲面、窄缝、连续相切、交错多孔及上游编辑后的持久选区。现有测试未覆盖 Cinema 4D 实机输出 |
| P0 | [Bevel 拓扑设置](https://help.maxon.net/c4d/en-us/Content/html/XBEVELTOOL-MDATA_BEVEL_GROUP_TOPOLOGY.html)控制拐角汇合及生成面 | 已测。[边倒角](../surface/operator/chamfer/e)、[点倒角](../surface/operator/chamfer/v)有宽度限制与圆角，17,075 组原版指纹通过 | 补可配置汇合方式、可编辑截面、逐边权重、生成面组及着色边界。测试凹角、异宽汇合、多孔薄壁、非均匀缩放、连续拖动越界再恢复。原版一致和无自交分别验证 |
| P0 | [细分权重](https://help.maxon.net/c4d/en-us/Content/html/TOOLSETSDSWEIGHT.html)及[细分边界与 UV 规则](https://help.maxon.net/c4d/2026/en-us/Content/html/OSDS-ID_OBJECTPROPERTIES.html) | 保留均匀细分，新增[半锐折痕、边界策略和逐角 UV](subdivision/guide.md)。已对照 1,000 组原始加权结果并单独复检局部防翻折 | 补极限面、局部更新、跨算子选区保持和更多纹理边界规则 |
| P0 | [法线标签](https://help.maxon.net/c4d/2025/en-us/Content/html/TNORMAL.html)与平滑边界配合 | 部分。[角点法线](../soup/tess/corner-normals.h)可按角度与连通性处理锐边，[属性列](../surface/properties.h)支持自定义数据 | 区分用户指定的法线和自动派生缓存。拆边、合并、重建、反向和压实都要能映射角点。改变拓扑时只重算需更新的法线，保护已有硬边和材质边界 |
| P1 | [桥接](https://help.maxon.net/c4d/en-us/Content/html/TOOLBRIDGE.html)、[缝合](https://help.maxon.net/c4d/2026/en-us/Content/html/TOOLSTITCHANDSEW.html)及[路径环切](https://help.maxon.net/c4d/2026/en-us/Content/html/TOOLKNIFEPATH.html) | 部分。[双边环桥接](../surface/operator/edge/op-bridge-loops.cc)支持不等边数、起点偏移和多段线性插值。另有平面切割、环切、滑移和挤出 | 补开放边链、面选择、自动寻找起点、非线性过渡与缝合。连续切刀要覆盖跨多边面路径、穿顶点及沿边时的歧义处理 |
| P1 | [Polygon Pen](https://help.maxon.net/c4d/en-us/Content/html/TOOLPOLYPEN.html)沿参考表面创建、焊接和重拓扑 | 部分。[拾取](../surface/picker)、[表面投影](../bvh/triangle-projector.h)、[焊接](../surface/operator/vertex/op-weld.cc)可复用。[ShrinkWrap](../surface/operator/deformation/op-shrink-wrap.cc)已有最近面、定向投射、最近点三种搜索和偏移控制 | 补锁定参考面、吸附优先级、自动焊接、连续铺四边面与局部松弛。在薄壳两侧不得跳面，焊接不得把两个扇区接成夹点 |
| P1 | [Cloner 的线性、环形和网格分布](https://help.maxon.net/c4d/en-us/Content/html/OMOGRAPH_CLONER-ID_OBJECTPROPERTIES.html) | 部分。[几何阵列](surface/modifier/guide.md#几何阵列)可以按间距或控制网格尺寸重复、绕轴转动和组成规则网格。已验相邻焊接、首尾闭合、带孔板数量修改后重新加厚与细分 | 目前按输入位置确定半径。待补沿对象或样条分布、独立朝向、缩放、场与效果器、轻量实例和多源混合。未与 Cinema 4D 逐点对跑 |
| P1 | [全局对称](https://help.maxon.net/c4d/en-us/Content/html/Symmetry.html)让建模工具作用于对称位置 | 已有[镜像修改器和元素映射](surface/modifier/guide.md#平面对称)，能焊接单侧模型、保留折痕和翻转 UV。旧坐标反射继续保留 | 补跨平面剖切、多轴联动、拓扑改变后的对应表更新和全工具对称选区 |
| P1 | [Remesh](https://help.maxon.net/c4d/en-us/Content/html/OREMESH-ID_OBJECTPROPERTIES.html)控制重网格密度及结构 | 部分。[四边重网格](../tris/quad.h)已有目标面数、锐边和边界约束。已观察到与原版的拓扑及体积差异 | 先收敛原版差异，再加引导边流、局部密度和对称约束。记录边界漂移、最大投影偏差、极点分布、四边面率及自交数，不能只比较输出面数 |
| P1 | [UV 编辑](https://help.maxon.net/c4d/en-us/Content/html/UV_Editor_Overview.html)、[展开松弛](https://help.maxon.net/c4d/en-us/Content/html/TOOLUVUNWRAP.html)与[单独排布 UV 岛](https://help.maxon.net/c4d/2025/en-us/Content/html/71753.html) | 已测核心解算。[unfold](../unfold/uv.h)支持切缝、钉点、权重、选择、展开、松弛和装箱 | 缺与网格编辑统一的多 UV 层、逐角缝合、局部重排、纹素密度及翻转重叠诊断。与原版相同的翻转仍要作为质量问题报告 |
| P1 | [Sweep](https://help.maxon.net/c4d/en-us/Content/html/OSWEEP.html)及[封口与倒边](https://help.maxon.net/c4d/en-us/Content/html/OLATHE-ID_CAPSANDBEVELS.html) | 部分。[Lathe](../lathe/performer.cc)有三次 Bézier 轮廓、绕轴、封口、共用极点和周期接缝，1,000 组与原版对齐 | 增加通用轮廓和路径、导轨控制、闭合路径无扭转标架、截面缩放旋转、放样及带孔封口。急弯时检查自身穿插 |
| P2 | [FFD](https://help.maxon.net/c4d/en-us/Content/html/OFFD.html)和[变形器](https://help.maxon.net/c4d/2024/en-us/Content/html/5460.html) | 部分。[变形算子](../surface/operator/deformation/op.h)有扭转、锥化、平滑、球化、法向偏移等 | 控制笼自由变形、弯曲、统一作用范围、遮罩和衰减。明确局部坐标、变形顺序、法线更新与失效缓存 |
| P2 | [Volume Builder](https://help.maxon.net/c4d/2026/en-us/Content/html/OVOLUMEBUILDER-ID_OBJECTPROPERTIES.html)组合体积与滤镜 | 部分。[体素模块](../voxels)有距离场、布尔、偏移、过滤和提取表面 | 组合有序体积层、局部更新、可控自适应提面、属性回传。检查薄壁消失、窄槽封闭和分辨率切换时的流形性 |
| P2 | [雕刻图层](https://help.maxon.net/c4d/2025/en-us/Content/html/49925.html)、[Cloner](https://help.maxon.net/c4d/en-us/Content/html/OMOGRAPH_CLONER.html)与[几何节点封装](https://help.maxon.net/c4d/2026/en-us/Content/html/Capsules.html) | 部分。[雕刻](sculpter/guide.md)已支持 63 个预设、对称与快照。[修改器栈](surface/modifier/guide.md)支持顺序求值。仍缺多级位移层、实例分布和通用求值图 | 内核仅提供局部网格查询、位移增量、实例变换、属性传递和确定性计算。场景树、工具交互、节点编辑器和动画调度留给上层，保持模块独立 |

## 已实现的边环桥接

[Maxon 的参数说明](https://help.maxon.net/c4d/en-us/Content/html/TOOLBRIDGE-MDATA_MAINGROUP.html)用于确定分段与起点偏移的操作范围。下面是当前内核的接口，验证依据为[独立的几何与回撤测试](../../../benchmark/turbo-shape/bridge-loops-test.cc)。

```cpp
#include <surface/operator/edge/op.h>

using namespace XOS::TS::Surface;

EdgeOps::BridgeOptions options;
options.subdivisions_ = 3;
options.spin_steps_ = 1;
options.require_closed_ = true;
std::vector<Face> generated;
auto before = mesh->MakeSnapshot();
bool accepted = EdgeOps::OP(mesh).BridgeLoops(first, second, options, &generated);
```

`mesh` 是共享的 Surface 网格。`first`、`second` 是两条不同闭合边界上没有关联面的有向半边。两者的起点用于对齐，第二圈按反向遍历，正偏移沿该遍历方向推进。对应后的环面积向量须同向，近于垂直或扭曲过大的输入可能被拒绝。三圈插值会产生四段面。完整闭合检查作用于所有分量。可省略输出面列表，成功时面按段和列排列。

桥接只在私有快照上创建新面。等长边环保留四边面，边数不同时只在短环未前进的位置生成三角面。按列插值顶点纹理、颜色、雕刻遮罩和基准位置，按相邻面分别插值角点 UV，覆盖原生纹理、默认 UV 及命名 UV 层。离散的点、面和角点属性从较近端继承，新边使用本列默认值。提交时检查所有面片间的穿插和异常接触。失败保留原网格和调用者的面列表。后续可用 `*mesh = *before` 恢复。成功或恢复后请重新获取借用的属性句柄。

## 第一条验收链

| 步骤 | 测试件与动作 | 必须观测的结果 |
| --- | --- | --- |
| 1 | 两个材质区、硬边、UV 缝和用户属性的闭合外壳，保留父版本 | 每类元素带可比对的稳定标识，记录面角顺序、坐标位模式、属性及各壳体积 |
| 2 | 连续内插、挤出，做两次切孔，第二孔逼近第一孔 | 每步仍闭合，每个顶点只有一个扇区。孔口边有来源，平面尽量保留多边面。检查体积和相交关系 |
| 3 | 只对新孔口做多段倒圆，拖动宽度越过薄壁再返回 | 合法预览不含支持边、零面积面或自交。失败停留在上次有效版本，返回相同参数可复现 |
| 4 | 加折痕后细分两级，再移动控制点和修改上游孔径 | 纯坐标编辑复用拓扑，拓扑改变触发重建。下游选区正确重映射或报告失效，UV 缝、材质和硬边仍在正确位置 |
| 5 | 从不同阶段撤销、重做、取消并从中间版本另开分支 | 完整还原坐标、面序、角点、属性和选区。分支无串写，重复操作不持续增加保留内存 |
| 6 | 开口布片另测桥接、缝合和对称切割 | 边界仅包含预期简单闭环，焊接不得产生重复边、蝴蝶结顶点或共点双壳 |

以上是集成验收目标，部分环节尚待实现。已跑过的对照数量、速度和局限记录在[回归与性能报告](../../../benchmark/turbo-shape/README.md)。

## 工程顺序

1. 先把 [TryCommit](../surface/mesh.h) 及等价的局部检查覆盖到所有高层编辑出口。闭合、允许边界、允许空结果分别定义。先校验后发布，失败保留输入和上下文。内部构建器可以存在中间状态，严禁把它们作为最终网格返回。
2. 建立编辑前后点、边、面和面角的对应关系。布尔、倒角、细分、焊接和压实优先。对浮点、离散标签和用户字段分别定义插值、继承及拒绝规则。
3. 在以上两项基础上串联孔口倒角、加权细分、开放边链桥接和连续切割。将镜像焊缝和表面贴合扩展至重拓扑与上游参数修改。
4. 每一项按同一模型、相同结果要求和相同线程配置做基准。性能目标为逐项 10 倍。即使通过原版数据对比，发现非法几何也不允许发布。
