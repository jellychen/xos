# 水密四边面重建

`TrisQuad` 默认根据几何估算面数。输入是有一致绕序的闭合三角网格，成功时得到一个仅含四边面的 `Soup`。失败时 `GetSoup()` 为空，输入和此前已经交给调用方的结果保持不变。

## 自动模式

```cpp
#include <tris/quad.h>

using namespace XOS::TS;

std::shared_ptr<Soup> Rebuild(const std::shared_ptr<Tris>& triangles, QuadReport& report) {
    TrisQuad job(triangles);
    const bool ok = job.Convert();
    report = job.Report();
    return ok ? job.GetSoup() : nullptr;
}
```

传入 `QuadOptions{}` 也会自动估算。估算器对相邻面法向变化按边长加权，用总表面积归一化，另计硬边总长和短特征的采样需求。孔洞的拓扑复杂度提供下限。对于细密输入，自动估算最多取原三角面数的三倍。几何整体缩放时，默认精度跟随模型单位变化。给定绝对距离容差时，估算还会考虑该容差。

- `estimated_faces_` 是初始估计，`face_limit_` 是当前方案的面数上限，`faces_` 是实际生成数量。只有成功后才能把它当作交付结果的面数。
- 如果保留整条边环和共同分段至少需要更多面，自动模式允许上调上限。低曲率平面上也可能少用面。
- `automatic_` 区分自动与手动。显式调用 `Convert(0)` 返回失败。指定上限时不会擅自加面或删除部件。
- 旧的五参数重载继续支持有边界的曲面。只做实体建模时使用无参数、单个面数或 `QuadOptions` 重载，这三种接口都拒绝开口输入。

## 指定预算和特征

```cpp
QuadOptions options;
options.max_faces_ = 5000;
options.sharp_angle_ = 45;
options.max_deviation_ = 0.01;
options.max_volume_error_ = 0.02;
options.guides_.push_back({a, b});

TrisQuad job(triangles);
if (job.Convert(options)) {
    auto quads = job.GetSoup();
}
```

`a` 和 `b` 是同一条输入边的两个顶点索引。导向边允许反向和重复，非法边会导致输入检查失败。即使两个面共面，也能用这项设置保留切线。关闭 `preserve_sharp_` 只停用二面角识别，显式导向仍然有效。用 `options.max_faces_.reset()` 可以保留其余配置并切回自动模式。

默认二面角阈值为 60 度。连续共线的硬边允许更换分段，但必须保留转角、分叉点和连接两端的直线边链。几何投影时固定受保护的顶点。简化网格时记录顶点重编号，简化后即便二面角发生变化，原有硬边仍参与最终验收。

`max_deviation_` 用模型单位表示。零表示取包围盒对角线的 6.5% 与平均目标间距的 70% 中较小者。`max_volume_error_` 为每个闭合壳体允许的相对体积误差，默认 0.1，取值范围为 [0, 1)。精密件建议根据加工公差指定两项。不能满足时转换会返回失败。

## 有机曲面布线和重复预览

`atlas_triangles_` 可以启用单独的有机曲面重建流程。它指定各分量合计的重采样三角面数，实际采样数会随形状变化。`max_faces_` 仍限制最终四边面总数。仅调整输出上限不会改变这个模式的采样密度。需要重新分配布线时，请调整 `atlas_triangles_`。

```cpp
TrisQuad job(triangles);
QuadOptions options;
options.atlas_triangles_ = 30000;
options.max_faces_ = 20000;
options.preserve_sharp_ = false;

QuadPreview preview;
if (job.Convert(options, preview)) {
    auto first = job.GetSoup();
    options.max_volume_error_ = .02;
    if (job.Convert(options, preview)) {
        auto checked = job.GetSoup();
    }
}
preview.Clear();
```

