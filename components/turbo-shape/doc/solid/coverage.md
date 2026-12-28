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
- [内核接口](../../../../benchmark/turbo-shape/solid-api.csv) 记录 45 个公开 trait 的 605 个方法。605 项均有可执行的对应分支。清单中的 partial 只表示部分实现，完整的算法和输出对齐仍在核对。接口调用、几何计算和实体操作分别验收。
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
- [平直边细分](../../../../benchmark/turbo-shape/solid/flat.md)对应闭壳显示网格上的平面弦和柱锥母线细分。预算不足时按焊接边一起处理，原版可能只拆一侧，差异单列。
- [回转轴、截面和轮廓](../../../../benchmark/turbo-shape/solid/axes.md)补充 12 个回转面方法以及普通查询和快照查询共用的轮廓入口。共轴判定独立对照 SMLib。轮廓只覆盖闭合实体，未实现开放片体的单侧边界。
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

[持有实体布尔与边编辑](../../../../benchmark/turbo-shape/solid/operations.md)新增 8 项 HeldKernel 和 1 项 Modelling 部分对应。三边等距倒角按 SMLib 构造平面角部。端部倒角只覆盖完整圆柱和圆管，螺纹槽贯穿端部的情形仍未完成。200 组圆形端口加工的环连接与 SMLib 一致，质量属性仍有差异。

[圆柱倒角曲面](../../../../benchmark/turbo-shape/solid/rails.md)按两种输入分别核对同步接触轨迹和直接从尺寸构建的面。[圆柱倒角实体](../../../../benchmark/turbo-shape/solid/rim-shell.md)进一步验证了局部坐标系下 1,124 个候选闭壳及其焊接三角网格。对应顶点下的半边顺序一致，原始编号、边容差和质量属性仍有差异。`HeldKernel::Chamfer` 已将此路径用于标准局部坐标系下的实心圆柱等距倒角。[STEP 往返](../../../../benchmark/turbo-shape/solid/step-contacts.md)验证了这些实体、历史恢复和独立导入。未增加 HeldKernel 接口计数。

[曲面拆分与缝合](../../../../benchmark/turbo-shape/solid/sheet-edits.md)新增 5 项 HeldKernel 部分对应。复制、删除、翻面、拆面和同源缝合支持保留原始几何。八面体夹点按本地约束拒绝。[跨实体缝合](../../../../benchmark/turbo-shape/solid/sewing.md)已支持直边平面片、通孔和 T 形交汇。分边保留原直线参数区间和各面的裁剪端点。29,968 组对照中，28,976 个闭壳的所测几何字段逐位一致。其中 8,318 组原版面环整体反向，本地保持朝外。其余 992 组原版保留开壳，本地拒绝。独立曲面、开放结果及一般间隙修复仍未对齐。

[实体移动与仿射变换](../../../../benchmark/turbo-shape/solid/placements.md)新增 2 项 HeldBody 部分对应。长方体对照顶点、容差和质量属性。球体新增 1,024 组镜像和剪切对照，圆柱积分仍有差异。

[切线连续选边](../../../../benchmark/turbo-shape/solid/chains.md)新增 1 项 HeldBody 部分对应。单种子有向边链与 SMLib 按同方向匹配，SolidCore 扩展选边的集合一致，部分遍历顺序不同。

[逐面拼装](../../../../benchmark/turbo-shape/solid/assemble-checks.md)覆盖 `Modelling.assemble` 的直边平面单壳分支。512 份签名逐项相同，含 96 次共同拒绝。曲线边、多壳和多来源历史仍待核对。

[延伸支撑面的倒角](../../../../benchmark/turbo-shape/solid/carry-results.md)用两项 C++ 入口覆盖 HeldKernel 和 Modelling 各两项方法。512 组等距中，原生 248 组成功，256 组须延伸后再裁剪，8 组共同拒绝。双距和角度另做 10,000 组断面核对。两条路径的对照依据不同。

[显示计划](../../../../benchmark/turbo-shape/solid/display-plan.md)覆盖 `HeldBody.display_plan` 的部分面型。256 份计划与原版共享参数数据时，索引、面号和边数据相同。独立网格的拆面和采样仍有差异。

