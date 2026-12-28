# SMLib 源码与计算结果核对

已有实现和新代码均以 [NVIDIA USD BRep v1.0.1，3fd5b954](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib) 为计算基准。对照原函数的分支、求和顺序、迭代、容差、失败返回和边界行为。内存布局、分配、缓存和独立样本的并发可以调整，必须保留计算顺序与输出。SolidCore 数据和独立几何误差分别记录。流形、方向、退化和自交检查继续执行。

[声明清单](smlib-audit.csv)由 [smlib-audit.py](smlib-audit.py) 读取 [Clang 索引](../../../components/turbo-shape/doc/functions.csv) 并核对外部仓库中的源文件与符号。清单包含重载、私有函数和内部辅助函数，合计 3,684 条声明。另有 [605 项 SolidCore 接口清单](../solid-api.csv)，两张表的统计单位不同。[任务取消与进度](runtime.md)按 SolidCraft 运行时验证，未找到对应的 SMLib 原版接口，不计入 SMLib 已验证数。[平面填充与消隐调度](hatch.md)按 SolidCraft 入口核对。SMLib 的曲面 U/V 网格绘制接口没有相同的图案线族、相位和点标记约定，这批结果也单列。

| 结果 | 声明数 | 范围 |
| --- | ---: | --- |
| [轴线共轴判断](axes.md)逐位相同 | 1 | AreCoaxial 的六个投影距离判定，100,000 组输入 |
| 指定分支的样本逐位相同 | 12 | 张量面 Point、Jet、Partials、两种 SampleGrid、Insert、Split，分块、直线裁剪、两个局部直线求解入口及受限点投影 |
| 指定曲线分支的样本逐位相同 | 10 | Basis 的 Evaluate，Curve 的 Point、Jet、Sides、Insert、Split、Segment 和 UVSpline 的三个求值入口 |
| 指定投影分支的样本逐位相同 | 1 | LocalCurvePoint 的局部极小、极大和法向 |
| 积分失败时有差异 | 2 | ArcLength 和 FindParameterAtArcLength，详见 SOLID-009 |
| 组合原版调用后样本逐位相同 | 2 | PointAtArcLength 和 TangentAndCurvature |
| 积分重试后有差异 | 1 | LengthAndMidpoint |
| 样本逐位相同，算法部分迁移 | 5 | ProjectCurvePoint、ClosestPoint、FaceLineHits 和两种 IntersectSurfaceLine，含原版的解析漏解 |
| 带状方程样本逐位相同 | 4 | 未缩放分解、除法范围、组合求解和复用求解 |
| 插值分支样本逐位相同 | 8 | 两种参数生成、一次曲线原始输出、自动曲面和指定参数的四个重载 |
| 齐次参数样本逐位相同 | 2 | CurveParameters 和 SurfaceParameters 的四维重载，包含无效方向 |
| 曲线反转和直线样本逐位相同 | 4 | 原始反转数组、反转元数据、端点和位移两种直线构造 |
| 等参数线样本逐位相同 | 1 | Surface::IsoCurve 的两个方向，含内部断开和非夹持端点 |
| 端点插值及一次原始输出样本逐位相同 | 8 | 两种自动约束、四个指定参数重载、InterpolateLinear、成功解中的 EndInterpolationBasis 节点 |
| 升阶样本逐位相同 | 2 | ElevateDegree 和 Surface::ElevateDegree，原始输出包含已知的短区间误差 |
| 活动区间样本逐位相同 | 1 | Basis::Span，含两端极短区间和内部重复节点的左右极限 |
| 曲面降阶样本逐位相同 | 2 | Surface::ReduceDegreeOnce、ReduceDegree，含单次拒绝时的残差 |
| 曲线降阶样本逐位相同 | 3 | DegreeReduced、ReduceDegreeOnce 和 ReduceDegree，含公差拒绝与极短区间的计算失败 |
| 基函数极值样本逐位相同 | 2 | BasisMaximum 和 FindBasisExtrema，含失败回退，不含峰值位置参数 |
| 曲面节点移除样本逐位相同 | 3 | Surface::KnotRemovalError、RemoveKnot 和 RemoveKnots，原版超时的 14 次未计入 |
| [曲线批量插结](protected-knots.md#批量插结)样本逐位相同 | 1 | Detail::RefineSkinRow，100,000 条夹持曲线，次数 1 至 5 |
| [曲面约束删结](protected-knots.md)样本逐位相同 | 1 | Surface::RemoveKnotsConstrained，覆盖两轴及联合处理 |
| 节点移除样本逐位相同 | 4 | KnotRemovalError、RemoveKnot、RemoveKnots、RemoveKnotsConstrained |
| 组合移除样本逐位相同 | 1 | RemoveSmoothJoints 对每个原满重数接头逐次尝试移除一个节点 |
| 曲面反转原始数据逐位相同 | 1 | Surface::ReversedData 在 U 和 V 方向的原始输出 |
| 局部求解样本逐位相同 | 2 | LocalCurveMinimum、LocalCubicMinimum 的速度平方和曲率半径 |
| 三次曲线样本逐位相同 | 3 | CubicChordBound、ClassifyCubic、CubicPieces。分段使用 SolidCore 的规则组合原版判定 |
| 片体和邻接样本逐位相同 | 2 | Topology::IsSheet 和 Topology::FaceNeighbours。邻接按面取边，再按边取面，比较排序去重后的集合 |
| 外壳拆分样本逐位相同 | 1 | Topology::SeparateBodies 的嵌套和并列空腔分支，逐区域核对空腔标记与壳的面集合 |
| [圆弧和单位切向](smlib-edges.md)样本逐位相同 | 2 | RecognizeCircle 以及按原版边查询顺序组合的 EdgeTangent |
| [参数平面、控制盒及双线性求值](smlib-planes.md)样本逐位相同 | 3 | RecognizePlane、SurfacePlanarity 的原版字段和 TensorEvaluator::Position 的四控制点分支 |
| [草图全控制网检查](smlib-planes.md)组合样本逐位相同 | 1 | PlanarTensor 使用原版中点导数独立复算。与 Rust 完整调用有 14 次接受差异 |
| [有界投影](face-projection.md)组合样本逐位相同 | 1 | FaceProjection::Closest 批量重载，独立迭代使用 NVIDIA 上层求值。对照 Rust 有 90,903 次逐位差异 |
| [三维点集拟合](point-sets.md)样本逐位相同 | 1 | FitPointSet 的分类、中心、方向、间隙和半径。单侧间隙与共线分类不能证明平面有效性 |
| [有界直线求交](surface-lines.md)样本逐位相同，算法部分迁移 | 2 | IntersectSurfaceLine 的两个 SurfaceLineQuery 重载。四边 20 万次有 148 次双方共同超出模型容差 |
| [等参数线求导](surface-lines.md)样本逐位相同 | 1 | TensorEvaluator::IsoJet 的固定 U 和 V 分支，沿曲线方向求导至二阶 |
| [保存选点与相切判断](picks.md)离散结果相同，算法部分迁移 | 3 | StoredFace、StoredEdge 的长方体命中位，TangentEdge 的长方体与圆台边缘。未核对求解器原始参数 |
| [方向测量](levels.md)的长方体样本逐位相同 | 3 | LevelsAlong、LevelsAlongDirection、ReachPast 在 4,096 个长方体上的刚性变换与紧包围盒计算。仅覆盖平面直边分支 |
| [平面截面](regions.md)有差异 | 1 | PlaneSectionRegions 的 1,728 组长方体与原生交线端点对照，294 组逐位相同，其余坐标绝对差不超过 5.69e-14 |
| 有差异 | 4 | Surface::Reversed 在 2,048 次、Curve::Reversed 在 4,096 组上无法构造基函数，InterpolateCurve 在 7 组节点重数超限的输入上拒绝构造曲线，WithoutSmoothJoints 的累计位移保护在原两组中改变了 158 个结果，另有 2,182 个混合曲线结果不同 |
| [直线与线段](flush.md)样本逐位相同 | 3 | LinePlaneCrossing、LineLineClosest、IntersectSegments 的状态、参数、交点数及交点 |
| [共享 UV 平面质心](flush.md)样本逐位相同 | 1 | PlanarChart::Properties 使用 4,096 个原版端面参数域和裁剪环 |
| [长方体裁剪](flush.md)样本逐位相同 | 1 | Detail::BoxTrim::Read 的六面平面参数与 UV 曲线。20,000 个长方体共 120,000 个面 |
| [圆形裁剪](flush.md)样本逐位相同 | 1 | Detail::RoundTrim::Read 的平面、范围、节点和有理 UV 控制点，每面 61 个字段 |
| [独立建模的端面](flush.md)样本逐位相同 | 1 | BodyQuery::PlanarFaceProperties 在 120,000 个长方体面、4,096 个混合底面以及 200,000 个圆柱和圆台上下端面（含 100,000 个倾斜端面）上核对面积与质心 |
| [方向和坐标系](frames.md)样本逐位相同 | 3 | Unitize、OrthogonalFrame、OrthonormalAxes 的 100,000 组方向。公开的 X、Y 轴通过独立几何检查，辅助 Z 轴有 2,353 组与原版共同超限 |
| [锥面轴与半角](round-picks.md)指定字段逐位相同 | 3 | Detail::ConeAxis、SurfaceAxis 和 BodyQuery::ConeFace 共用锥尖与轴向，核对 20,480 张有标签的锥面。半角在两个返回该值的入口核对 |
| [跨实体边中点距离](round-picks.md)样本逐位相同，算法部分迁移 | 1 | BodyQuery::EdgeMiddleOffset 对 122,880 条长方体边逐面求最小距离。未核对一般曲面求解器 |
| [长方体面内点](piece-sides.md)样本逐位相同，算法部分迁移 | 1 | BodyQuery::FaceInternalPoint 对 2,048 个原点起始的轴对齐长方体核对六个面的三维坐标 |
| [实体切割](division.md)样本逐位相同，算法部分迁移 | 1 | DivideBody 在 9,216 组长方体上对照两个方向的 SM_BO_SLICE。面和边来源以及关联顶点的原始坐标全部相同 |
| [滚动面步进](roll-stations.md)常规交点逐位相同 | 3 | 8,000 次初始交点、223,029 次常规预测。每次比较 19 个双精度字段。后续站点给定原版当前 UV 和拟用步长，不含奇异重启 |
| [法平面迭代](roll-step.md)与[边界校正](roll-correction.md)指定分支逐位相同 | 2 | 177,002 次牛顿求解和 2,917 次选定边界候选的后续校正。分别由原版提供入参 |
| [圆柱倒圆的重建与求值](fillet-rolls.md)指定分支逐位相同 | 3 | 8,000 次直线轨迹重建、440,000 个原版圆柱位置、6,950 个搜索域与初值。未包含从实体生成轨迹及选取下一站 |
| [曲面公共法线与有向距离](surface-pairs.md)指定分支逐位相同 | 2 | SolveSurfacePair 的 400,000 次查询和 Detail::SolveRollPair 的 3,475 次倒圆内部调用。完整倒圆交线仍有差异 |
| [小型线性方程组](division.md)样本逐位相同 | 3 | Detail::SolveThree、Detail::SolveSmall 和 Detail::SolveRows 的三元、四元和五元系统各 100,000 组。核对主元警告、失败和带符号零 |
| [记录椭圆裁剪](records.md)样本逐位相同，算法部分迁移 | 1 | RecordCurve::CurvePieces 通过圆锥曲线校验的 467 组基础与 4,561 组压力样本，比较原生 SmEllipse 的次数、齐次控制点和完整节点 |
| [曲面控制网](nets.md)读取样本逐位相同 | 1 | ControlNets::Read 与 SmBSplineSurface::GetControlPointNet 直接核对三批 110,240 张样条面，含 8,660,778 个控制点和权重。诊断字段另与 SolidCore 核对 |
| [球体构造](balls.md)指定分支逐位相同 | 1 | Ball 在 14,096 个正半径球体和正交变换下对照 SmPrimitiveCreation::CreateSphere 和 SmBrep::Transform。包括两个极点、齐次控制点、经线及边容差，反射和剪切另见仿射变换组 |
| [平面片体](planar.md)指定分支逐位相同 | 1 | PlanarFaces 在 14,096 组有效边界中对照 SmBrep::CreatePlanarFacesWith3DCurves。逐面核对支撑平面的四个控制点及完整有向环序列。未覆盖全部裁剪参数和拒绝分支 |
| [多项式控制网重建](refit.md)组合分支逐位相同 | 1 | Detail::RefitNet 对照 N_SrfEvalPt 与两轮 N_FitCrvApproxKnots，4,096 组全部节点及 199,329 个控制点。不含整壳编辑 |
| [持有实体布尔及边编辑](operations.md)有差异 | 6 | 5 个入口和 1 个三边角部函数。4,095 种等距倒角选边的连接一致，坐标和质量属性仍有浮点差异。200 组圆形端口有向环一致，[126 张倒角面](results/release/rim-profiles.json)的同参数点最大距离 2.150e-12。混合集仍有 6 组倒圆的质量属性超出 1e-7 |
| [切线连续选边](chains.md)样本一致 | 1 | 19,968 次查询，按端点映射、种子方向和闭环起点对齐后的边号和方向一致 |
| [线性截面建面](rails.md)样本逐位相同 | 1 | 使用同一批已平衡接触站，1,512 张面的节点和齐次控制点逐位相同 |
| [独立圆柱倒角曲面](rails.md)容差内接近 | 1 | 从尺寸和端口独立计算，1,512 张面均有数值差异。选边重载另计 |
| [柱壁和端盖裁剪](rails.md)容差内接近 | 1 | TraceChamferRim 对照原版成品 3,024 对空间边及 UV 曲线，未纳入完整实体替换 |
| [分面属性计算](face-properties.md)存在拒绝差异 | 2 | Compute 和 ComputeSelected 均对 8 张原版面判为未闭合。其余 3,992 张面全部 63 种选择逐位一致。另有 [1,512 张倒角面](rim-integrals.md)的全字段样本。[变半径倒圆](variable-band-mass.csv)另测 4,016 张带面，3,890 张面积和体积贡献逐位一致，126 张 UV 接缝超限被拒绝 |
| [独立端口质量属性](rim-integrals.md)有差异 | 1 | RimProperties::Compute 独立生成 4,884 个面的裁剪环。1,124 组总面积、体积和重心均通过原有归一化阈值，逐面矩仍有差异 |
| [柱壁逐边容差](rim-shell.md)容差内接近 | 1 | Detail::RailZone::Check 复核圆柱接触边，最大绝对差 1.950e-11 |
| [倒角周期实体](rim-shell.md)有差异 | 1 | Detail::PeriodicTurn::Chamfer 的 1,124 个实体定向环对应，编号与质量属性仍有差异。公开操作继续单独统计 |
| [三轴分解](placements.md)样本逐位相同 | 1 | 100,000 组 3×3 矩阵逐项对照两个方向矩阵和未排序奇异值 |
| [刚体移动](placements.md)样本在容差内 | 1 | 2,048 个长方体。顶点、区域容差和计数逐位相同，面积和体积有舍入差异 |
| [仿射变换](placements.md)有差异 | 1 | 10,240 个长方体和 15,120 个球体记录。8 个固定曲面样本和 1,024 个随机圆柱在两端都生成流形。圆柱面积和体积有差异，4 个固定球体的原版积分未成功 |
| [曲面拆分与缝合](sheet-edits.md)指定字段逐位相同 | 3 | 长方体的整片翻面、按面号拆面、同源完整缝合，每项 4,032 次。只比较有向角点、自由边、拓扑计数和闭合标记 |
| [选面与删面](sheet-edits.md)有差异 | 2 | 长方体的选择与删除通过。八面体上两项操作分别拒绝了 120 个原版会保留的夹点 |
| [跨实体缝合](sewing.md)有差异 | 1 | 29,968 组中，28,976 个闭壳的所测几何字段逐位相同。20,658 组有向面环也逐位相同。8,318 组原版绕序相反，992 组原版保留开壳而本地拒绝 |
| [共面合并](merge-faces.md)有差异 | 1 | 5,120 组中顶点、顶点及边容差全部逐位相同。3,604 组有向面环相同，2,607 组通过全部所测几何字段，2,004 组同时满足两项 |
| [选面编辑](face-edit.md)外向环和顶点在容差内 | 5 | 平面移动、单面变换、拔模、全体锐边偏移及单侧加厚。未核对曲面参数和全部历史 |
| [选面抽壳](face-edit.md)有差异 | 1 | 602 组中有 18 组极薄壁仅原库返回结果，其中 17 组未通过原库流形检查 |
| [无端盖拉伸片体](swept-sheet.md)有差异 | 1 | 10 万组共 358,342 张侧壁的拓扑记录、控制点和有向顶点逐位相同。另有 4 组接触在本地拒绝，整圆为消除支持边拆成两面 |
| [平面片体编辑](planar-edit.md)指定字段逐位相同 | 3 | 独立平面建面、取消裁剪与平面偏移，共 3,840 组。仅核对支撑面控制点与逐环拓扑顶点，未覆盖一般曲面、全部 UV 及历史 |
| [选边补面](edge-patch.md)指定字段在容差内 | 4 | PatchEdges 和 PatchEdgesOnFace 四个重载。150,000 条记录中支撑面采样、有向边环和 UV 节点逐位一致，面积、重心与部分 UV 控制点有末位差异。仅覆盖单环平面分支 |
| [旋转控制网](revolved-sheet.md)样本逐位相同 | 1 | Surface::RevolveNurbs 的 100,000 次返回状态及全部成功样本的双向次数、节点和齐次控制点 |
| [旋转片体](revolved-sheet.md)存在差异 | 1 | HeldKernel::RevolveSheet 的整圈拓扑、解析面重建和危险接触处理存在差异。单列 100,440 组常规输入和 9 组边界输入 |
| [平移控制网](path-sheet.md)样本逐位相同 | 1 | Surface::TranslateNurbs 的 100,000 组次数、节点、权重及齐次坐标 |
| [路径扫掠片体](path-sheet.md)存在差异 | 2 | HeldKernel::SweepSheet 的曲线和显式 PointPiece 两种入口，100,800 组常规样本、20,160 组共线长链和 12 组边界探针。平滑曲线跟随、折返路径和接触处理仍有差异 |
| [放样控制网](loft-sheet.md)样本逐位相同 | 2 | Surface::SkinNurbs 的 100,090 次和 LoftSurface 的 20,090 次调用，均核对状态与完整控制网 |
| [放样片体](loft-sheet.md)存在差异 | 1 | HeldKernel::LoftSheet 的 100,000 组常规轮廓逐位相同。闭合圆壁采用独立接缝，另有 5 组危险几何拒绝发布 |
| [有限片体切割](sheet-cut.md)存在差异 | 1 | 6,720 组有效切割中 5,108 组有向环逐位相同。另有 3,360 组原版单面压印在本地返回未切开 |
| [按点裁剪](sheet-cut.md)样本在容差内 | 1 | 组合原版压印与有界最短距离，5,320 组保留区域，4,760 组共同拒绝，核对状态及有向环 |
| [双向裁剪](sheet-cut.md)限定样本逐位相同 | 1 | 组合两次原版操作，7,056 组保留区域和 3,024 组共同拒绝，无自动延伸 |
| [顶点倒角](corner.md)存在差异 | 2 | 组合原版四面体差集，12,000 个实体规范化后有向环相同，3 个实体的全部顶点坐标逐位相同。原始记录不同 |
| [箱体导轨](rail-seeds.md)样本逐位相同 | 1 | 从箱体起算，16,960 条导轨共 305,280 个坐标值，包括零的符号 |
| [逐边半径倒圆](mitre-support.md)限定样本在容差内 | 2 | FilletRadii 与 FilletEach 在 8,480 件轴向箱体上输出一致。仅核对两条相邻正交边，三条不同半径的边交会仍未支持 |
| [箱体双半径交线](mitre-support.md)样本在容差内 | 1 | 从导轨起算，固定 8,000 件中 11 条交线逐位一致，其余符合 1e-9 阈值 |
| [旧局部坐标交线](mitre-boundary.md)存在差异 | 1 | 保留旧分支的 293 件交线超差。其他方向仍使用此分支 |
| [倒圆面参数曲线](mitre-support.md)样本在容差内 | 1 | 4,000 张面的支撑网、范围、节点、UV 控制点和 26 个积分量均在容差内。[旧版](mitre-march.md)有 408 张面超差 |
| [给定原版裁剪区间的母线转换](mitre-support.md)样本逐位相同 | 1 | 4,000 张面共 96,000 个齐次控制点分量。独立计算区间时仅 436 张面的控制网与参数范围逐位相同 |
| [半径导数和独立截面](variable-results.md)样本逐位相同 | 2 | 6,000 个映射站点，0.05% 和 0.1% 径向公差各 1,200 组圆弧，分别核对 7,962 和 6,435 个控制点 |
| [半径样条](radius-audit.md)逐位相同 | 5 | 108,000 条一至三次样条的创建、Greville、求值、反向和插结。只统计单位区间内双方接受的输入 |
| [截面公共控制点数量](variable-frames.csv)样本相同 | 1 | 3,080 组原版接触向量，62 个非退化圆弧组的最大控制点数量均相同。仅核对该整数，曲面和闭壳另计 |
| [实际三维截面](variable-contacts.csv)样本逐位相同 | 1 | 3,080 个观测截面及[十万个旋转截面](variable-rotations.json)的初次拟合和公共宽度拟合控制点。未覆盖拟合后的端点调整 |
| [变半径直边及开链](variable-results.md)存在差异 | 3 | 612 个实体中，600 个拓扑数量与顶点匹配，质量属性仍超差。其余 12 个涉及拓扑或返回状态差异。另测[逐站开链重载](variable-chain.csv)，31 件共同成功，18 件面内点阵符合阈值。另有[1,024 组扩展对照](variable-sweeps.csv)，1,001 件共同成功，525 件双面达标。[独立种子](variable-sweep-holdout.csv)另测 1,024 组，1,006 件共同成功，477 件双面达标，本地拒绝 1 件 |
| [求交站点生成曲线](intersection-trace.csv)样本逐位一致 | 1 | 给定原版的 37,225 个站点，3,801 组空间交线和两条 UV 曲线的节点、控制点、分类及偏差均逐位一致。尚未覆盖独立求站和单点接触 |
| [物理节点间距与带面裁剪](variable-results.md#物理节点与闭环复核)指定样本逐位相同 | 2 | 95,946 组有效节点，4,800 张 U 向裁剪曲面。另拒绝原版生成的 4,054 组倒序节点。未对未裁剪延拓面启用间距调整 |
| [分段点校正](variable-step.csv)样本逐位一致 | 1 | 原版给定中心与试探参数，7,901 次步长与累计参数。[独立计算](variable-results.md#内部分段点的步长校正)仍有偏差 |
| [单侧切向](variable-difference.csv)样本逐位一致 | 1 | 160,790 次原版点对和实际步长计算。[延拓裁剪复测](variable-results.md#分段点投影与延拓裁剪)新增 74 件整件达标，4 件转为拒绝。独立求站及投影仍有差异 |
| [接触截面控制点数](variable-width.csv)样本相同 | 1 | 使用原版 220,528 组横向输入，4,058 张带面所需的最大控制点数一致。独立求交仍有 172 张不同，[整件复测](variable-results.md#单侧差分与截面测量)恢复前次 6 件退步 |
| [放大试步与回退](variable-growth.csv)样本逐位一致 | 1 | 293,537 次决策和步长，含 70,896 次无解回退。独立建体及[安全拒绝](variable-results.md#放大试步与回退)单列 |
| [反向参数累加](variable-reverse.csv)样本逐位一致 | 1 | 3,840 次反向共 41,102 个参数，仅比较相同输入站点的参数计算。[独立建体](variable-results.md#反向参数累加)仍有差异 |
| [末跨双轨控制点](variable-rails.csv)存在差异 | 1 | 独立求站后 4,058 段中 3,612 段误差 ≤ 1e−7，单侧截断分支由 0/53 提升至 50/53。另有 38 段缺原版配对 |
| [变半径节点合并](variable-skin.csv)样本逐位一致 | 1 | 4,058 段的两路补节点和合并 U 节点相同。独立重放删节点后，双向节点与 3,401,713 个控制点相同。独立建体仍有[退步](variable-skin-changes.csv) |
| [变半径站点加密](variable-stations.csv)存在差异 | 1 | 2,002 段共 109,795 个输出参数逐位一致。含延拓时新增位置有 245 段超差，切向有 254 段超差 |
| [台阶变半径圆角](round-checks.md)存在差异 | 1 | 64 组用同一条半径规律驱动。成品最大相对体积差 0.1891% |
| [G2 圆角](curvature-fillet.md)存在差异 | 1 | 148 组状态与拓扑计数匹配。11 组控制坐标误差超过 1e-9 |
| [三棱顶点退让](setback-round.md)存在差异 | 1 | 50 组中 35 组共同成功，6 组原版标记流形而本地拒绝。原版 3 个非流形结果均未发布 |
| [三棱角点](g2-corner-fillet.md)存在差异 | 1 | 60 组中 40 组共同成功，12 组只验到中间曲面，8 组共同拒绝 |
| [环边凸缘](lip.md)存在差异 | 1 | 用原版布尔组合得到 96 个对照体。面积和体积均在 1e-8 内，全部拓扑计数不同 |
| [溢出消边](removing-results.md)存在差异 | 2 | 直接与持有体入口共用 434 个输入。NVIDIA 没有 WR-634 扩展，标准倒圆接受 5 个，其中 3 个超差。SolidCore 扩展单列 |
| [平面直轨桥接](bridge-smlib-results.md)样本容差内一致 | 1 | HeldKernel::BlendBetween 的 576 件轴向等阶 G1 至 G3 桥面逐位一致。另 288 件倾斜支撑独立建体后 132 件逐位一致、156 件容差内。统一实际输入后 288 件逐位一致 |
| [投影后距离复测](variable-gap.csv)有差异 | 1 | 31,405 次单条投影中，推算边容差逐位相同 31,144 次。另用[交叉重放](variable-cap-cross.csv)核对 8 条原版端盖的第二次投影实参 |
| [投影参数容差](variable-tolerance.csv)样本逐位一致 | 1 | 31,716 次从多项式支撑面重算两个方向的容差，另有 702 次 U 节点倒序被拒绝 |
| [等参线和带面边界](variable-iso.csv)有差异 | 2 | 单解投影匹配 23,164 次，另有 5 次需要查询接缝对侧。3,890 张带面的有向环和积分逐位一致，126 张拒绝 |
| [接缝另一侧](variable-iso-seams.csv)样本逐位一致 | 1 | 4 个模型的 5 对线性裁剪曲线及误差值，限非短截面的自然接缝 |
| [独立投影和 UV 裁剪曲线](variable-schedule.csv)有差异 | 1 | 94,525 次试探、94,123 次精度检查、8,246 条完整曲线逐位一致。原版另输出 242 条倒序输入曲线和 2 条强制接纳超差段的曲线，本地拒绝 |
| [投影首点与启动](variable-origin.csv)有差异 | 2 | 8,547 组合法输入的各阶段 UV 逐位一致，279 组倒序节点拒绝。限单参数域的非周期多项式支撑面 |
| [投影取侧](variable-frame.csv)样本逐位一致 | 1 | 从空间样条独立求首个 UV，94,525 次取侧与全部偏导向量逐位一致，包含 885 号的全部 48 次 |
| [连续试探与回退](variable-frame-restore.csv)有差异 | 2 | 94,525 次预测及局部解逐位一致。2,587 次倒序节点拒绝，796 号 6 次原版沿用中点的三维属性。本地恢复完整候选状态 |
| [投影终点局部求解](variable-next.csv)有差异 | 1 | 给定原版起点 UV、速度及单侧曲面导数，94,525 次二阶预测与局部最小化逐位一致。倒序节点导致 2,587 次拒绝。默认取侧的起点导数另有 3,487 次差异 |
| [偏移切向与投影速度](variable-velocity.csv)样本逐位一致 | 2 | 给定原版基面导数，138,351 次切向与极点修正前的速度一致。另有 24,594 组向量分支测试。未验证非零偏移极点恢复 |
| [投影段精度](variable-accuracy.csv)有差异 | 1 | 94,123 次细分决定与误差逐位一致。原版接受的另 2,550 次涉及倒序节点，本地拒绝 |
| [投影曲线拼接](variable-drop.csv)样本逐位一致 | 1 | 给定 95,406 个原版投影段，8,490 条普通连续 UV 曲线的次数、节点和齐次控制点逐位一致。独立生成投影段的测试单列 |
| [独立求端盖站点](variable-cap-march.csv)存在差异 | 1 | 3,758 条中 2,752 条在 1e−7 内，492 条站点数不同，514 条数值超差。限正交平面端盖 |
| 未独立核实 | 3,431 | 含既有实现、辅助函数及缺少直接参考的接口 |

[带面倒角](carry-results.md)分开记录直接调用与延拓后裁剪。[显示计划](display-plan.md)核对张量点与偏导，独立生成的网格顺序和计数仍有差异。[逐面拼装](assemble-checks.md)使用 SolidCraft 的规范编号与历史语义。这三项的组合对照未计为相应 SMLib 整体接口已通过。

`reviewed-branch` 仅表示对照过所列分支的源码。`bit-equal-samples` 限于报告中的有限输入。两项均不证明完整函数等价。没有参考入口时保留未核实状态。固定版本中未找到等价的 DXF 路径写出接口，[路径记录对照](dxf.md)仅用于 SolidCore 行为验证。当前[全局求交](surface-lines.md)仍有两边共同的解析漏解。

## 拓扑编号、片体和邻接

[拓扑三方对照](topology.md)覆盖 704 个 SMLib 原语和 2,048 个面。原生句柄转规范编号使用 SolidCraft 的 kernel-api 定义，另有 100,000 份压力记录和一个 102,400 面闭合拓扑。没有 SMLib 直接对应入口的编号方法仅计入 SolidCraft 对照。[材料区域接触](contacts.md)也按此口径记录，新增两个重载和五个内部函数。

[外壳拆分对照](parts.md)使用 240 份 NVIDIA 原版拓扑，核对 480 个结果实体及其 1,832 个区域。按材料位置提取和独立快照组合使用 SolidCore 记录接口单独验收。

## 曲线局部求解和分段

[原版分支与独立复核](smlib-properties.md)记录 208,384 次局部求解和 113,312 条分段输入。原版有 8 个半径结果与独立奇异性检查冲突。CubicPiecesChecked 单列 SolidCore 的分段对照。

## 已有曲线反转与直线

[90,112 组对照](smlib-orientation.md)覆盖非单位域、非夹持端点、内部重节点、极短区间、溢出和退化直线。原始反转数据与 SMLib 相同。4,096 组反转结果的原始节点无法构成有效基函数。建模路径还会拦下区间合并、端部支撑不符和重合端点。SolidCore 用负参数的分支单列。

## 曲面反转

[曲面反转对照](smlib-reversal.md)比较 14,340 张曲面的两种反转方向。28,680 次原始输出与原版原地、新建两条路径均逐字节一致。建模检查接收 23,048 次。其余输入包含无效基函数、区间合并或端部支撑不一致。法向、焊接顶点邻域和三角形绕序另有回归检查。

## 已有曲面等参数线

[等参数线提取](smlib-iso.md)改为原版的逐次节点插入，合计 163,840 次，旧版 111,613 次不同，修正后原始结果全部相同。5,120 次共同拒绝。另有 2,020 个非夹持端点的原始输出偏离实际边界，建模使用的 IsoCurveChecked 均已拦截。

## 张量曲面降阶

[曲面降阶对照](smlib-tensor-reduction.md)覆盖 36,864 张曲面的 110,592 次调用。两端的原始记录逐位相同。独立检查发现 2,106 次非正权重和 250 次位移超限。验收入口只保留通过检查的原始结果，不计入原版一致性数量。

## 张量曲面移除节点

[曲面移除对照](smlib-tensor-removal.md)发起 106,752 次调用，106,738 条返回记录逐位一致，14 次原版超时。原始结果中有 1,503 次零移除却改变了控制点、265 次采样位移超限和 51 次非预期无结果。额外的几何验收单独统计。

[保护导轨结点对照](protected-knots.md)对 12,288 张曲面分别执行 U、V 和双向约束删结。36,864 次返回状态、控制网尺寸及 41,520,987 个数值字段均与原版一致。实际删结的 15,905 次另查了 4,089,095 个位移采样点，未见超限。完整倒圆的差异在[逐站拟合记录](variable-results.md)中另列。

## 已有接头光顺和新增节点移除

[节点移除对照](smlib-knots.md)的 118,784 条原始记录逐位相同。独立检查发现 70 次位移超限，192 次调用改变受约束的一阶导数。两个实现还有 637 次非预期无结果。验收函数独立于原始计算，已有的累计位移保护接口单独列为有差异。

[长曲线与混合接头复测](smlib-knots.md#长曲线与混合接头)重放已有的 16,384 条曲线并新增 4,104 条。原始结果均与 SMLib 逐位一致。20,488 条曲线中有 248 条原始结果在采样点超过单次移除的公差。累计位移保护改变 2,340 条结果，未观察到采样超限。

## 已有平面降阶和新增空间曲线降阶

[降阶对照](smlib-reduction.md)覆盖 111,488 次调用，含 29,069 次两边均无结果。单次空间降阶还核对了原版残差。两边均有 1,338 次权重或位移异常以及 160 次非预期无结果。两个带位移检查的入口单独验收，未计入原版一致性数量。

## 已有曲线升阶和新增张量面升阶

[升阶对照](smlib-elevation.md)直接对照 58,592 次调用，含 3,024 次共同拒绝。两边均返回结果的样本中，7,837 次采样位移超限或权重非正。额外的公差验收入口不改变升阶算法，仅返回经过位移上界检查的结果。它没有独立 SMLib 入口，未计入逐位对照数量。

## 带状求解与全局插值

[带状方程](affine.md)单独比较 20,000 组未缩放的原位 LU、784 组除法检查和 100,011 组完整求解，输出均逐位相同。完整求解外层仍执行 SolidCore 的缩放和正主元检查。分解对象的构造过程尚未独立核对全部状态。

[端点插值与齐次参数](smlib-end-fit.md)记录 112,640 组端点和插值测试、11,520 组内部节点定向回归与 30,720 组四维参数化。原始结果逐位一致，独立检查发现 23,540 组权重、节点或采样位置问题。

[曲线和曲面插值](smlib-interpolation.md)在 30,240 组中有 30,233 组公开结果逐位相同，7 组一次曲线的原始结果相同但构造状态不同。独立代回另发现 484 组误差超限，其中 254 组在 65 位十进制复核时仍超限。

## 既有曲线实现

[曲线投影](smlib-projections.md)核对 330,000 次局部和 140,000 次全局查询，输出逐位相同。独立采样发现普通曲线有 200 个返回距离超过已知上界的反例，两边的编号完全相同。

[曲线测量](smlib-lengths.md)共核对 24,498 条记录。SOLID-009 修复后，23,723 条记录逐位相同，775 条有差异。771 条原版长度低于独立弦长下界，另有 4 条只改变了中点或反求参数。清单中 `composed` 表示用多个 SMLib 调用组合得到参考结果。独立测试发现原版及本地版本都存在弧长低估、定位偏差和超程误报。

[曲线核对报告](smlib-curves.md)对照了 20,000 条曲线、两个独立随机种子的 54,388,617 个双精度数值。曲线和曲面共享基函数表的存储实现，分别保留两套参考算法的除法与乘法顺序。共用实现更新后重新运行了张量面逐位测试，差异为零。独立的切分接缝检查仍有下述 13 次导数超限。

## 已有区间选择和曲面端点求导

[原版 N_BasisFindSpan](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L1429) 在域端比较 `U[i+1] < U[i] + 1.e-12`，域内按指定的左右极限二分查找。[Basis::Span](../../../components/turbo-shape/solid/nurbs/basis.cc) 现已按此规则计算。原先仅曲线求值单独处理极短区间。张量求导在端点不再直接沿用上次访问的极短区间。实际裁剪、插入和区间包围仍保留所有非空区间，避免丢失曲线段。

[测试驱动](../solid-compare.cc)直接调用 SMLib，使用一至十六次张量面、非单位权重、阈值相邻浮点数、连续极短区间和重节点。每张面按两个参数方向各取 10 个位置，双侧查询区间索引，另在 100 个网格点比较点坐标及各阶偏导。下表的导数差异按一阶单点、一阶网格、二阶单点、二阶网格和四阶偏导各自统计。失败的整张面只比较失败状态和编号，未比较首个失败点及其余位置。

| 输入 | 区间差异 | 纯位置差异 | 每种导数入口的差异 | 每种导数入口失败面数，本地 / 原版 |
| --- | ---: | ---: | ---: | ---: |
| [修正前 512 张](results/release/smlib-spans-before.json) | 1,390 / 20,480 | 0 / 51,200 | 6,682 / 51,100 | 0 / 1 |
| [修正后 512 张](results/release/smlib-spans.json) | 0 / 20,480 | 0 / 51,200 | 0 / 51,100 | 1 / 1 |
| [独立种子 1,024 张](results/release/smlib-spans-holdout.json) | 0 / 40,960 | 0 / 102,400 | 0 / 101,800 | 6 / 6 |

**原版端点位置存在两种计算结果。** [N_BasisEval](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L2838) 在端点直接给出首末控制点系数，而 [N_SrfBasisDerivs](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfNurb.cpp#L259) 会跳过极短区间，从另一段多项式外推。两批特意构造的压力输入中，152,900 个可比点有 18,845 个位置偏差超过 1e-9，最大约 9.45e24。这是原版两条求值路径之间的差异。原始求值保留各自结果。串行、oneTBB、ASan 和 UBSan 构建重放 512 张面，原始记录和失败编号均相同。[裁剪面组壳](../../../components/turbo-shape/solid/topo/patch-shell.cc)和[自适应网格](../../../components/turbo-shape/solid/tessellation/adaptive-grid.cc)在端点区间不一致时拒绝发布，可能保守拒绝几何上仍然可用的输入。[回归测试](../solid-patch-test.cc)检查缓存命中、极短区间裁剪、网格为空和实体历史不变。

按[构建说明](README.md)生成两端驱动。以下命令检查逐位结果和失败集合，附加 `--strict-shape` 后两批都会因上述位置偏差返回 1。

```sh
python3 -B "$SUITE/smlib-spans.py" "$OUT/serial" "$OUT/smlib" "$OUT/smlib-spans.json"
python3 -B "$SUITE/smlib-spans.py" "$OUT/serial" "$OUT/smlib" "$OUT/smlib-spans-holdout.json" --count 1024 --seed 97631
```

## 已有张量面实现

- [NL_SrfNurb.cpp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfNurb.cpp#L259) 的 `N_SrfBasisDerivs` 和 `N_ComputeDerivativeMatrixSpec` 先计算分母导数和有理基函数，再对笛卡尔控制点按 U 外层、V 内层累加。此前的实现先收缩一列，再对齐次结果求导。原随机集共有 2,027,520 个双精度分量，旧版逐点结果有 1,694,233 个分量与直接调用 `N_SrfDerivs` 的结果位型不同。
- [TensorEvaluator](../../../components/turbo-shape/solid/surface/tensor-evaluator.cc) 将活动控制点按上述次序连续存储。一、二阶网格按 32 列复用基函数。四阶偏导保留三角表，按原版次序递推 15 个有理基函数分量，单个点的各项累加顺序保持不变。Clang 在此翻译单元关闭浮点乘加收缩，对照程序使用 `-ffp-contract=off`。
- [NL_SrfTool.cpp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfTool.cpp#L68) 的 `N_SrfInsertKnot` 和 `N_SrfSplit` 使用 `alpha` 和 `1 - alpha`，按 `N_Combine2CPts` 的乘加顺序更新齐次控制点。[Refinement](../../../components/turbo-shape/solid/nurbs/refinement.cc) 已采用此顺序。C++ 的 Split 仍分别构造两侧，尚未验证所有断点及非夹持情形。曲线插结和切分的对照数据单独列在曲线报告中。
- [零阶位置](../../../components/turbo-shape/solid/surface/tensor-point.cc)使用 `N_BasisEval` 的端点分支和先除后乘顺序。按 V 再 U 累加齐次控制点，最后乘以权重的倒数。单点、零阶 Jet 和零阶网格各自对照 `N_SrfEvalPt`。相同位置在求导路径和纯位置路径上的末位可能不同。
- 核对范围限于正权重、夹持张量面的域内输入。解析面、奇异点重采样、周期域外推及异常输入仍需独立对照。

## 两类检查

[张量面记录](results/release/smlib-tensors.json)逐个比较双精度位型，先检查数据长度及有限性。随机集含 1,024 张曲面、112,640 个采样点，次数 1 至 16，含非均匀节点、重复节点和较大平移。两个方向均在参数 0.375 处插结并切分，比较原面、插结面、左右子面的节点和全部齐次控制点。另有 16 张接缝测试面、2,176 个接缝点和五套 256 × 256 网格。30 组参考数据共有 44,070,643 个双精度数，含长度字段及重复的原始数据，所有对应输出逐位相同。

[求导专项记录](results/release/line-jets.json)另以种子 94041 在 20 种次数组合上运行 100,000 组查询，含重节点、相邻浮点值和跨区间访问。通过真实的 `SmBSplineSurface::Evaluate1stDerivatives` 与 `Evaluate2ndDerivatives` 核对 1,350,000 个双精度分量，包括正负零。当前样本逐位一致。

**切分前后仍有导数误差。** 对同一参数下编辑前后位置、一阶及混合偏导的独立比较保留原阈值。原版 SMLib 与此实现均在 1,632 次比较中有 13 次导数超限，全部来自 U 三次、V 十四次的 128 × 129 控制网。最大位置差约 7.14e-14，最大一阶差约 4.33e-10，最大混合偏导差约 3.38e-7。[独立测试](../solid-test.cc)检查位置、记录超限数并核对从原版生成的 32 组接缝摘要。加 `--strict-shape` 时 [完整对照脚本](smlib-tensors.py) 会因这 13 次超限退出 1，保留每个超限样例。单独检查两边原始输出时逐位一致。

## 曲面分块与局部求交

[分块报告](results/release/smlib-cells.json)来自 [smlib-cells.py](smlib-cells.py)。原版直接遍历 `SmSurfaceCache`。在 1,024 张随机面上，583,834 个叶节点按实际访问顺序逐个比较，无排序。每个节点比较四个参数边界、六个世界坐标边界、九个坐标轴分量和六个定向区间端点，另有六次直线裁剪，每次记录两个参数，未命中写两个零。3,503,004 次裁剪中有 2,018,120 次命中，全部 21,601,858 个双精度值逐位相同。双二次屋顶另有 8 个节点和 48 次裁剪。

[分块实现](../../../components/turbo-shape/solid/query/surface-cell.cc)以 `sm_DecomposeSrf`、`SmCacheMgrSrf`、`TestAgainstTolerances`、`BuildTreeTop` 为依据。对照包含父节点坐标轴复用、弦高、转角和多节点顺序。裁剪调用对应 `SmExtent3d::IntersectLine` 与 `SmPseudoBox::IntersectLine`，两种容差均为 1e-5。全局求交已使用同一曲面共享的分块缓存。进入叶片后按原版次序处理局部求解、法向范围、端点投影和候选合并。受限点投影在 100,000 条记录中逐位一致。全局孤立点与区间同时逐位一致的记录为 100,000/100,000。另用不同种子对照四条边界上的 40,000 个重合查询，孤立点和重合区间端点均逐位一致。另有 [1,024 个原始屋顶实体](results/release/roof-lines.json)的孤立点全部与原版逐位相同，两边都漏解 126 个实体。详见[直线求交报告](surface-lines.md)。

## 性能

下表为本机 Release 串行 256 × 256 二阶网格耗时，单位毫秒。各执行六次，排除第一轮后取中位数。SMLib 在同一进程中逐点调用 `N_SrfDerivs`，批量接口可复用输入参数。时间仅包含计算和结果存储，所有输出先经二进制核对。

| U、V 次数 | SMLib 逐点 | C++ 逐点 | C++ 批量 |
| ---: | ---: | ---: | ---: |
| 2 | 12.367 | 7.152 | 3.143 |
| 3 | 19.803 | 10.165 | 5.029 |
| 5 | 40.880 | 18.851 | 10.701 |
| 8 | 84.713 | 40.141 | 24.370 |
| 16 | 281.937 | 120.796 | 85.729 |

二阶求导逐点约为 SMLib 的 1.73 至 2.33 倍，批量相对原版逐点约为 3.29 至 3.94 倍。纯位置逐点在 2、3、5、8 次面上比 SMLib 慢，16 次面快约 14%。纯位置批量复用同一行的齐次列和每 64 列的基函数。该结果不能推广到散点。整体 10 倍性能目标尚未达到。

[分配测试](../solid-allocations.cc)在同一张双七次面上重复构建 125 个分块并复用输出容量。改为按递归层复用控制网后，普通 C++ 堆分配请求从每轮 1,003 次降到 40 次。三组交替测试，每组 31 次，组内和组间均取中位数，耗时从 0.485 毫秒降到 0.356 毫秒。基线为本轮优化前调用 Surface::Split 的 C++ 实现。

## 重放

按 [README](README.md) 准备 `OUT`、`SUITE`、`SOLIDCRAFT` 和 `USD_BREP`，构建独立程序。最后三个严格检查当前会返回 1，应分别执行并查看各自的输出文件。

```sh
python3 -B "$SUITE/fixtures.py" "$OUT/data"
python3 -B "$SUITE/build-reference.py" "$SOLIDCRAFT/solidcore" "$USD_BREP/source/SMLib" "$OUT"
python3 -B "$SUITE/smlib-tensors.py" "$OUT/data" "$OUT/serial" "$OUT/smlib" "$OUT/smlib-tensors.json"
python3 -B "$SUITE/smlib-cells.py" "$OUT/data" "$OUT/serial" "$OUT/smlib" "$OUT/smlib-cells.json"
python3 -B "$SUITE/local-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/local-lines.json"
python3 -B "$SUITE/local-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/projected-lines.json" --projected
python3 -B "$SUITE/local-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/point-min.json" --point
python3 -B "$SUITE/roof-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/roof-lines.json"
python3 -B "$SUITE/line-jets.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/line-jets.json"
python3 -B "$SUITE/boundary-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/boundary-lines.json"
python3 -B "$SUITE/smlib-curves.py" "$OUT/curve-serial" "$OUT/smlib-curves" "$OUT/smlib-curves.json" --shape --timing
python3 -B "$SUITE/smlib-curves.py" "$OUT/curve-serial" "$OUT/smlib-curves" "$OUT/smlib-curves-holdout.json" --shape --seed 99371
python3 -B "$SUITE/smlib-lengths.py" "$OUT/length-serial" "$OUT/smlib-lengths" "$OUT/smlib-lengths.json"
python3 -B "$SUITE/smlib-lengths.py" "$OUT/length-serial" "$OUT/smlib-lengths" "$OUT/smlib-lengths-holdout.json" --seed 89761
python3 -B "$SUITE/smlib-lengths.py" "$OUT/length-serial" "$OUT/smlib-lengths" "$OUT/smlib-lengths-edges.json" --edges
python3 -B "$SUITE/smlib-lengths.py" "$OUT/length-serial" "$OUT/smlib-lengths" "$OUT/smlib-lengths-timing.json" --count 1024 --runs 6
python3 -B "$SUITE/smlib-audit.py" "$USD_BREP/source/SMLib" "$OUT/smlib-audit.csv"
python3 -B "$SUITE/roof-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/roof-lines.json" --strict-shape
python3 -B "$SUITE/smlib-tensors.py" "$OUT/data" "$OUT/serial" "$OUT/smlib" "$OUT/strict-shape.json" --strict-shape
python3 -B "$SUITE/surface-lines.py" "$OUT/generator-serial" "$OUT/body-reference" "$OUT/smlib-lines" "$OUT/surface-lines.json"
```

清单生成器读取仓库中已保存的结果。更新清单前先核对新结果和源码版本。常规 [compare.py](compare.py) 也要求随机集和规则网格的 C++ 输出与 SMLib 逐字节相同。