[QuadPreview](quad-preview.h) 只保存最近一次成功的有机曲面候选、输入顶点和索引的独立快照。按位比较坐标，逐个比较索引，同时核对采样密度。修改原网格或采样密度会重新求解。已有候选超出新预算时也走完整流程，以保留按分量提前停止的错误信息。命中时仍执行输入检查和全部输出验收，包括当前的特征、体积和双向偏差限制。各编辑线程独占自己的预览对象。普通的 `job.Convert(options)` 不保留任何预览缓存。

重采样后依次求四向场、消除成对奇异点、校正旋度、积分 UV、连接等值线并整理局部网格。场内部采用 90 度阈值。原始模型的硬边和导向要求在输出时独立验收。当前模式与 `minimum_cost_flow_`、`preserve_triangles_` 互斥。存在混合面、丢失分量、退化或接触时，公开接口会拒绝输出。诊断程序 `ts-quad-atlas` 另外导出重采样、UV 和验收前的多边形，便于定位差异。[性能与一致性数据](../../../benchmark/turbo-shape/quad-atlas-results.md) 附有串并行验证和检查点复测方法。

## 异步模式

```cpp
#include <tris/quad-async.h>

TrisQuadAsync worker(triangles);
if (worker.Convert()) {
    auto quads = worker.GetSoup();
    const auto report = worker.Report();
}
```

异步对象持有输入并按值捕获参数。提交成功只表示任务已接受。`IsFinish()` 可以轮询。`GetSoup()` 和 `Report()` 都会等待当前任务，并把工作线程异常交给调用者。提交和取结果由同一个所有者线程执行。转换期间保持源网格不变。`turbo_shape_threads=n` 时同步执行相同的计算。

## 重建和验收

1. 在原始三角形上检查闭合性、顶点扇、退化和非预期接触。只移除符合平面容差且不受保护的内部三角扇。
2. 尝试恢复四边平面块。平滑、接近椭球的封闭曲面降面时可用共享接缝的六块等角网格。其他区域优先恢复已有边环，遇到奇环时通过收缩奇环继续搜索增广路径。
3. 不规则区域使用四向切向场、位置场、整数流和必要的局部分裂。未配对的三角形仅沿受影响的对边传播划分，避免悬顶点。需要简化时按二次误差收缩，冻结特征顶点。两档长宽比限制共用同一组最终验收条件。
4. 共边与对边统一分段，按每对方向上的分段乘积计入总预算。曲率大的位置缩小平滑步长。投影可能翻转面或严重降低角度质量时局部回退。
5. 检查最终单精度结果。逐条检查反向半边和顶点扇，对建模使用的实际三角分割做自交及接触检测。按欧拉特征、边界环数和有符号体积排序核对壳体，检查方向和体积漂移，并逐条核对硬边。每个角的有向归一化雅可比值必须大于 0.04。
6. 双向采样包含所有顶点、三角形边中点和重心。`source_error_` 检查输入到结果，`result_error_` 检查结果到输入。二者是采样最大距离，不能给出连续曲面 Hausdorff 距离的严格上界。报告中的 `edge_cv_`、`area_cv_` 越小越均匀，`min_jacobian_` 越接近 1 越方正。`max_aspect_` 是单个四边面最长边与最短边的最大比值。

`QuadStatus` 区分无效输入、预算、拓扑、特征、距离或体积偏差、单元畸变等失败原因。失败描述的是本次尝试，不能证明数学上不存在其他合法排布。该接口重建位置和面索引，未迁移 UV、材质、骨骼权重或纹理。

## 固定已有布线，减少形体损失

调用 [TrisQuad::Refit](quad.h) 时，把高精度三角网格交给构造函数，把希望保留的四边网格交给 `Refit`。两个模型使用相同的坐标系和长度单位。输入可以来自内核上次的结果，也可以来自其他软件。调用时不需要安装任何外部重建器。

```cpp
TrisQuad job(originalTriangles);
if (job.Refit(quadLayout, maxDeviation, maxVolumeError)) {
    auto fitted = job.GetSoup();
}
```