[持有实体与记录交换](../../../../benchmark/turbo-shape/solid/held.md)新增 23 项部分对应。独立检查构造结果与导入记录，比较拓扑、曲面、体积和惯用的顶点容差。圆柱和圆台的侧面拆分仍与原版不同。

[空间曲线投影](../../../../benchmark/turbo-shape/solid/drawings.md)新增 8 项部分对应，覆盖区间投影、边投影、平面分类、工作量限制和按拾取点切分样条。`Projections` 的 21 项均已有对应入口，仍需分别验证输入域和极端情况。

[投影轮廓整理](../../../../benchmark/turbo-shape/solid/strokes.md)新增 6 项 `Projections` 部分对应。覆盖轮廓化简、点邻近、端点吸附、去重和内部连线判定。只处理已投影的平面数据，不修改源实体。

[螺纹核对](../../../../benchmark/turbo-shape/solid/threads.md)覆盖螺纹目录、尺寸匹配、底孔选型和刀具截面。29 项均已有部分实现。`Threads::LimitsFor` 支持按等级从标准尺寸计算上下限，并分别给出原始毫米值与手册显示值。已比对全部目录等级和部分目录外标注，仍缺完整来源元数据和部分标注别名。该批未生成实体。

[共面合并](../../../../benchmark/turbo-shape/solid/merge-faces.md)新增 `HeldBody::MergeFaces` 部分对应。支持直边平面闭壳、按边选择、孔环，以及面、边、顶点的来源映射。无法在同一面保留内部分界边时拒绝编辑。

[选面编辑](../../../../benchmark/turbo-shape/solid/face-edit.md)新增六个持有对象入口，支持局部偏移、刀具锐边偏移、变换、拔模、抽壳与加厚。与 SMLib 对照时，分别记录参数方向、实体外向环、拒绝和退化薄壁。一般曲面、滚圆偏移和完整的跨步历史仍待实现。

[管网与控制笼](../../../../benchmark/turbo-shape/solid/pipe.md)覆盖 7 个入口。比对中心线采样、管端、扫掠和接头的结果及拒绝路径，控制笼仍需后续成形和实体检查。

[运行时错误与恢复](../../../../benchmark/turbo-shape/solid/runtime-failures.md)覆盖 9 个入口，单独检查嵌套调用、拒绝、线程隔离与错误码的保留和消费。

[任务取消与进度](../../../../benchmark/turbo-shape/solid/runtime.md)新增 6 个运行时和 2 个监控入口。10 万组令牌与作用域对照、305 个 STEP 中断位置和 51 个建模中断位置已复验。接口级输出与 SolidCraft 比较，尚未覆盖全部算子的取消时机和失败码。

[选边补面](../../../../benchmark/turbo-shape/solid/edge-patch.md)支持对实体、选面片体和无端盖拉伸片体进行单环平面补面。已有支撑面时要求边环由自由边组成，并检查支撑面的外环和方向。结果是独立片体，后续缝合需单独验证。非平面填充和曲面支撑仍待实现。

[顶点倒角](../../../../benchmark/turbo-shape/solid/corner.md)支持直边平面实体的三边凸角，可一次选多个顶点并按世界轴指定三个退距。保留面与边来源，失败时不发布历史。曲面和非三边顶点仍待对照。

[逐边半径倒圆](../../../../benchmark/turbo-shape/solid/radii.md)可直接输入拾取点和半径配对。[两条相邻直边的不同半径](../../../../benchmark/turbo-shape/solid/mitres.md)支持凸直角交会且远端自由的情况。[从箱体开始的对照](../../../../benchmark/turbo-shape/solid/mitre-march.md)中，固定 8,000 件和连续随机尺寸 480 件的有向拓扑、顶点、空间交线、面积、体积和重心通过阈值。[保留原始滚圆母线](../../../../benchmark/turbo-shape/solid/mitre-support.md)后，4,000 张倒圆面的支撑网、参数范围、节点、UV 控制点和 26 个积分量都在容差内。三条不同半径的边汇合仍未支持。

[分面属性](../../../../benchmark/turbo-shape/solid/face-properties.md)支持零厚度曲面的面积、有向体积及两者的一阶和二阶矩。可任意组合六组属性。相同输入下有 8 张原版面未通过本地 UV 闭合检查。非零厚度与一般裁剪曲面仍待对照。

