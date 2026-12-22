# 文件交换与建模能力对照

## 文件范围

[SolidCraft 注册表](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/io/src/formats.rs) 有 27 条记录，20 条带导入路径，16 条带保存或导出路径。后一个数字包含原生设计和图纸的保存。本地有 14 条相关实现，全部按部分支持记录，另有 13 条待实现。一个扩展名可以对应多个命令，如 3MF 和带面标记的 3MF。用 [逐项清单](../../../../benchmark/turbo-shape/solid/formats.csv) 核对读写方向和当前实现。[文件手册](https://docs.solidcraft.io/guide/files.html) 还列出翼型 DAT 和图片资源等用法。

| 数据 | 当前 `solid/io` 可用范围 | 未对齐或需要另行验证 |
| --- | --- | --- |
| STEP、STP | 独立 B 样条曲线和曲面、球面、环面。另读写直边平面闭壳、[分片圆柱与同心空心轴](../../../../benchmark/turbo-shape/solid/cylinders.md)、[多台阶圆柱](../../../../benchmark/turbo-shape/solid/profiles.md)、[圆台和阶梯锥孔](../../../../benchmark/turbo-shape/solid/tapers.md)、[有理旋转面闭壳](../../../../benchmark/turbo-shape/solid/revolutions.md)和带空间样条边的[张量积曲面闭壳](../../../../benchmark/turbo-shape/solid/patches.md)，读取多边形闭壳，处理通孔、多个独立实体及长度单位，支持[曲边裁剪的圆柱与圆锥](../../../../benchmark/turbo-shape/solid/walls.md)，可同时读写独立圆盘与同心圆环面片，支持[嵌套装配与实例定位](../../../../benchmark/turbo-shape/solid/assemblies.md)，见[交叉测试](../../../../benchmark/turbo-shape/solid/step.md) | 一般周期接缝、斜切圆柱与任意裁剪锥面、通用曲面裁剪、多壳空腔、混合装配与开壳、图层、完整名称与外观及完整 AP203、AP214、AP242 覆盖 |
| IGES、IGS | 读 100 圆弧、110 线段、126 曲线和 128 曲面。写 126 和 128，保留参数与权重，按毫米标注 | 变换矩阵、非默认分隔符、单位换算、裁剪、缝合、实体与属性 |
| DXF | ASCII 模型空间直线、圆、圆弧、轻量多段线和样条。以 SPLINE 写出曲线 | 图块、标注、视图投影、隐藏线和展开图 |
| XYZ、PTS、ASC | 文件及内存读写，双精度位置，可带强度、RGB 或两者。PTS 写首行数量 | ASC 高程栅格不适用。最多 500 万点。坏行或计数不符整次失败，未复现上游跳行和均匀抽稀 |
| PCD | [PCD 0.7](https://github.com/PointCloudLibrary/pcl/blob/master/doc/tutorials/content/pcd_file_format.rst) 的 ASCII、小端二进制、LZF 压缩分列数据。写小端二进制，标量属性转双精度 | 按 XYZ 位置取点，RGB 与 RGBA 都取 RGB，忽略扫描仪位姿与填充。未支持多值属性、无效点跳过、组织行列和原始字段类型恢复 |
| PLY | 读无面的 ASCII 和大小端二进制点云，写小端二进制。保留命名标量、位置和 RGB | 颜色归一化到 8 位。多边形模型使用 [SoupIO](../../soup/io/README.md) |
| STL、OBJ | STL 文本和二进制均可读写。OBJ 可读写多边形、线段、顶点法线、颜色和角点 UV | STL 不携带 UV。OBJ 未保留材质、分组与分裂法线。非三角形需先显式三角化再转入三角形格式 |
| 3MF | 单模型部件、存储或 DEFLATE、校验和、单位和组件实例变换。普通写出单个网格 | 还原为展开后的单精度位置和索引，未保留实例树、外观或多部件关系 |
| [带面标记的 3MF](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/docs/formats/3mf-face-tags.md) | 多个对象、UTF-8 名称、双精度位置、每个对象的原始面数与逐三角形面索引。普通 3MF 路径可重读几何 | 从调用方接收已焊接网格和面标记，未自动缝合、修补 T 形连接、生成实体持久面名或检测自交。普通读取不恢复标签 |
| glTF、GLB | 读写内嵌缓冲区和 GLB。读静态节点变换、三角形、条带和扇形。写单一三角网格 | 源数值和坐标轴保持原样。尚缺外部 BIN、米和模型单位之间的转换、坐标系自动转换、场景层次与材质 |
| 设计与装配 | STEP 零件定义、重复实例、装配层级及整体质量属性 | SC、SCPRT、SCASM、旧版 SOLIDCRAFT、SCDWG、JSON，需保留版本、引用、资源、特征和恢复能力 |
| 其余导入和导出 | 见逐项清单 | FCStd、3DM、KiCad、OpenUSD、机器人描述、SVG、E57、DAT、图纸和图像资产等 |

除 3MF 按毫米转换外，独立几何使用源坐标数值，调用方要保证跨格式的单位一致。不同表达之间不自动降级，例如带曲面的文档写入 DXF 时返回失败。读到一组曲面不能证明其闭合或适合打印。只有完成拓扑构建、定向、缝合、自交和容差检查后才可宣称实体导入。

[文件交换验收报告](../../../../benchmark/turbo-shape/solid/io-report.md) 逐项标出外部读取器、独立解析、采样误差、耗时、限制及修复记录。

[SolidCore 原始 STEP 样本](../../../../benchmark/turbo-shape/solid/results/release/step-corpus.csv) 按 12 个文件路径逐个测试。当前 C++ 完整导入并通过原版复读的有 11 份。原版默认读取器读入 8 份，启用上游测试拟合器后读入 11 份。额外三份包含带鼓包的锥壁和两份内容相同的圆角件。[圆角件整件回归](../../../../benchmark/turbo-shape/solid/fillets.md)逐面验证了两条路径的周期缝拆分、空间边、面积、体积、网格和导出。重复边样本在两端均被拒绝。样本包含同一几何的不同版本，不能据此推算生产文件兼容率。

## 对照方法

- 已有和新增的计算路径都以 [SMLib 源码与逐位核对清单](../../../../benchmark/turbo-shape/solid/smlib.md) 为准。分别记录算法、边界行为、原始输出和独立几何误差。仅容差内一致、缺少参考入口或未复测的路径均不计入完整等价。
- [SolidWorks 建模流程对照](solidworks.md) 用具体零件和失效场景检查端到端能力。
- [内核接口](../../../../benchmark/turbo-shape/solid-api.csv) 记录 45 个公开 trait 的 605 个方法。目前 407 项列有部分对应实现，198 项待逐项核对。接口调用、几何计算和实体操作分别验收。
- [方向测量和拉伸选面](../../../../benchmark/turbo-shape/solid/levels.md)覆盖 7 项 Measures 方法，适用于直边平面闭壳。曲边、曲面、圆孔和圆角的拉伸分析仍待补齐。
- [拓扑编号与邻接](../../../../benchmark/turbo-shape/solid/topology.md)核对原生编号、遍历方向、片体和相邻面。支持多区域记录的编号。实体构造仍要求已验证的单闭壳。
- [点集拟合、折线简化和变宽带接触](../../../../benchmark/turbo-shape/solid/point-sets.md)覆盖 3 项。拟合以 NVIDIA 为准，保留共线分类和单侧误差的限制。
- [受限曲面求交](../../../../benchmark/turbo-shape/solid/surface-lines.md)增加 UV 子域、有向距离和射线。四边偏移查询与 NVIDIA 逐位相同，两批 20 万次中仍有 148 次双方共同超过模型容差。未计入新增 trait。
- [实体面的局部投影与参数方向](../../../../benchmark/turbo-shape/solid/face-projection.md)覆盖 2 项查询及 1 项批量持有对象接口。参数框内的解可以落在裁剪孔内，局部收敛不保证全局最短距离。
- [实体面的平面性与草图选面](../../../../benchmark/turbo-shape/solid/smlib-planes.md)区分原始 UV 参数、解析标签及控制网平面性。记录了与 SolidCore 草图判定有差异的输入。
- [实体边曲线](../../../../benchmark/turbo-shape/solid/smlib-edges.md)支持保留参数区间、查询点和单位切向、识别圆弧并保留原始样条。
- [贴合接触](../../../../benchmark/turbo-shape/solid/flush.md)返回工具面质心。10 万对实体的接触数量与原版相同，12 万个独立构造的长方体面与 NVIDIA 的面积和质心逐位相同。圆柱和圆台仍有浮点差异。
- [材料区域接触](../../../../benchmark/turbo-shape/solid/contacts.md)按区域对返回共点、共边或共享面记录。独立实体只识别点和边的精确副本。
- [实体分组与拆分](../../../../benchmark/turbo-shape/solid/parts.md)覆盖独立闭壳的组合与分组、嵌套区域的拓扑选取和 SMLib 外壳拆分。多壳空腔仍不能直接构造为一个可编辑的 Body。
- [壁厚扫描和快照选取](../../../../benchmark/turbo-shape/solid/selection.md)补充 2 项探查方法和 20 项持有对象方法。覆盖平面直边裁剪和内置回转体，尚缺通用自由曲面、任意裁剪和外部记录的全部容差语义。
- [实体与裁剪面查询](../../../../benchmark/turbo-shape/solid/query.md)对应 22 个 `Queries`、4 个 `TrimmedFace`、6 个探查及材料分类方法，另有 12 个 `HeldQueries` 方法共用同一快照实现，未单独验证 Rust 持有对象调度。[自由曲面求交](../../../../benchmark/turbo-shape/solid/surface-lines.md)已接入完整自然域的正权重张量面。一般裁剪面、弱曲率近切与部分重合的边界情况仍待对齐。
- [可展面、截面与曲面查询](../../../../benchmark/turbo-shape/solid/develop.md)覆盖 `Developables` 的 13 项、`Sections` 的 2 项与 `Probes` 的 5 项。记录 8 条圆锥展开与 286 次平面投影差异。壁厚扫描另见快照选取对照。
- [仿射变换和轮廓](../../../../benchmark/turbo-shape/solid/affine.md)新增 `Affine` 的 38 项部分对应。带状方程同时对照 NVIDIA SMLib，边界拒绝与数值解分开统计。
- [草图几何与截面](../../../../benchmark/turbo-shape/solid/sketch.md)新增 `Planar` 的 25 项部分对应。每项各有 20,000 次对照。零长度方向在垂直判断上的差异单独记录。
- [有理边界](../../../../benchmark/turbo-shape/solid/rims.md)和[解析曲线](../../../../benchmark/turbo-shape/solid/analytic.md)新增 4 项部分对应。边界核对证明状态、上界与预算，椭圆最近点仍有参数或坐标差异。
- [曲线拼接与重建](../../../../benchmark/turbo-shape/solid/joints.md)新增 9 项部分对应。平面 Bézier 链只对照了分组、方向与特定条件下的拼接结果。升阶作为附加测试，没有重复计入方法数。
- [SolidCraft 命令](../../../../benchmark/turbo-shape/solid/solidcraft.csv) 对应[功能目录](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/docs/features.md) 的 55 个领域、1,004 条命令，含 45 条上游计划项。其余 959 条中，54 条已标注部分相关的内核计算路径，905 条待逐项核对。应用命令还涉及界面和状态管理，不能据此推算整体完成比例。
- [Plasticity 对照清单](../../../../benchmark/turbo-shape/solid/plasticity.csv) 按公开手册的四个目录逐项核对。合计 156 个条目，包括分派命令。19 个条目已有部分底层计算，其余 137 个尚缺对应路径。这个计数不代表完成度。公开的[前端工程](https://github.com/nkallen/plasticity/blob/master/package.json) 版本早于[现有发布版本](https://github.com/nkallen/plasticity/releases)，对齐依据采用功能手册。

| Plasticity 手册目录 | 条目 | 部分相关 | 当前主要缺口 |
| --- | ---: | ---: | --- |
| [构造与测量](https://doc.plasticity.xyz/tool) | 29 | 9 | 插值、桥接、拟合、尺寸和分析 |
| [通用操作](https://doc.plasticity.xyz/common) | 19 | 0 | 选择语义、变换、阵列和实例 |
| [草图](https://doc.plasticity.xyz/sketch) | 47 | 2 | 约束、捕捉、裁剪、接续、偏移和闭环 |
| [曲面与实体](https://doc.plasticity.xyz/solid) | 61 | 8 | 拓扑编辑、求交、放样、加厚、自由曲面布尔与倒圆、升阶和重建 |

[2026.2 功能说明](https://doc.plasticity.xyz/release-notes/whats-new-2026.2) 的四边补面和对齐工具需要按边给定连续性条件、限制影响区域并验证误差。现有 Coons 补片和导数查询仅提供部分计算基础。[交换手册](https://doc.plasticity.xyz/plasticity-essentials/import-export) 的导入、导出方向和平台限制也需分开验收，不能把读到一个文件的几何子集记为整套功能。

## SolidCore 接口分组

下表按 [接口清单](../../../../benchmark/turbo-shape/solid-api.csv) 中的源文件归类，每个方法只计一次。部分对应表示已有可执行的子集。待核对也可能包含已有相近功能、但入口或语义未核对的代码。持有对象接口会再次暴露部分建模操作，方法个数不能换算成剩余工时。

| 类别 | 方法 | 部分对应 | 待核对 |
| --- | ---: | ---: | ---: |
| 实体建模 `modelling` | 35 | 29 | 6 |
| 持有对象与历史 `held` | 153 | 68 | 85 |
| 曲线、直线、轮廓、控制网与求值 | 75 | 75 | 0 |
| 仿射、平面、基准、区域与点 | 110 | 110 | 0 |
| 查询、拾取、测量、拓扑及有效性 | 92 | 78 | 14 |
| 螺纹、管道、可展面与截面过渡 | 52 | 15 | 37 |
| DXF、投影、填充及消隐 | 49 | 26 | 23 |
| 导入、交换、拟合与三角化 | 15 | 6 | 9 |
| 后端、运行时与监控 | 24 | 0 | 24 |
| 合计 | 605 | 407 | 198 |

[区域查询与偏移](../../../../benchmark/turbo-shape/solid/regions.md)补充点定位、两种投影下界、重叠、保留槽位的偏移、共面与平行面读取、平面截面。Regions 的 8 个方法均有部分实现，仍需补自由曲线偏移、曲面实体截面和跨库编号对应。

[空间曲线与切割历史](../../../../benchmark/turbo-shape/solid/wires.md)覆盖扫掠方向、空间线段与有理曲线判侧、严格选面和允许漏切的选面模式、面与边的来源，以及共面有限工具。历史核对仅限单操作数的平面压印，通用曲面切割与其他操作的来源追踪仍待补齐。

[保存选点与拉伸终点](../../../../benchmark/turbo-shape/solid/picks.md)覆盖指定面、指定边、棱边终点、成批相切测试和面上的边编号。相切按 NVIDIA 的五点采样规则判断，未实现 SolidCore 的全区间误差证明。

[平面片体](../../../../benchmark/turbo-shape/solid/planar.md)可从乱序空间曲线生成含孔和嵌套岛的有界平面。曲线最高 16 次，模糊连接和无法排除接触的边界会返回失败。

[球体构造](../../../../benchmark/turbo-shape/solid/balls.md)支持单面球体、经线与极点、正交右手放置和正的非等比缩放。剪切、反射及任意正则矩阵尚未对齐。

[曲面控制网](../../../../benchmark/turbo-shape/solid/nets.md)核对控制点、权重、周期和夹持、接缝绑定、近邻对、折痕和删节点误差上界。[多面联合重建](../../../../benchmark/turbo-shape/solid/refit.md)支持闭壳中的非有理完整张量面，按共边统一方向和节点，超出公差时整批拒绝。

[单实体 STEP 交换](../../../../benchmark/turbo-shape/solid/refit.md)支持内存读写、逐面逐边定位点和 UTF-8 标签编码。暂不接受多实体或非单位放置。

[DXF 几何](../../../../benchmark/turbo-shape/solid/dxf.md)核对 19 个读写辅助方法，覆盖单位缩放、角度判断、弧段、支撑椭圆和包围盒。路径整体识别及带凸度多段线的保守包围盒仍待对照。

[记录求值与轮廓分段](../../../../benchmark/turbo-shape/solid/records.md)核对 RecordEval 的两个工厂和 Profiles 的两个分段入口，分别统计 SolidCraft 数值差异与 SMLib 椭圆弧控制网的逐位结果。

[截交、拾取与草图投影](../../../../benchmark/turbo-shape/solid/sections.md)核对 11 个 Curves 方法、1 个 Profiles 方法和 7 个 Projections 方法。原版直线与等价样条的投影交点结果存在差异，保留两套对照。一般曲线的部分重合、切触和容差边界仍需扩充验证。

[曲线与路径基准](../../../../benchmark/turbo-shape/solid/curves.md)核对 20 个 Curves 方法与 6 个 Datums 方法。Datums 的 24 项已有部分实现。圆弧采用单位样条参数，曲线链尚缺原版的误差证明。按长度取点和中点的跨内核差异单独记录。

`split_body_by_faces` 已支持由指定面定向的连通共面直边面组。仍需核对非共面工具、两侧顺序、分体闭合和体积守恒。

[Modelling 接口](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/modelling.rs)有 35 项，29 项已有部分对应，以下 6 项仍待逐一核对。每项先用最小样例确认参数、输出和失败行为，再用同输入对照与独立几何检查扩大覆盖。计时只统计两端均通过对应验收的输入。

| 待核对方法 | 重点验收内容 |
| --- | --- |
| `fillet_removing` | 溢出倒圆的处理顺序、消失边对应的拾取点和凹圆角支撑面延伸 |
| `fillet_setback` | 顶点退让距离、角部补面与相邻圆角的连续性 |
| `chamfer_carrying_face` | 等距凹倒角超出支撑面时的延伸、修剪和闭合 |
| `chamfer_sides_carrying_face` | 非等距及角度模式、两侧互换、支撑面延伸后的实际落点 |
| `chamfer_end` | 螺纹槽穿越端部时，直接端部倒角与先造螺纹再倒角的几何一致性 |
| `assemble` | 由边界记录组装实体，检查规范顺序、新旧边的来源、面对应和历史追踪 |

[基准与测量](../../../../benchmark/turbo-shape/solid/datums.md)已有 18 个基准构造与解析曲面查询、2 个直线求解、8 个点测量入口。按每个方法分别核对正常值与拒绝条件。基准构造的路径输入使用方向采样序列，自动采样和细分仍待补齐。

[实体运动扫掠](../../../../benchmark/turbo-shape/solid/motions.md)已验证多面体平移、部分棱柱转动、圆柱和圆管运动、圆台轴向平移和同轴螺旋。一般螺旋运动、自由曲面特征线切分及重叠包络的求并仍有缺口。

[点路径扫掠](../../../../benchmark/turbo-shape/solid/point-sweeps.md)支持多平面折线拐角、闭合管路、向心 Catmull–Rom 样条及部分导轨、扭转和缩放。曲线拐角的裁剪、绕回的空间样条和任意导轨组合尚未对齐。

[螺旋扫掠](../../../../benchmark/turbo-shape/solid/helices.md)支持单侧轴截面、带孔轮廓、正负螺距和分段径向偏移。相交圈的重建、贴轴轮廓及非轴截面仍需补齐。连续侧壁模式与原版保留的圆柱接缝不同。

[多区域拉伸与镜面对称判定](../../../../benchmark/turbo-shape/solid/materials.md)支持带孔共面多边形的合并、分体拉伸和部分实体的镜像比较，尚缺曲边多区域合并和一般自由曲面比较。

[抽壳、加厚和选面编辑](../../../../benchmark/turbo-shape/solid/offsets.md)覆盖平面与部分原生回转体，仍缺通用曲面偏置、自动重建相切圆角和多壳内腔。[倒圆和倒角](../../../../benchmark/turbo-shape/solid/blends.md)支持部分直边、角部和完整圆边。曲面滚动、沿边变化的半径和通用多边汇合仍需补齐。[实体与草图布尔](../../../../benchmark/turbo-shape/solid/booleans.md)覆盖部分直边、同轴回转体和整圆加工，仍缺一般曲面相交、多壳空腔和通用曲边轮廓运算。[分割与裁剪](../../../../benchmark/turbo-shape/solid/splits.md)只覆盖平面工具、部分回转体和单片平面裁剪，通用相交曲线及多片工具尚缺。已有[截面放样和路径扫掠](../../../../benchmark/turbo-shape/solid/lofts.md)仍需补多导轨放样、端部条件、截面自动匹配和复杂路径。

## 面向建模软件的验收顺序

| 阶段 | 要能完成的用户操作 | 通过条件和当前边界 |
| --- | --- | --- |
| 单零件 | 在指定平面画轮廓、拉伸带孔板、改尺寸、撤销重做、选择面、导出网格 | [直线轮廓与实体](guide.md) 已有首条完整路径。10 万个样本的[逐项实测](../../../../benchmark/turbo-shape/solid/prisms.md)覆盖连接关系与质量属性。[旋转实体](../../../../benchmark/turbo-shape/solid/turns.md)支持部分曲线轮廓。[曲线拉伸与拔模](../../../../benchmark/turbo-shape/solid/extrusions.md)已覆盖斜向、圆孔、相切圆角和样条。任意样条偏置、约束草图和曲边多区域合并待补 |
| 精确边界 | 保存并重开零件，保留孔、周期缝、曲面上的裁剪曲线和可选中的边 | 三维样条、双侧参数曲线与共享边采样已覆盖部分 STEP 实体。继续补一般周期缝、通用裁剪、稳定命名与 IGES 实体往返 |
| 编辑 | 切割、合并、求交、开孔、推拉、偏移、抽壳、倒角、倒圆 | 覆盖相切、共面、重边、薄壁、小圆角和失效回滚。逐次检查几何自交、拓扑、体积、误差与原始面对应 |
| 自由曲面 | 放样、导轨扫掠、桥接、补面、对齐、拟合与重建 | 核对端点及参数方向、跨边 G0 至 G3 连续性、曲率和最坏位置偏差 |
| 工程 | 组合多体、约束、持久化版本与装配引用、重建历史、导出制造数据 | 重开后逐项比较单位、标识、装配变换、回滚和派生显示网格。分别报告导入、建模、编辑预览和导出耗时 |

性能比较需固定模型、误差、采样数量和并行配置，详见[三方基准](../../../../benchmark/turbo-shape/solid/README.md)。