- 只传 `quadLayout` 时自动计算距离上限，默认每个壳体的体积误差上限为 10%。要求水密、定向、无接触的纯四边网格。混合面和不合法的壳体都会被拒绝。单纯移动顶点无法修复断开的边环。
- [双向拟合](quad-fit.cc) 将原始采样点的偏差按重心权重分给对应三角形的三个顶点，同时将布局顶点拉回原始曲面。逐边限制步长，遇到翻折就缩短移动量。按各壳体的有符号体积梯度补偿厚度，最终以单精度坐标重新检测。
- [布线验收](quad-balance.cc)分别比较边长变异系数、两种面积变异系数、最小角点雅可比值、最大边长比、直角偏差和沿线弯折。针对面积和角度分布，沿局部切平面移动顶点，避免将法向平滑收缩引入细管。各项只允许浮点舍入量级的误差。
- 只有双向采样峰值降低、两个方向各自的峰值和面积加权均方根误差都不增长且其他检查通过时才更新坐标。整步不合格时可再试三次半步。符合容差的原布局可以原样返回。调用者可用 `std::ranges::equal` 比较前后顶点是否变化。结果保留顶点编号、面顺序、面角索引、颜色与 UV。移动过顶点时会清除失效法线。
- 布线固定指连接关系固定。硬边上的点仍可移动。要求严格锁定特征线时应使用带 `guides_` 或 `preserve_sharp_` 的 `Convert`。需要原三角形的连续曲面误差上界时使用 `preserve_triangles_` 并预留每个三角形三个四边面的预算。

## 扫描件保形和环形曲面

在显式限面、关闭自动硬边和最小费用流、无导向边的闭合模型上，三角面数超过面预算两倍时，内核会在选择布线后尝试[保形校正](quad-refine.cc)。输入和结果双向投影，按三角形面积与距离分配残差。沿每条边的长度、面面积、角度和四价点转角的梯度约束位移。按相邻最短边限制步长，在受影响的局部回退不合格的面，锁定这些顶点后再按壳体校正体积。已有布局的 `Refit` 也使用这一步。

保形校正只接受两向峰值都不增加、总峰值和面积加权 RMS 都降低的坐标。另在每条边六等分形成的 28 点重心格上复核两向峰值和 RMS。维持连接关系，重新验证单精度几何、最差角点、长宽比、两种面积离散程度与边链转角。设置 `options.refine_shape_ = false` 可以跳过这次校正以加快降面预览。输出仍需通过正常的拓扑、交叉、体积和距离验收。若布线候选之间的比较受拟合影响，预览和完整转换可能选择不同的网格。

[周期网格](quad-cover.cc) 针对无边界的单个亏格一曲面。已有规则网格直接保留。对缺少完整截面、一般方案失败或得到非四价点的曲面，构造原图和对偶图的生成树，由剩余两条边定义两组独立的整数周期。用同一次稀疏分解求两组调和坐标，按内在度量约化周期基，量化两向格数和接缝位移。在原三角面内对整点做重心插值，共用跨缝顶点，重新分布面积、回投原表面并验收。若存在合格的原布局，新候选还需通过两种采样密度及布线质量对比。

当相邻三角形法向夹角达到 90°、参数翻折、整点缺失或出现冲突时，周期候选会退出。带旋转奇异点的一般曲面仍使用原有重建和保形校正。当前的周期求解只处理平移接缝，不能代表任意拓扑的全局整数参数化。

## 比较方向场候选

在关闭硬边锁、没有指定导向边、显式限面且原始三角形数大于面预算两倍的闭合扫描件上，可设置 `options.simplify_singularities_ = true`。该选项默认关闭，针对常规配对的降面路径。平面恢复、规则环带和其他已有专用方案可以提前完成重建。