[有限片体裁剪](../../../../benchmark/turbo-shape/solid/sheet-cut.md)可用单个直边平面片体切割另一个片体，保留孔洞、凹形边界与分离区域。支持多个空间拾取点和双向裁剪。尚缺曲面刀具、多面壳、自动延伸、共享接缝与历史传递。

[放样曲面与片体](../../../../benchmark/turbo-shape/solid/loft-sheet.md)支持截面升阶、节点匹配、两个参数方向及无端盖片体。片体支持平行平面上的对应开链或闭环，返回前检查截面顺序、分离条件和拓扑。多导轨、非平行截面与编辑历史还待对照。

[路径扫掠片体](../../../../benchmark/turbo-shape/solid/path-sheet.md)支持开链或闭环沿路径平移、直线跟随和折线斜接。曲面保留累积节点域、路径段编号和轮廓来源，渲染共享接缝位置。平滑曲线跟随、缩放和多导轨组合仍待对齐。

[旋转片体](../../../../benchmark/turbo-shape/solid/revolved-sheet.md)支持有理母线、带符号起角和行程、极点、嵌套壳及带焊接索引的三角化。底层旋转控制网与高层片体分别对照。整圈沿对侧母线拆面，避免同面重复边。非整圈多段开链按 SMLib 缝合规则拒绝。解析面识别、跨片段合并和完整持有对象历史仍待对齐。

[无端盖拉伸片体](../../../../benchmark/turbo-shape/solid/swept-sheet.md)可沿草图法向拉伸开链和闭环，逐面保留来源并共用接缝。10 万组常规输入的有向拓扑记录、控制点与顶点逐位相同。另有 4 组危险接触在本地拒绝，整圆拆为两面以消除同面重复边。沿任意轨迹扫掠仍待对齐。

[平面片体编辑](../../../../benchmark/turbo-shape/solid/planar-edit.md)新增建面、延伸边、取消裁剪和片体偏移。支持从独立平面片体加厚为实体，编辑成功后可回查输入的面和边。多支撑面缝合与任意曲面裁剪仍待实现。

## SolidCore 接口分组

[实体接触](../../../../benchmark/turbo-shape/solid/contact-body.md)覆盖球体和长方体的部分分支。[圆柱和套筒](../../../../benchmark/turbo-shape/solid/contact-round.md)新增内部不相交证明，不能判断全部干涉。[连续性查询](../../../../benchmark/turbo-shape/solid/capabilities.md)只声明经过验证的等级。[导入检查与缓存](../../../../benchmark/turbo-shape/solid/import-checks.md)覆盖异步生命周期和原始载荷互读。[后端的精确交换](../../../../benchmark/turbo-shape/solid/backend-checks.md)范围限于单个已验证的闭壳。表中列为部分对应的接口仍需按几何类型和失败分支继续验证。

[变半径倒圆](../../../../benchmark/turbo-shape/solid/variable-results.md)在直棱与双平面条件下支持单独启用逐站拟合。延拓面采用[批量插结与约束删结](../../../../benchmark/turbo-shape/solid/protected-knots.md)，保留导轨重数后裁到端面。576 件箱体中 565 件通过本地整件检查，每件 2,193 个曲面采样点与 SMLib 的最大差不超过 1.273e−8。仍有 11 件箱体和 2 件台阶拒绝，整件面积及体积尚未对齐。默认入口仍使用解析路径。

`HeldKernel::FilletVariableChain` 的五参数重载可指定 `VariableFit::PHYSICAL` 或 `NORMALIZED`。[两段链对照](../../../../benchmark/turbo-shape/solid/variable-chain.csv)的 36 件均通过本地闭壳和三角边配对检查。原版接受 31 件，其中 17 件两张面采样均在 1e−7 内，31 件的面积或体积仍然超差。[接触向量独立回放](../../../../benchmark/turbo-shape/solid/variable-frames.csv)只验证下游截面选择和曲面采样。输入原版接触向量时 62 组的非零圆弧控制点数量均一致，58 张面采样在阈值内。生产路径仍需核对延拓区的中心线与导轨求交。

