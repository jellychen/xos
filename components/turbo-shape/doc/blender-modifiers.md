[返回目录](README.md)

# Blender 网格修改器对照

对照版本为本机 Blender 5.1.2，构建 ec6e62d40fa9。范围是网格对象的内置添加菜单。按[菜单脚本](https://github.com/blender/blender/blob/v5.1.2/scripts/startup/bl_ui/properties_data_modifier.py#L69-L274)中 MESH 可走的分支枚举，再对照[内核注册表](https://github.com/blender/blender/blob/v5.1.2/source/blender/modifiers/intern/MOD_util.cc#L192-L252)。排除蜡笔、纯体积对象入口以及内部类型。Geometry Nodes 计一次。节点资产另外列出，避免把同一个底层节点修改器重复统计。

| 类别 | 有可调用核心算子 | 有相关功能，仍缺关键行为 | 缺少对应实现 | 合计 |
| --- | ---: | ---: | ---: | ---: |
| 编辑 | 0 | 1 | 7 | 8 |
| 生成 | 8 | 5 | 5 | 18 |
| 变形 | 3 | 3 | 10 | 16 |
| 法线 | 0 | 1 | 1 | 2 |
| 物理 | 0 | 0 | 9 | 9 |
| 几何节点 | 0 | 0 | 1 | 1 |
| **合计** | **11** | **10** | **33** | **54** |

这里按已经能用来编辑模型的功能分类。11 项有核心算子，仍需核对参数、属性继承和结果。10 项可以复用已有代码。33 项暂时没找到直接实现，其中有 9 项涉及物理系统。没有任何一项仅凭名称或代码存在就认定和 Blender 全范围等价。

[镜像回归](../../../benchmark/turbo-shape/symmetry-reference.py)在本机 Blender 5.1.2 的 Mirror 修改器上独立生成了[96 组摘要](../../../benchmark/turbo-shape/symmetry-reference.json)。三个坐标轴、四种 UV 翻转组合和八组不同深度、斜度的半壳逐一匹配。比较顶点、边和面数量及 3,840 个有向角点的位置和 UV，允许循环起点和存储顺序变化。任意斜平面的验证另用解析几何，未计入 Blender 对照。

[多轴编辑回归](../../../benchmark/turbo-shape/README.md#多轴镜像和控制网格编辑)对照本机 Blender 5.1.2 的 590 组实际操作。459 组控制网格和求值结果一致。另有 72 组内墙、56 组中缝开裂和 3 组镜像重叠，分别按流形约束处理，保留原始参照。

[加厚回归](../../../benchmark/turbo-shape/solidify-reference.py)对照 Blender 5.1.2 的 Solidify 均匀偏移，96 组平板、方管、开口盒和闭盒共 4,608 个有向面角一致。按 1/256 单位的格点逐面比较，允许 10⁻⁶ 的坐标误差。没有比较任意曲面、Blender 的侧壁 UV 或复杂模式。

[阵列对照](../../../benchmark/turbo-shape/array-reference.py)在本机运行 Blender 5.1.2 的 [Array (Legacy)](https://github.com/blender/blender/blob/v5.1.2/source/blender/modifiers/intern/MOD_array.cc)。128 组覆盖固定距离与相对尺寸叠加、焊接平板、绕轴复制和首尾合并。比较点、边、面数和 8,592 个有向面角的位置与 UV。样本位于 1/64 单位格点，各分量允许 10⁻⁵ 的偏差。该对照未涉及新版节点资产。

## 多边形建模优先级

1. **对称建模与重复结构**。已支持多轴镜像、自动剖切、Clipping、反向绕序、中缝焊接和跨缝内插、挤出。已验证带孔单元经阵列拼接、加厚、细分和修改副本数量。继续补镜像对象变换、联动选择、按长度和路径适配数量。验收贯穿一条实际流程，从半个带 UV 的外壳开始，镜像合缝、阵列开孔、倒角、细分，再改上游尺寸、撤销并重做。
2. **可重复求值与属性传递**。属性列的保留只解决同拓扑变形。拓扑改变时，还要输出新旧点、边、面、面角映射，并按字段定义选择、UV 缝、法线、权重与材质插值。没有可靠对应关系时拒绝下游编辑。上游操作失败时保留之前的有效版本。
3. **贴合与受控变形**。本轮先打通 Shrinkwrap。继续做目标法线投射、参考面变化失效、曲线变形、弯曲、拉伸、晶格和基于距离的权重。用有孔、薄壁、反向面、非均匀缩放和贴近棱线的点检验穿透与翻折。
4. **生成与表面质量**。继续完善变厚度外壳、线框实体、螺旋、加权法线和倒角属性。多级雕刻需要层间位移转移和重投影。网格缓存导入、骨架、物理及节点运行时需要独立的数据契约，保持核心算法可脱离场景运行。

## 已能调用的 11 个核心算子

| Blender 入口 | 本地实现 | 待对齐内容 |
| --- | --- | --- |
| Array (Legacy) | [线性与环形阵列](surface/modifier/guide.md#几何阵列) | 覆盖刚体复制、相邻边界和首尾焊接、UV 偏移。待补路径适配、起止端盖与逐步缩放 |
| Bevel | [点边倒角](../surface/operator/chamfer)、[轮廓、五种宽度、材质和接缝](../surface/operator/chamfer/e/op.h) | 1,280 组棱柱单边已与 Blender 5.1.2 比对。多边汇合、分组权重、硬化法线及多孔相交约束仍需逐项对照 |
| Boolean | [多输入布尔](../surface/boolean/generator.h)、[来源与选边](../surface/boolean/map.h) | [128 组 Blender Exact 对照](../../../benchmark/turbo-shape/boolean-generator-reference.py)检查上下盖轮廓及绕序、体积和表面积。仍缺普遍精确谓词、极端共面和自交输入处理。Carve 对照另计 |
| Decimate | [网格简化](../surface/algorithms/decimation.h) | 对称、平面溶解、反细分及限制条件 |
| Mirror | [镜像修改器](surface/modifier/guide.md#多轴镜像编辑) | 已对照三轴组合、自动剖切、Clipping、区域内插与挤出，单平面另验 UV。仍缺外部对象坐标系 |
| Solidify | [实体加厚](surface/modifier/guide.md#实体加厚) | 支持内腔、均匀厚度、边界桥接和越限拒绝。未覆盖顶点组厚度、局部夹紧、复杂模式和材质槽偏移 |
| Subdivision Surface | [加权细分和逐角 UV](subdivision/guide.md) | 补极限面、自适应求值及更多 UV 边界规则 |
| Triangulate | [建模索引](../soup/tess/triangulator.cc)和[半边三角化](../surface/algorithms/triangularization.h) | 不同四边面对角线策略、保留自定义法线、最少边数 |
| Smooth | [显式平滑](../surface/operator/deformation/op-smoothing.cc) | 轴限制、负系数、顶点组和边界策略 |
| Laplacian Smooth | [拉普拉斯平滑](../surface/operator/deformation/op-laplace-smoothing.cc) | 体积保持、边界系数及权重 |
| Shrinkwrap | [新投射实现](../surface/operator/deformation/op-shrink-wrap.cc) | 见下方实测范围。尚缺目标法线投射、辅助目标、面剔除、投射前细分及对象空间变换 |

## 有基础、仍缺关键行为的 10 项

| Blender 入口 | 可以复用的实现 | 需要补齐的关键行为 |
| --- | --- | --- |
| UV Project | [球柱与三平面映射](../surface/operator/parameterization/op.h) | 多投射器、透视及面角层选择 |
| Edge Split | [硬边分组](../soup/tess/corner-normals.cc) | 在编辑网格上按标记和夹角断开拓扑，并验证开边的扇区 |
| Remesh | [体素距离场](../voxels)、[四边重构](../tris/quad.h) | 网格密度、锐边、孤岛、属性迁移。原版重网格对照仍有差异 |
| Screw | [旋转成面](../lathe/performer.cc) | 轴向步进、螺距、迭代、法线与接缝 |
| Volume to Mesh | [等值面提取](../voxels/build-mesh.cc) | 可选体积网格、阈值、适应度与缩放 |
| Weld | [选点焊接](../surface/operator/vertex/op-weld.cc) | 基于距离的分组、仅连通模式、属性选择及局部合并 |
| Cast | [球化与立方化](../surface/operator/deformation/op.h) | 圆柱、方向限制、局部作用域与控制对象 |
| Displace | [法线偏移](../surface/operator/deformation/op-vertex-normal-offset.cc) | 纹理、UV、基准值、分量方向和顶点组 |
| Simple Deform | [扭转](../surface/operator/deformation/op-contort.cc)与[锥化](../surface/operator/deformation/op-taper.cc) | 弯曲、拉伸、原点、限制区间和锁轴 |
| Weighted Normal | [面角法线](../surface/algorithms/normals.h)及[硬边法线](../base/math/mesh-3d-creased-normals.h) | 面积和角度混合、面强度、锐边与分裂自定义法线 |

## 缺少对应实现的 34 项

| 类别 | 数量 | 入口及缺口 |
| --- | ---: | --- |
| 编辑 | 7 | Data Transfer、Mesh Cache、Mesh Sequence Cache、UV Warp、Vertex Weight Edit、Vertex Weight Mix、Vertex Weight Proximity |
| 生成 | 5 | Build、Mask、Multiresolution、Skin、Wireframe。现有线框显示、雕刻遮罩及细分没有实现这些生成器 |
| 变形 | 10 | Armature、Curve、Hook、Laplacian Deform、Lattice、Mesh Deform、Corrective Smooth、Surface Deform、Warp、Wave |
| 法线 | 1 | Normal Edit |
| 物理 | 9 | Cloth、Collision、Dynamic Paint、Explode、Fluid、Ocean、Particle Instance、Particle System、Soft Body。局部布料笔刷无法承担整套模拟 |
| 节点 | 1 | Geometry Nodes。还需要字段、实例、依赖关系、数据域转换和求值系统 |

菜单还直接放置了 Array、Curve to Tube、Scatter on Surface 三个资产入口。它们对应新阵列、曲线成管、表面散布，均未计入上述 54 项。纯体积对象的 Mesh to Volume 和 Volume Displace 也应独立评估。

## 本轮可用接口

[修改器栈](../surface/modifier/modifier-stack.h)按顺序执行回调。源网格的属性或几何版本变化时清空结果，插入、替换、开关、删除或移动操作只失效受影响的后缀。外部引用变动需要调用 Invalidate。调用者负责将两个网格变换到同一坐标空间。依赖本地 BVH 的投射应启用 turbo_shape_bvh。

```cpp
#include <surface/modifier/modifier-stack.h>
#include <surface/operator/deformation/op.h>

using namespace XOS::TS::Surface;

ModifierStack stack;
auto target = reference->MakeSnapshot();
const auto stage = stack.Append([target](../auto& candidate) {
    DeformationOps::ShrinkWrapOptions options;
    options.offset_ = 0.01f;
    return DeformationOps::OP(candidate).ShrinkWrap(*target, options);
});
auto preview = stack.Preview(*mesh);
auto original = mesh->MakeSnapshot();
if (preview && stack.Apply(*mesh)) {
    *mesh = *original;
}
```

示例最后一步演示撤销。成功应用后清空栈。仅预览时保留所有配置和未修改的中间版本。使用 ModifierStack(true) 要求源和每步结果均闭合。修改器不得在回调内改写外部源或重入同一个栈。当前没有序列化、自动追踪外部对象、任意依赖图或视口调度。

[贴合参数](../surface/operator/deformation/shrink-wrap.h)支持最近面、最近点、沿指定方向或源法线的射线投射，正反向、距离上限、顶点权重及反转。最近面与射线模式提供贴面、仅内侧、仅外侧、强制外侧和沿插值法线偏移。最近顶点按点间距离计算。参数为空的 ShrinkWrap() 先用 SetShrinkTarget 绑定目标。

[原生回归](../../../benchmark/turbo-shape/shrink-wrap-test.cc)对照本机 Blender 的[独立测量](../../../benchmark/turbo-shape/shrink-wrap-reference.json)。斜平面、正反两侧、三种搜索、五种表面约束、三组偏移与权重共 66 组、264 个顶点，最大分量差 1.49 × 10⁻⁷。另测 3,185 个点的网格投射、整面塌陷拒绝、投射未命中和 COW 回撤。这里没有验证复杂曲面的全局自交或 Blender 所有参数。修改器栈的独立测试详见[重排、失效与失败回滚](../../../benchmark/turbo-shape/modifier-stack-test.cc)。

## 源码核对位置

对照 Blender 5.1.2 的[修改器生命周期](https://github.com/blender/blender/blob/v5.1.2/source/blender/blenkernel/intern/modifier.cc)、[贴合入口](https://github.com/blender/blender/blob/v5.1.2/source/blender/modifiers/intern/MOD_shrinkwrap.cc)与[最近点和侧向约束](https://github.com/blender/blender/blob/v5.1.2/source/blender/blenkernel/intern/shrinkwrap.cc#L1119-L1215)梳理参数和边界行为。后续重点核对[焊接](https://github.com/blender/blender/blob/v5.1.2/source/blender/modifiers/intern/MOD_weld.cc)、[线框](https://github.com/blender/blender/blob/v5.1.2/source/blender/modifiers/intern/MOD_wireframe.cc)与[简单变形](https://github.com/blender/blender/blob/v5.1.2/source/blender/modifiers/intern/MOD_simpledeform.cc)。内核使用本地空间索引和 COW 接口，运行时不需要 Blender。