[方向场处理](quad-singular.cc) 计算沿公共边平行移动时的四分之一圈跳变，在短路径上配对正负奇异点，再求解每个面的角度修正。只有奇异点总数下降才保留修正方向。原候选成功时还要比较同面数的最终输出，检查两个方向的偏差、体积、弯折、非四价点和单元质量。额外候选会增加时间和峰值内存。

这一步借鉴了 AutoRemesher 的[奇异点整理](https://github.com/huxingyi/autoremesher/blob/master/src/AutoRemesher/singularitysimplifier.cpp)。常规模式采用局部整数匹配、分段和重排。可选的有机曲面模式独立实现了全局参数化和等值线提取。与上游的逐例对照仍有分歧，尤其需要检查取整边界和多分量输入。减少方向场奇异点不保证最终连续边链变长。

## 论文、数据和设计选择

| 参考资料 | 在本模块中的用途 |
|---|---|
| [State of the Art in Quad Meshing](https://vcg.isti.cnr.it/Publications/2013/BLPPSTZ13a/QuadMeshingSurveyCGF.pdf) 与 [Practical Quad Mesh Simplification](https://vcg-legacy.isti.cnr.it/Publications/2010/TPCPP10/Tarini%20Pietroni%20Cignoni%20Panozzo%20Puppo%20-%20Practical%20Quad%20Semplification%20-%20EG%202010.pdf) | 同时考察配对、奇异点、采样密度与简化造成的形变。 |
| [Instant Field-Aligned Meshes](https://rgl.epfl.ch/publications/Jakob2015Instant) 和 [Instant Meshes](https://github.com/wjakob/instant-meshes) | 方向场与位置场分开求解，方向按四分之一圈等价。 |
| [Mixed-Integer Quadrangulation](https://pages.cs.wisc.edu/~csverma/CS899_09/bommes_zimmer_2009_siggraph_01.pdf)、[QuadriFlow 论文](https://geometry.stanford.edu/paper/qasarmfq-hznsg-18/qasarmfq-hznsg-18.pdf) 和 [项目说明](https://github.com/hjwdzh/QuadriFlow) | 参考连续场和整数一致性之间的关系。本实现把整数流用于局部匹配，分段由共边约束独立求解。 |
| [AutoRemesher](https://github.com/huxingyi/autoremesher) 和 [Reliable Feature-Line Driven Quad-Remeshing](https://vcg-legacy.isti.cnr.it/Publications/2021/PNACT21/ReliableQuad.pdf) | 硬边角度、显式特征链和局部区域分解。 |
| [Quad Layouts via Constrained T-Mesh Quantization](https://www.graphics.rwth-aachen.de/media/papers/330/QuadLayoutsViaConstrainedTMeshQuantization.pdf) 与 [QEx](https://www.graphics.rwth-aachen.de/media/papers/ebck2013_1.pdf) | 共同分段与离散提取后的有效性检查。当前未实现完整的全局 T 网格量化。 |
| [Field Smoothness-Controlled Partition](https://ustc-gcl-f.github.io/projects/FSCQ/FSCQ.html) 与 [Smart Laplacian](https://www.sandia.gov/files/cubit/15.6/help_manual/WebHelp/mesh_generation/mesh_modification/mesh_smoothing/smart_laplacian.htm) | 依据局部法向变化和角度质量限制移动。 |
| [SQuadGen](https://arxiv.org/abs/2604.27329)、[LCQRemesh](https://3dlg-hcvc.github.io/lcqremesh/) 和 [Quad Remesher 使用文档](https://exoside.com/quadremesherdata/QuadRemesher_1.1_UserDoc.pdf#page=11) | 后续需评估可编辑的长边环、关节语义、材质分区和用户引导。当前接口只提供几何和显式边约束。 |

以上为算法思想、评价方法和产品用法参考。未导入这些项目的实现或新增第三方运行时依赖。[回归数据和复现命令](../../../benchmark/turbo-shape/quad-results.md) 单独列出生成模型、公开模型和拒绝用例。