[三维截面实测](../../../../benchmark/turbo-shape/solid/variable-contacts.csv)中，3,080 个截面的初次拟合与公共宽度复算控制点均逐位相同。[扩展双段链对照](../../../../benchmark/turbo-shape/solid/variable-sweeps.csv)覆盖 1,024 条半径规律。1,001 件共同成功，525 件两面采样均达标，质量属性仍有差异。[第二批 1,024 条规律](../../../../benchmark/turbo-shape/solid/variable-sweep-holdout.csv)中 1,006 件共同成功，477 件两面达标。本地拒绝的 992 号在[原版两条导轨](../../../../benchmark/turbo-shape/solid/variable-rail-check.csv)均测到局部法向反转。原版拒绝 15 件、流形检查失败 2 件。[相同原始站点回放](../../../../benchmark/turbo-shape/solid/variable-stations.csv)的 109,795 个输出参数逐位相同。实体参数区间内新增的 2,094 个点均在 1e−7 内，两个切向超差。[端面试步复测](../../../../benchmark/turbo-shape/solid/variable-through.csv)的三个样本在第二段插入中点前后分别有 220 和 249 个站点。逐站参数、轴向位置、第一导轨横坐标及对应切向分量均在 1e−7 内。计入延拓区时，245 段位置超差，254 段切向超差。

[单侧截断后的独立接触轨](../../../../benchmark/turbo-shape/solid/variable-results.md#单侧截断后的独立接触轨)已用于变半径带面。两批末跨控制点达标数从 3,562 增至 3,612，仍有 446 段超差，38 段无法配对。整件达标数未增加。

[同输入节点合并与删节点](../../../../benchmark/turbo-shape/solid/variable-results.md#同输入的节点合并与删节点)在 4,058 段上逐位一致。单独将节点合并接入现有拟合会让 8 个原先达标的模型退步，暂保留为独立验证阶段。

[独立生成倒圆带并二次投影](../../../../benchmark/turbo-shape/solid/variable-results.md#独立生成倒圆带并二次投影)是可选的 `VariableFit::PROJECTED_CAPS` 路径。两批 2,048 个模型中，950 个整件在容差内，其中 947 个同时通过带面密集采样。主批 885 和留出批 856 通过，留出批 888 的 UV 环未闭合，本地拒绝。原版输入的 31,716 对有效 UV 容差逐位一致。按法向与横向峰值[推算边容差](../../../../benchmark/turbo-shape/solid/variable-gap.csv)时，31,405 条可比投影中有 261 条不同。独立生成的支撑曲面仍有差异。

[反向参数累加](../../../../benchmark/turbo-shape/solid/variable-results.md#反向参数累加)在 3,840 次反向中用同样的站点算出逐位一致的 41,102 个参数。实验选项 `VariableFit::BIDIRECTIONAL_CAPS` 使留出批 888 通过闭合及整件复核。[对齐试步回退](../../../../benchmark/turbo-shape/solid/variable-results.md#放大试步与回退)后，293,537 次同输入决策和步长相同。留出批 891 新增达标，整件合计 935 件，较 `PROJECTED_CAPS` 少 15 件。新增拒绝的 11 件中，原版 9 件采样翻面，2 件非流形。默认仍为 `ANALYTIC`。

[按接触轨测量截面](../../../../benchmark/turbo-shape/solid/variable-results.md#分段点投影与延拓裁剪)可显式选择 `VariableFit::CONTACT_SECTIONS`，默认值未变。原版点对的 160,790 个单侧切向逐位一致。[内部分段点步长校正](../../../../benchmark/turbo-shape/solid/variable-results.md#内部分段点的步长校正)后，独立求交的 2,048 件中，1,092 件同时通过整件及两张带面检查。818 件面积或体积有差异，103 件本地拒绝，35 件仅原版拒绝。主批 600 第一段站点数仍与原版不一致。[物理节点与闭环复核](../../../../benchmark/turbo-shape/solid/variable-results.md#物理节点与闭环复核)定位到 91 件 UV 闭环拒绝。产品仅在裁剪后校正支撑面节点。

[从空间边到带面积分](../../../../benchmark/turbo-shape/solid/variable-iso.csv)核对 2,048 个模型的 32,418 次投影。3,890 张带面的裁剪环、面积与有符号体积逐位一致，126 张未通过。主批 885 号的两张带面均通过。[五组接缝双解](../../../../benchmark/turbo-shape/solid/variable-iso-seams.csv)需要显式查询另一侧。支撑面、空间边、边序和积分参数仍取自原版，未证明整件倒圆一致。

[独立投影曲线](../../../../benchmark/turbo-shape/solid/variable-schedule.csv)从支撑面、空间样条、区间和容差独立生成 94,525 次试探及 94,123 次精度检查。8,246 条 UV 曲线逐位一致，含主批 885 号全部四条。279 次 U 节点倒序及 [796 号两次未达精度的短段](../../../../benchmark/turbo-shape/solid/variable-schedule-short.csv)拒绝。上游支撑面和空间曲线仍由原版提供。

[投影首点](../../../../benchmark/turbo-shape/solid/variable-origin.csv)从原始样条求空间点和 UV。8,547 组合法输入的控制网估计、网格选择、修正、局部和全局解逐位一致。279 组 U 节点倒序拒绝。只统计进入局部试探的非周期多项式单域样本。

[投影连续回放](../../../../benchmark/turbo-shape/solid/variable-frame.csv)只使用原版参数序列、域、容差和原始样条。本地独立传递起点和取侧，94,525 次速度、偏导、预测及局部解逐位一致。含 885 号全部 48 次。2,587 次倒序输入仍拒绝。[796 号](../../../../benchmark/turbo-shape/solid/variable-frame-restore.csv)有六次原版恢复参数后沿用中点属性，本地恢复该参数自己的空间点和法向。本节固定试探序列，独立生成结果单列。

[投影终点](../../../../benchmark/turbo-shape/solid/variable-next.csv)对照原版 `GetNextPoint` 内的二阶预测和局部最小化。8,826 组曲面按原版非有理标记求值，94,525 次预测和解逐位一致，另有 2,587 次倒序节点拒绝。空间曲线起点加速度、目标点均由本地重算。起点 UV、速度和单侧曲面导数仍来自原版，默认取侧有 3,487 次导数不同。

[投影速度](../../../../benchmark/turbo-shape/solid/variable-velocity.csv)在原版给定导数下逐位通过 138,351 次。[段精度](../../../../benchmark/turbo-shape/solid/variable-accuracy.csv)逐位通过 94,123 次，另有 2,550 次遇到倒序 U 节点而拒绝。885 号通过这两项，独立求解投影点及整件质量属性仍待验证。

[投影曲线拼接](../../../../benchmark/turbo-shape/solid/variable-drop.csv)核对原版在投影后接受的 95,406 个普通连续段。8,490 条曲线逐位一致，含原版非流形模型的 10 条中间曲线。独立求投影点与整件积分尚未对齐。[原版带面回放](../../../../benchmark/turbo-shape/solid/variable-band-mass.csv)中 126 张因 UV 接缝被本地拒绝，其余 3,890 张面积和体积贡献逐位一致。

[交线回放](../../../../benchmark/turbo-shape/solid/intersection-trace.csv)以原版站点生成 3,801 组三次样条，逐位一致。[端盖复测](../../../../benchmark/turbo-shape/solid/variable-caps.csv)使用原版边界，4,016 个端盖的 UV 积分结果逐位一致。默认路径仍取等参线。可选的 `VariableFit::TRACED_CAPS` 独立求正交端盖站点并生成成品边。[逐条对照](../../../../benchmark/turbo-shape/solid/variable-cap-march.csv)中 2,752 / 3,758 条在 1e−7 内，另有 41 个模型没有配对。两段带面采样均达标的模型所含 1,858 条全部通过站点检查。面积和体积仍有[差异](../../../../benchmark/turbo-shape/solid/variable-results.md)。

[导轨求解](../../../../benchmark/turbo-shape/solid/rail-seeds.md)和[滚动面步进](../../../../benchmark/turbo-shape/solid/roll-stations.md)分别核对中间值。[整件测试](../../../../benchmark/turbo-shape/solid/mitre-support.md)从原始拾取点和半径重算，轴向箱体的固定样本消除了[旧分支](../../../../benchmark/turbo-shape/solid/mitre-boundary.md)的 293 处交线超差。旋转后的箱体仍使用旧分支。

[平面闭壳缓存](../../../../benchmark/turbo-shape/solid/stored-checks.md)支持规范 SCBREP05 记录，未覆盖曲面和多壳。[钻孔延伸段](../../../../benchmark/turbo-shape/solid/proof-run-on.md)查询在相同记录上 216,672 次一致。独立构造圆柱与截锥时保留 94 处差异。[逐面误差证明](../../../../benchmark/turbo-shape/solid/proof-face-bounds.md)目前限于保留基面定义的采样偏移面。

[等阶平面桥接](../../../../benchmark/turbo-shape/solid/bridge-smlib-results.md)优先对照 SMLib。其他轨道组合见 [SolidCore 站点法](../../../../benchmark/turbo-shape/solid/bridge-results.md)。[双参考面形变](../../../../benchmark/turbo-shape/solid/morph-surface.md)、[焊脚](../../../../benchmark/turbo-shape/solid/foot-results.md)和[三角网格修复与重建](../../../../benchmark/turbo-shape/solid/mesh-fit-results.md)按 SolidCore 的实际返回值对照，单列拒绝和几何差异。[周期圆壁与混合截面](../../../../benchmark/turbo-shape/solid/mesh-round-results.md)另核对面数、壳嵌套、源网格采样距离及三角化结果。

下表按 [接口清单](../../../../benchmark/turbo-shape/solid-api.csv) 中的源文件归类，每个方法只计一次。部分对应表示已有可执行的子集。待核对也可能包含已有相近功能、但入口或语义未核对的代码。持有对象接口会再次暴露部分建模操作，方法个数不能换算成剩余工时。

| 类别 | 方法 | 部分对应 | 待核对 |
| --- | ---: | ---: | ---: |
| 实体建模 `modelling` | 35 | 35 | 0 |
| 持有对象与历史 `held` | 153 | 153 | 0 |
| 曲线、直线、轮廓、控制网与求值 | 75 | 75 | 0 |
| 仿射、平面、基准、区域与点 | 110 | 110 | 0 |
| 查询、拾取、测量、拓扑及有效性 | 92 | 92 | 0 |
| 螺纹、管道、可展面与截面过渡 | 52 | 52 | 0 |
| DXF、投影、填充及消隐 | 49 | 49 | 0 |
| 导入、交换、拟合与三角化 | 15 | 15 | 0 |
| 后端、运行时与监控 | 24 | 24 | 0 |
| 合计 | 605 | 605 | 0 |

[图案填充与消隐调度](../../../../benchmark/turbo-shape/solid/hatch.md)对照带孔多边形、圆盘与同心圆环的实线、虚线和点阵，并核对工作线程的回退与异常行为。该组 49 项均有部分对应实现。任意曲面遮挡、完整工程图管线和所有边界输入仍需验证。

[区域查询与偏移](../../../../benchmark/turbo-shape/solid/regions.md)补充点定位、两种投影下界、重叠、保留槽位的偏移、共面与平行面读取、平面截面。Regions 的 8 个方法均有部分实现，仍需补自由曲线偏移、曲面实体截面和跨库编号对应。

[空间曲线与切割历史](../../../../benchmark/turbo-shape/solid/wires.md)覆盖扫掠方向、空间线段与有理曲线判侧、严格选面和允许漏切的选面模式、面与边的来源，以及共面有限工具。历史核对仅限单操作数的平面压印，通用曲面切割与其他操作的来源追踪仍待补齐。

[保存选点与拉伸终点](../../../../benchmark/turbo-shape/solid/picks.md)覆盖指定面、指定边、棱边终点、成批相切测试和面上的边编号。相切按 NVIDIA 的五点采样规则判断，未实现 SolidCore 的全区间误差证明。

[平面片体](../../../../benchmark/turbo-shape/solid/planar.md)可从乱序空间曲线生成含孔和嵌套岛的有界平面。曲线最高 16 次，模糊连接和无法排除接触的边界会返回失败。

[球体构造](../../../../benchmark/turbo-shape/solid/balls.md)支持单面球体、经线与极点、旋转、缩放、剪切和镜像。一般仿射矩阵和多次叠加变换尚未全面验证。

[曲面控制网](../../../../benchmark/turbo-shape/solid/nets.md)核对控制点、权重、周期和夹持、接缝绑定、近邻对、折痕和删节点误差上界。[多面联合重建](../../../../benchmark/turbo-shape/solid/refit.md)支持闭壳中的非有理完整张量面，按共边统一方向和节点，超出公差时整批拒绝。

[单实体 STEP 交换](../../../../benchmark/turbo-shape/solid/refit.md)支持内存读写、逐面逐边定位点和 UTF-8 标签编码。暂不接受多实体或非单位放置。

[DXF 几何](../../../../benchmark/turbo-shape/solid/dxf.md)核对 19 个读写辅助方法，覆盖单位缩放、角度判断、弧段、支撑椭圆和包围盒。另有 6 个路径接口涵盖准入、整圆和椭圆识别、精确分段、多段线和带凸度边界的保守包围盒。25 个方法均有 SolidCore 样例对照。未找到对应的 SMLib DXF 入口。

[记录求值与轮廓分段](../../../../benchmark/turbo-shape/solid/records.md)核对 RecordEval 的两个工厂和 Profiles 的两个分段入口，分别统计 SolidCraft 数值差异与 SMLib 椭圆弧控制网的逐位结果。

[截交、拾取与草图投影](../../../../benchmark/turbo-shape/solid/sections.md)核对 11 个 Curves 方法、1 个 Profiles 方法和 7 个 Projections 方法。原版直线与等价样条的投影交点结果存在差异，保留两套对照。一般曲线的部分重合、切触和容差边界仍需扩充验证。

[曲线与路径基准](../../../../benchmark/turbo-shape/solid/curves.md)核对 20 个 Curves 方法与 6 个 Datums 方法。Datums 的 24 项已有部分实现。圆弧采用单位样条参数，曲线链尚缺原版的误差证明。按长度取点和中点的跨内核差异单独记录。

`split_body_by_faces` 已支持由指定面定向的连通共面直边面组。仍需核对非共面工具、两侧顺序、分体闭合和体积守恒。

[Modelling 接口](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/modelling.rs)的 35 个入口均有部分对应。新增的 [`fillet_removing`](../../../../benchmark/turbo-shape/solid/removing-results.md) 针对轴对齐盒体上单条棱越过邻面的情形，按请求顺序返回被完全消去的横棱拾取点。原版 WR-634 的扩展不在固定版本 NVIDIA SMLib 的常规倒圆入口中。一般凹圆角延伸、多条溢出棱及完整的转角策略仍未对齐。

[倒圆对照](../../../../benchmark/turbo-shape/solid/round-checks.md)分开列出半径规律、截面与成品差异。[半径样条](../../../../benchmark/turbo-shape/solid/radius-audit.md)的 108,000 条有效样本在创建、求值、Greville、反向和插结上与 NVIDIA 逐位相同。`fillet_setback` 已支持一部分轴对齐长方体三棱交点。还有 6 个原版标记流形的输入未能构造。[三棱角点](../../../../benchmark/turbo-shape/solid/g2-corner-fillet.md)支持原版的六片构造，60 例有 12 例只完成中间补片。[凸缘](../../../../benchmark/turbo-shape/solid/lip.md)覆盖平面双环和完整悬挑，圆管和方管的面积及体积已核对，保留的面缝不同。

[基准与测量](../../../../benchmark/turbo-shape/solid/datums.md)已有 18 个基准构造与解析曲面查询、2 个直线求解、8 个点测量入口。按每个方法分别核对正常值与拒绝条件。基准构造的路径输入使用方向采样序列，自动采样和细分仍待补齐。

[实体运动扫掠](../../../../benchmark/turbo-shape/solid/motions.md)已验证多面体平移、部分棱柱转动、圆柱和圆管运动、圆台轴向平移和同轴螺旋。一般螺旋运动、自由曲面特征线切分及重叠包络的求并仍有缺口。

[点路径扫掠](../../../../benchmark/turbo-shape/solid/point-sweeps.md)支持多平面折线拐角、闭合管路、向心 Catmull–Rom 样条及部分导轨、扭转和缩放。曲线拐角的裁剪、绕回的空间样条和任意导轨组合尚未对齐。

[螺旋扫掠](../../../../benchmark/turbo-shape/solid/helices.md)支持单侧轴截面、带孔轮廓、正负螺距和分段径向偏移。相交圈的重建、贴轴轮廓及非轴截面仍需补齐。连续侧壁模式与原版保留的圆柱接缝不同。

[多区域拉伸与镜面对称判定](../../../../benchmark/turbo-shape/solid/materials.md)支持带孔共面多边形的合并、分体拉伸和部分实体的镜像比较，尚缺曲边多区域合并和一般自由曲面比较。

[抽壳、加厚和选面编辑](../../../../benchmark/turbo-shape/solid/offsets.md)覆盖平面与部分原生回转体，仍缺通用曲面偏置、自动重建相切圆角和多壳内腔。[倒圆和倒角](../../../../benchmark/turbo-shape/solid/blends.md)支持部分直边、角部和完整圆边。曲面滚动、沿边变化的半径和通用多边汇合仍需补齐。[实体与草图布尔](../../../../benchmark/turbo-shape/solid/booleans.md)覆盖部分直边、同轴回转体和整圆加工，仍缺一般曲面相交、多壳空腔和通用曲边轮廓运算。[分割与裁剪](../../../../benchmark/turbo-shape/solid/splits.md)只覆盖平面工具、部分回转体和单片平面裁剪，通用相交曲线及多片工具尚缺。已有[截面放样和路径扫掠](../../../../benchmark/turbo-shape/solid/lofts.md)仍需补多导轨放样、端部条件、截面自动匹配和复杂路径。

## 面向建模软件的验收顺序

原型接入可以从[单零件示例](guide.md)开始。建议先用带孔安装板、长槽、同轴套筒验证从建体、拾取、编辑到撤销重做和渲染的完整流程。每次成功编辑都要检查闭合、定向、顶点扇、几何接触与体积，再回查目标面。失败时核对输入、选择和历史不变。保存重开还需核对单位、孔数、周期壁面及可编辑性。[长槽复测](../../../../benchmark/turbo-shape/solid/mesh-round-results.md)记录了仅比较拓扑和质量属性会遗漏的拾取错误。

通用曲面布尔、变半径圆角与任意外来 STEP 零件仍应分别验收。保留原版与独立几何检查的两份记录，特别关注[曲面求交漏解](../../../../benchmark/turbo-shape/solid/surface-lines.md)和[角部成品差异](../../../../benchmark/turbo-shape/solid/round-checks.md)。

| 阶段 | 要能完成的用户操作 | 通过条件和当前边界 |
| --- | --- | --- |
| 单零件 | 在指定平面画轮廓、拉伸带孔板、改尺寸、撤销重做、选择面、导出网格 | [直线轮廓与实体](guide.md) 已有首条完整路径。10 万个样本的[逐项实测](../../../../benchmark/turbo-shape/solid/prisms.md)覆盖连接关系与质量属性。[旋转实体](../../../../benchmark/turbo-shape/solid/turns.md)支持部分曲线轮廓。[曲线拉伸与拔模](../../../../benchmark/turbo-shape/solid/extrusions.md)已覆盖斜向、圆孔、相切圆角和样条。任意样条偏置、约束草图和曲边多区域合并待补 |
| 精确边界 | 保存并重开零件，保留孔、周期缝、曲面上的裁剪曲线和可选中的边 | 三维样条、双侧参数曲线与共享边采样已覆盖部分 STEP 实体。继续补一般周期缝、通用裁剪、稳定命名与 IGES 实体往返 |
| 编辑 | 切割、合并、求交、开孔、推拉、偏移、抽壳、倒角、倒圆 | 覆盖相切、共面、重边、薄壁、小圆角和失效回滚。逐次检查几何自交、拓扑、体积、误差与原始面对应 |
| 自由曲面 | 放样、导轨扫掠、桥接、补面、对齐、拟合与重建 | 核对端点及参数方向、跨边 G0 至 G3 连续性、曲率和最坏位置偏差 |
| 工程 | 组合多体、约束、持久化版本与装配引用、重建历史、导出制造数据 | 重开后逐项比较单位、标识、装配变换、回滚和派生显示网格。分别报告导入、建模、编辑预览和导出耗时 |

性能比较需固定模型、误差、采样数量和并行配置，详见[三方基准](../../../../benchmark/turbo-shape/solid/README.md)。
