# Solid 三方验证

[平面直轨桥接](bridge-smlib-results.md)采用 SMLib 作为同类入口基准，保留 [SolidCore 站点法](bridge-results.md) 用于重放。SolidCraft 的其他扩展见[网格修复与重建](mesh-fit-results.md)、[偏移面证明](proof-face-bounds.md)、[双参考面形变](morph-surface.md)和[焊脚](foot-results.md)。

[倒圆与分段边的并行复测](round-checks.md)列出原版夹具、成品差异、单进程与并行重放耗时。半径规律、截面和成品分别验收。

以下记录适用于 [Solid 内核](../../../components/turbo-shape/doc/solid/README.md)。[SolidCraft 命令索引](solidcraft.csv)、[公开方法](../solid-api.csv) 与 [Plasticity 对照](plasticity.csv) 用于追踪缺项。只有实际执行过的用例才进入测试结论。

[后端记录和精确壳交换](backend-checks.md)区分常规记录、精确数据与支持等级。[实体接触与穿透](contact-body.md)核对相切、重叠和预算扣减。[连续性与版本](capabilities.md)区分本地已验证的构造等级与上游矩阵。[导入检查与缓存](import-checks.md)验证取消、等待和双向读取。[导轨初值](rail-seeds.md)和[滚动面步进](roll-stations.md)分别对照原始箱体和已求出接触线的圆柱面。

[顶点倒角](corner.md)分别核对 SolidCore 的选点规划和 SMLib 的实体差集，检查每个有向面环、坐标和体积。[逐边半径倒圆](radii.md)保留首轮基线。[不等半径相邻倒圆](mitres.md)对比原版有向面环、完整交线和质量属性。[面属性分组](face-properties.md)用相同的成品曲面和有向裁剪环核对全部 63 种选择。

[曲面公共法线与有向距离](surface-pairs.md)核对四种局部求解、解析倒圆面和普通控制网的结果。完整倒圆的曲线及质量属性差异单独记录。[轨迹到倒圆面](fillet-rolls.md)验证双端延长、极坐标系、解析位置和公共法线的搜索范围。[联合三角化](planar-union.md)比较区域的材料面积、定向边界和三角形编号。

[图案填充与消隐调度](hatch.md)逐位核对实体绘图中的裁剪线段、点标记、笔宽圆盘和拒绝原因，另查工作线程的启动、异常和等待行为。

[有限片体裁剪](sheet-cut.md)对照 SMLib 的有向面环和 SolidCore 的分区与拾取结果，区分切开、未分开和拒绝。

[放样曲面与片体](loft-sheet.md)对比截面插值、分面、缝合、开口边界和渲染，保留危险轮廓与周期接缝的原始记录。

[路径扫掠片体](path-sheet.md)对比原始平移控制网、直线跟随、路径参数域和焊接三角化，单列复合轮廓与安全拒绝的复现输入。

[圆柱倒角曲面](rails.md)拆开比较接触轨迹、控制网、成品面采样和显示网格。[倒角质量属性](rim-integrals.md)逐面检查有向裁剪环积分和完整面集的面积、体积及重心。[倒角实体](rim-shell.md)对照缝合后的有向拓扑、逐边容差、空间曲线和 UV，并检查焊接网格。[倒角 STEP 交换](step-contacts.md)对照公开拾取、撤销重做、内存与文件回读和独立导入。

[曲面拆分与缝合](sheet-edits.md)对照五种拓扑操作，列出八面体在原版成功但本地为防止夹点而拒绝的选面集合。[跨实体缝合](sewing.md)单列有向面环、T 形分边、开壳和间隙差异。[保留几何对照](seam-geometry.py)另查顶点、空间边、局部容差和支撑面中心，对全部 29,968 组输入核对有向面环或开壳拒绝，并独立验证每个闭壳的顶点单环和体积范围。

[共面合并](merge-faces.md)按指定边消除分界线，比较剩余有向面环、空间边、顶点、局部容差及支撑面域中心，另验通孔和撤销重做。

[切线连续选边](chains.md)逐边核对 SMLib 的有向边链，另列 SolidCore 的选边集合和顺序差异。

[持有实体布尔与边编辑](operations.md)以 SMLib 为准核对布尔、倒角和倒圆，并遍历长方体所有非空选边集合。

[实体移动与仿射变换](placements.md)核对刚体移动、缩放、镜像和剪切，另列球体控制网和圆柱积分差异。

[持有实体与记录交换](held.md)检查完整重建、实体编号、构造入口和错误隔离。[实体缓存](stored-checks.md)核对平面闭壳的 SCBREP05 双向读写。[钻孔延伸段](proof-run-on.md)分开检查相同记录和独立造型。
[空间曲线投影](drawings.md)核对区间、实体边、工作量和样条切分，并用独立求值检查形状。
[投影轮廓](strokes.md)核对二次曲线化简、圆弧端点、吸附、邻近、重合区间和内部连线。

[螺纹几何](threads.md)对照目录顺序、多线标注、配合、分级公差、攻丝底孔与刀具截面。

[平直边细分](flat.md)对照逐顶点属性和面序，另列紧预算下原版出现的未配对边。

[回转轴、截面与轮廓](axes.md)核对 SMLib 共轴判断、SolidCore 有序交点、拔模角和沿边轮廓覆盖。

[贴合接触与平面质心](flush.md)分别核对实体接触点、原版定向 UV 积分、长方体及圆柱和圆台端面的独立构造、线段求交。

[保存选点与拉伸终点](picks.md)核对按编号命中的面和边、棱边终点及圆台相切阈值。

[圆柱与锥面拾取](round-picks.md)核对圆边、圆柱端点、锥尖、半角及跨实体边中点距离。

[切割判侧](piece-sides.md)核对长方体面内点、多平面切割的子面顶点、工具方向与闭壳。

[空间曲线与切割历史](wires.md)核对投影绕向、空间有理曲线、有限片体和选面来源。

[实体切割来源](division.md)按输出面和边对照 SMLib 标记，同时核对格点与浮点原值。

[平面填充和 STEP 实体验收](step.md) 逐项比较原版三角索引、定向环、间隙、体积和可编辑性。有意将[原版 STEP 文件](results/release/step-corpus.csv)和[生成的圆形面片](results/release/sheets.json)分开记录。

[曲面实体对照](patches.md) 逐项核对精确曲面、边参数、质量属性、焊接网格与回退。两份上游完整 STEP 文件的每个方向都由两个内核独立构造。[闭合样条圆柱](cylinders.md)另测跨接缝、共用端点的曲边、解析圆柱面和不同编码。[原语测试](cylinders.py)直接调用两个内核的构造器，单独核对几何与分片差异。文件交换测试逐面验证 1,024 个实心圆柱与 1,024 个空心轴的轴向范围、半径与内外壁。

[多区域拉伸与镜面对称](materials.md)核对孔环、分离实体和全部底边。4,096 例原版对照中有两组点接触差异，脚本会保存两组输入并返回非零状态。

[抽壳、加厚与选面编辑](offsets.md)分别检查原版操作、解析体积、面积、质心、网格和拓扑差异。

[选边、倒圆与倒角](blends.md)比较独立截面积分和原版编辑。用物理空间中的点选择两端各自的边。

[可编辑实体的拓扑编号](topology.md)核对原生编号、面方向、接缝、壳与区域关系，另用 SMLib 构造原语核对片体和相邻面。

[材料区域接触](contacts.md)核对共享边界和精确副本，包括空腔、顶点环和重复引用。

[实体面投影与参数方向](face-projection.md)分别核对 NVIDIA 曲面求值与 SolidCore 有界迭代，附 10 万张曲面的对照记录。

[实体面与草图](smlib-planes.md)核对参数平面、控制盒、完整控制网和双线性求值，保留与 Rust 的差异样本。

[实体边曲线](smlib-edges.md)对照原版的圆弧识别、位置与单位切向。

[实体分组与拆分](parts.md)核对外壳归属、嵌套岛、共享边的环绕顺序及来源编号。

[实体与平面布尔](booleans.md)覆盖并、交、差的独立解析测量、原版对照和整格草图有向边验证。

[分割与裁剪](splits.md)覆盖多块实体、选面分界、有限刀面、圆柱与带孔梳形片体。

[壁厚与快照选取](selection.md)覆盖空心截面、坡度、孔口、窄槽、面上定位、最近点、拾取和批量材料分类。

[曲面降阶](smlib-tensor-reduction.md)对照两个方向的单次降阶、交替降阶、齐次残差和笛卡尔位移。已有的区间选择和端点导数见[极短区间对照](smlib.md)。

[曲面移除节点](smlib-tensor-removal.md)核对 U、V 和双向移除、部分写回、极短区间的超时输入与独立位移验收。

[移除节点和光顺接头](smlib-knots.md)核对单点、多重、全局和约束移除，以及已有累计位移保护与逐次调用的差别。

[逐面拼装](assemble-checks.md)核对规范编号、反向面域与来源历史。[支撑面延伸倒角](carry-results.md)区分直接成功、延伸裁剪及拒绝。[显示计划](display-plan.md)分别检查共享参数数据和独立生成网格的结果。

[倒圆面母线和积分](mitre-support.md)在 4,000 张面上核对 26 个积分量，并用两个独立比较器交叉核实结果。[双半径倒圆整件复验](mitre-march.md)核对固定组、随机尺寸、朝向和双向选边，保留[旧版差异](mitre-boundary.md)。[倒圆截面迭代](roll-step.md)从预测参数开始核对法平面求交。[边界候选校正](roll-correction.md)单独检查后续的两次求解、间隙和最终判定。

[管网和控制笼](pipe.md)逐项核对 7 种查询，并检查扫掠和接头控制网的边界与顶点扇区。[运行时错误与恢复](runtime-failures.md)核对 9 个接口的状态和错误传播。

[任务取消与进度](runtime.md)核对组合令牌和嵌套任务的行为，在 STEP、布尔及片体建模中逐个中断并检查恢复结果。

[旋转片体](revolved-sheet.md)分别核对旋转控制网、原库有向面环、周期接缝拆分、极点、嵌套壳和渲染焊接。

[无端盖拉伸片体](swept-sheet.md)核对 10 万组有向拓扑与加权控制点，另列几何接触和周期缝的差异。

[平面片体编辑](planar-edit.md)核对建面、取消裁剪与平面偏移，另测延伸、加厚和来源追踪。

[平面片体](planar.md)核对支撑平面、有向环、孔洞与嵌套岛，另测面积、形心和渲染边界。

[球体构造](balls.md)核对单面实体、极点、经线、完整控制网和变换后的曲面。

[多面联合重建与 STEP 单实体交换](refit.md)核对拟合、整面误差、共边连续性、跨内核往返和 Unicode 字符。

[曲面控制网](nets.md)对比控制点、闭合接缝、塌缩边界、近邻点、折痕异常与可删除节点。

[DXF 几何](dxf.md)逐项核对单位换算、轴向、角度、凸度弧、保守包围盒、完整曲线识别及路径转换。

[记录求值与轮廓分段](records.md)核对开口草图、裁剪结果、两曲面交线、四阶偏导与点投影，另从原生 SMLib 读取椭圆控制网。

[区域查询与偏移](regions.md)核对孔洞、共边、相切圆弧、消失的偏移边及平面截面，附 Rust 和 NVIDIA 对照步骤。

[方向测量与拉伸选面](levels.md)对照实体和世界包围盒的投影、严格越界、端部伸出量、拉伸方向与分型面计数。

[曲线降阶](smlib-reduction.md)核对平面、空间单次和连续降阶的公差、残差、返回状态与控制点，另列保形失败和额外验收的限制。

[曲线与曲面升阶](smlib-elevation.md)按 SMLib 的控制点、权重与节点逐位核对，另列原版保形误差和带公差的验收结果。

[局部求解与三次曲线分段](smlib-properties.md)核对两个原版的分歧、失败回滚和高精度半径。

[曲线反转与直线](smlib-orientation.md)对照原始数组、反转后的有效区间、重合端点和建模入口。

[曲面反转](smlib-reversal.md)对照 U、V 两个方向的节点、控制网、建模拒绝、法向和输出网格。

[等参数线](smlib-iso.md)比较两个方向的节点插入、断开处的拒绝和非夹持端点的几何误差。

[端点插值与齐次参数](smlib-end-fit.md)核对导数、切向、节点左右区间和四维距离，单列原始输出与采样验收结果。

[全局插值](smlib-interpolation.md)记录曲线和张量曲面的原版对照、节点有效性和独立代回误差。[带状方程](affine.md)还比较未缩放的 LU 矩阵和除法边界。

[SMLib 严格核对清单](smlib.md)逐项记录已有实现的源码对照和双精度位型检查，含旧版差异与切分误差。

[直线与 NURBS 曲面求交](surface-lines.md)以 NVIDIA SMLib 为验收基准，分开比较孤立点、区间端点和 SolidCore 返回值。

[实体查询](query.md)核对射线、孔壁、材料分类、等距最近点、参数裁剪、按快照保留的查询和大轮廓拾取性能。

[可展面和曲面查询](develop.md)覆盖 20 项方法，记录展开误差、平面投影差异、NVIDIA 原函数对照与计时。

[仿射变换和轮廓](affine.md)记录 38 项方法对照、独立数学检查及带状求解的 NVIDIA、Rust 和 C++ 三方计时。

[草图几何与截面](sketch.md)记录 25 个平面接口的逐项对照、圆弧和截面极值、孔洞与窄壁穿越，以及三项耗时。

[有理边界](rims.md)核对拟合边与原生样条的上界、状态和计算预算。[解析曲线](analytic.md)逐项检查五种椭圆查询和五种草图段，单独记录最近点差异。

[拼接与重建](joints.md)记录曲线编辑对照、误差上界检查和四项单线程计时。

[平面截交、拾取与投影](sections.md)检查原版与独立计算结果，分开计时公开接口与已构造曲线上的底层查询。

[曲线投影](smlib-projections.md)分别检查 SMLib 的局部极值、法向和全局最近点。报告保存原版与本地共有的距离反例。

[SMLib 曲线测量对照](smlib-lengths.md)分别记录原版一致性和解析精度。[曲线与路径基准](curves.md)逐项核对空间距离、圆弧、共享边、平面拟合和单侧导数，另用独立积分检查定位残差。

[基准与测量](datums.md)核对直线参数、基准面的原点和方向、点距离的舍入界及退化输入。

[实体运动扫掠](motions.md)核对运动包络的面积、体积、质心、拓扑及原版拒绝的案例。

[点路径扫掠](point-sweeps.md)核对空间拐角、导轨、缩放、扭转和向心样条，另查接缝数量及历史回退。

[螺旋扫掠](helices.md)用截面积分和原版实体核对质量属性，单独记录连续侧壁分面差异。

[多截面放样与路径扫掠](lofts.md)覆盖尖顶与圆顶、带孔截面、曲线插值、连续弯管、环路与仿射站点。

[曲线拉伸与拔模](extrusions.md)覆盖直线、圆弧、样条、薄壁管和斜向拉伸。用独立积分与 SolidCore 检查质量属性，单列双方精度差异。

[旋转实体](turns.md)逐件核对十类闭合截面、通孔和尖点的几何属性，单独统计拓扑分片差异。

[圆台和阶梯锥孔](tapers.md) 覆盖周期壁拆分、通孔与盲孔的差异、原生 STEP 复读和面级核对。

[曲边锥壁](walls.md) 对照上游原始文件和测试拟合器，检查周期接缝、六档网格、独立积分与导出前后的几何量。

[圆角件整件验证](fillets.md) 核对四个凹口的裁剪、质量属性、独立截面积分、三角化和 STEP 往返。

[UV 参数曲线与圆角件](trims.md) 对照两侧拟合、整段误差、解析投影和有理样条求值。

[多台阶圆柱](profiles.md) 核对周期缝拆分、窄台面、双向 STEP 交换和圆角件的空间边偏差。

[有理旋转面](revolutions.md) 对照五类实体的两种 UV 排列、整件轴线、等分取点与原始圆角件的四张支撑面。

[装配对照](assemblies.md) 验证产品层级、共享实体、世界变换、圆边分段和整体质量属性。

[实体拉伸对照](prisms.md) 涵盖 8 类、10 万个模型的原版复核、三角形独立积分和回归记录。

[文件交换逐项验收](io-report.md) 记录 20 条路径的 10 万次有效输入与 10 万次损坏输入、原版复核的边界和发现的精度缺陷。

## 正确性

下面的三方数据和性能表保留旧版列收缩实现的记录。当前张量面求导和切分请查看 [SMLib 逐位对照](smlib.md)。旧版性能数据不适用于当前求导顺序。

- [SolidCraft 固定版本](https://github.com/tangency-labs/solidcraft/tree/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore) 的 `solidcore-nurbs`、`solidcore-tess`、`solidcore-step` 用 Cargo 锁定版本独立编译。[NVIDIA SMLib](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib) 的 224 个源文件另编为静态库，只供对照程序使用。生产目标不链接任何参考实现。
- [生成器](fixtures.py) 以固定种子 20261219 组合 1 至 16 次、非均匀节点、重复节点、权重、端点、近端点与大平移。1,024 张曲面各取 110 点，每套实现产生 2,027,520 个双精度分量。比较位置、两个一阶偏导、三个二阶偏导。单分量误差为绝对差除以两端绝对值及 1 的最大值，阈值为 1e-8。非有限值、长度不符或任何越界都使运行失败。
- [裁切对照](reference.rs) 逐行、逐列调用 Rust 的 `segment_guide_data`，对照 C++ 两方向连续裁切。1,024 组输出维数一致，1,420,663 个数包含节点数量、节点和齐次控制网。归一化最大差 3.08e-15，阈值 1e-12。为了降低窄区间混合导数误差，C++ 从较近端插值。与 Rust 有末位差异，C++ 的三种后端逐字节一致。
- [几何回归](../solid-test.cc) 单独验证形状、圆弧导数、分段、断口两侧、等参线、切口连续性、投影、精度和资源上限。128×129 控制网回归保留 2e-8 的混合导数绝对阈值。1,024 组渲染压力样本检查接缝、定向、单扇区、边界、欧拉示性数和几何偏差。
- [文件回归](../solid-io-test.cc) 完成 1,024 张不同带权张量曲面的 STEP 与 IGES 写出和重读，共 2,048 次往返，另对 STEP、IGES 和 DXF 做 4,998 次前缀截断及单字节变异。变异输入可能仍合法，检查的是失败时不发布部分几何。由 [Rust STEP 读取器](step-reference.rs) 独立复读 C++ 写出的两条曲线与两张曲面，8,580 个采样位置与解析值相符。
- [点云回归](../solid-scan-test.cc) 为 XYZ、ASC、PTS、PCD 和 PLY 各写出 65,536 个点，分别通过内存和单文件复读并逐项检查。另核对手工构造的大端 PLY、重叠回拷的 LZF 载荷与 [Open3D 样本](scan-reference.py) 的 16 个位置和颜色。
- [网格交换](../solid-mesh-io-test.cc) 将半径 2、弦高 0.01 的球面离散为 1,980 个三角形，核对 STL 两种编码、OBJ、glTF、GLB 和 3MF 的文件和内存复读。每个三角形角点、方向与网格有向体积保持一致。三角化相对解析体积偏差 −0.789%。另以 [Python ZIP 和 XML 解析](verify-tags.py) 核对两个对象、八个面标记、名称和双精度位置。
- 串行、内置线程池、Common oneTBB 的四个测试程序均通过。12 次 macOS `leaks --atExit` 都报告 0 字节泄漏。默认 oneTBB 包的代理分配器触发检查范围警告。通过 `--tbb_root` 仅链接调度库后又执行 4 次，均为零且无此警告。另用 Clang 的 AddressSanitizer 和 UndefinedBehaviorSanitizer 运行串行版四项测试。结果只覆盖本次执行的路径。

| 与 C++ 比较 | 最大位置绝对差 | 最大一阶绝对差 | 最大二阶绝对差 | 最大归一化差 | 超限分量 |
| --- | ---: | ---: | ---: | ---: | ---: |
| SolidCraft | 2.00e-11 | 1.19e-9 | 9.20e-7 | 8.41e-9 | 0 |
| SMLib | 2.36e-11 | 2.27e-9 | 9.27e-7 | 8.09e-9 | 0 |

## 旧版采样性能

macOS arm64，10 个逻辑处理器，Apple Clang 17，C++20 Release，Rust release。每张有理曲面在 U、V 各取 256 个参数，共 65,536 点，包含结果缓冲区分配和写入，不计文件解析、建模和输出文件写入。3 批轮换程序次序，各预热 1 次，取其余 27 次耗时的中位数，单位 ms。Rayon 跑 10 个线程，oneTBB 使用默认并发度，未绑定 CPU。

| 次数 | Rust 逐点 | SMLib 逐点 | C++ 逐点 | C++ 批量串行 | Rust Rayon | C++ oneTBB | 逐点比 | 串行批量比 | 并行比 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 2 | 10.238 | 12.288 | 6.114 | 0.831 | 2.452 | 0.390 | 1.67× | 12.32× | 6.29× |
| 3 | 12.365 | 19.234 | 7.734 | 0.990 | 3.139 | 0.381 | 1.60× | 12.49× | 8.24× |
| 5 | 18.576 | 39.213 | 11.633 | 1.286 | 4.233 | 0.405 | 1.60× | 14.44× | 10.45× |
| 8 | 31.865 | 84.440 | 21.626 | 1.765 | 7.133 | 0.611 | 1.47× | 18.06× | 11.68× |
| 16 | 80.932 | 285.876 | 62.885 | 3.171 | 18.811 | 0.797 | 1.29× | 25.52× | 23.59× |

逐点比和串行批量比都以 Rust 的 `EvalSurface::jet` 逐点循环为基线。批量接口复用每个方向的基函数和导数。并行比以测试程序用 Rayon 并发调用同一 Rust 接口为基线。SMLib 调用 `N_SrfDerivs`，单列原始时间。三者都输出相同的六组三维量。批量比不代表任意散点或完整 CAD 操作的提速。

[最终构建摘要](results/release/summary.json) · [全部轮次和输出摘要值](results/release/timings.csv) · [较忙时段的独立测量](results/busy/summary.json) · [较忙时段原始数据](results/busy/timings.csv)。较忙时段三次曲面 oneTBB 中位数 1.089 ms，最终构建为 0.381 ms。短任务受系统调度影响明显，不能承诺固定倍数。

[分配计数](../solid-allocations.cc) 只统计普通 C++ new 和 new[]。预先建好投影器后，串行 256 轮求值和投影共 0 次，256×256 三次网格首次 1 次，复用缓冲区 16 轮新增 0 次。内置线程池对应为 0、54、322 次，包含任务队列开销。此计数不覆盖所有 C 分配、对齐分配或运行时内部的内存池。

## 显示网格

弦高 0.01，按三角形顶点、三条边中点和重心检查到解析面的距离。所有样本的有向边各有一条互反边，球面与环面欧拉示性数分别为 2 和 0。这里比较的是 Rust 的完整 B-rep 布局和 C++ 单解析面的显示质量。工作量不同，因此不计算加速比。

| 模型 | C++ 面数 | Rust 面数 | C++ 最大采样偏差 | Rust 最大采样偏差 | C++ 相对体积误差 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 半径 4 的球 | 3,906 | 3,968 | 0.009773 | 0.009649 | −0.406% |
| 主半径 6、管半径 1.5 的环面 | 6,786 | 5,952 | 0.009731 | 0.009926 | −0.519% |

## 头文件与联合构建

逐个编译 `solid` 和共享网格编解码目录下的头文件。单独包含 `tensor.h` 曾暴露缺失的 GLM 三维向量声明，已补齐直接依赖。Solid 与 Soup 联合构建还运行 [Soup 独立读写检查](../soup-io-reference.py)，并编译运行[带孔板与曲面例子](../../../components/turbo-shape/doc/solid/start.md)。

以下命令从项目根目录运行，`GLM_INCLUDE` 指向包含 `glm` 的目录。

```bash
set -e
cd components/turbo-shape
find solid base/io/mesh -name '*.h' -print | while IFS= read -r header; do
    printf '#include "%s"\n' "$header" | clang++ -x c++ -std=c++20 -DTS_SERIAL=1 \
        -DGLM_ENABLE_EXPERIMENTAL -Wall -Wextra -Werror -I. -isystem "$GLM_INCLUDE" -fsyntax-only -
done
cd ../..
```

## 复现

在仓库根目录使用可写临时目录。将 `SOLIDCRAFT` 和 `USD_BREP` 指向上面标出的两个固定版本源码根目录。需要 xmake、Python 3、clang++、Cargo、rustc 及对应的依赖缓存。两套外部程序只用于离线核对。

```bash
set -e
export OUT="$(mktemp -d)"
export SUITE="$PWD/benchmark/turbo-shape/solid"
python3 "$SUITE/../solid-inventory.py" "$SOLIDCRAFT" "$OUT/api.csv" \
    --check-coverage "$SUITE/../../../components/turbo-shape/doc/solid/coverage.md"
python3 "$SUITE/commands.py" "$SOLIDCRAFT/docs/features.md" "$OUT/commands.csv"
python3 "$SUITE/formats.py" "$SOLIDCRAFT/crates/io/src/formats.rs" "$OUT/formats.csv"
python3 "$SUITE/scan-reference.py" "$SOLIDCRAFT/crates/io/src/pcd.rs" "$OUT/open3d.pcd"
python3 "$SUITE/fixtures.py" "$OUT/data"
python3 "$SUITE/build-reference.py" "$SOLIDCRAFT/solidcore" "$USD_BREP/source/SMLib" "$OUT"

python3 "$SUITE/build-io-reference.py" "$SOLIDCRAFT" "$OUT"

for mode in serial pool tbb; do
    export MODE="$mode"
    threads=y
    onetbb=n
    if [ "$mode" = serial ]; then threads=n; fi
    if [ "$mode" = tbb ]; then onetbb=y; fi
    python3 benchmark/run-clean.py -y -m release --turbo_shape_only=y \
        --turbo_shape_solid=y --turbo_shape_occlusion=n --turbo_shape_scripter=n --turbo_shape_tessellation=n \
        --turbo_shape_bvh=n --turbo_shape_subdivision=n --turbo_shape_uv_unfold=n \
        --turbo_shape_threads="$threads" --common_onetbb="$onetbb" \
        --turbo_shape_tests=y --turbo_shape_benchmarks=y -- bash -ec '
        xmake build -j 6 ts-solid-test ts-solid-io-test ts-solid-scan-test ts-solid-mesh-io-test \
            ts-solid-corner-test ts-solid-corner-compare ts-solid-mitre-test \
            ts-solid-segment-compare ts-solid-flush-compare ts-solid-round-compare \
            ts-solid-piece-compare ts-solid-split-test ts-solid-wire-test ts-solid-division-test ts-solid-system-test ts-solid-thread-compare ts-solid-stroke-compare ts-solid-drawing-compare ts-solid-hatch-compare ts-solid-pair-compare ts-solid-roll-compare \
            ts-solid-proof-compare ts-solid-stored-compare \
            ts-solid-assemble-compare ts-solid-carry-compare ts-solid-display-compare \
            ts-solid-capabilities ts-solid-contact-compare ts-solid-import-compare ts-solid-backend-compare ts-solid-roll-station \
            ts-solid-roll-step ts-solid-roll-correction ts-solid-pipe-compare ts-solid-runtime-failure-compare \
            ts-solid-union-compare ts-solid-runtime-test ts-solid-held-compare ts-solid-operation-compare ts-solid-rail-compare ts-solid-flat-test ts-solid-axis-compare ts-solid-axis-test ts-solid-outline-compare ts-solid-level-compare ts-solid-region-compare ts-solid-record-compare ts-solid-dxf-compare ts-solid-dxf-path-compare ts-solid-net-compare ts-solid-refit-compare ts-solid-edit-test ts-solid-crossing-compare ts-solid-ball-compare ts-solid-planar-compare \
            ts-solid-allocations ts-solid-pick-compare ts-solid-compare ts-solid-curve-compare ts-solid-topology-compare ts-solid-edge-compare ts-solid-plane-compare ts-solid-closest-compare ts-solid-point-set-compare ts-solid-cubic-compare ts-solid-property-compare ts-solid-length-compare ts-solid-projection-compare ts-solid-interpolation-compare ts-solid-end-fit-compare ts-solid-elevation-compare ts-solid-knot-compare ts-solid-io-stress ts-solid-body-test ts-solid-step-test ts-solid-patch-test ts-solid-body-compare ts-solid-placement-compare ts-solid-placement-time ts-solid-fit-time ts-solid-region-stress ts-solid-query-scale
        bin="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
        leaks --atExit -- "$bin/ts-solid-test"
        leaks --atExit -- "$bin/ts-solid-body-test"
        leaks --atExit -- "$bin/ts-solid-step-test"
        leaks --atExit -- "$bin/ts-solid-patch-test"
        "$bin/ts-solid-query-scale" > "$OUT/query-scale-$MODE.csv"
        "$bin/ts-solid-query-scale" --pick > "$OUT/pick-scale-$MODE.csv"
        "$bin/ts-solid-region-stress"
        cp "$bin/ts-solid-pick-compare" "$OUT/pick-$MODE"
        cp "$bin/ts-solid-round-compare" "$OUT/round-$MODE"
        cp "$bin/ts-solid-piece-compare" "$OUT/piece-$MODE"
        cp "$bin/ts-solid-split-test" "$OUT/split-$MODE"
        cp "$bin/ts-solid-wire-test" "$OUT/wire-$MODE"
        cp "$bin/ts-solid-division-test" "$OUT/division-$MODE"
        cp "$bin/ts-solid-system-test" "$OUT/system-$MODE"
        cp "$bin/ts-solid-stroke-compare" "$OUT/stroke-$MODE"
        cp "$bin/ts-solid-drawing-compare" "$OUT/drawing-$MODE"
        cp "$bin/ts-solid-pair-compare" "$OUT/pair-$MODE"
        cp "$bin/ts-solid-capabilities" "$OUT/capabilities-$MODE"
        cp "$bin/ts-solid-contact-compare" "$OUT/contact-compare-$MODE"
        cp "$bin/ts-solid-proof-compare" "$OUT/proof-compare-$MODE"
        cp "$bin/ts-solid-stored-compare" "$OUT/stored-compare-$MODE"
        cp "$bin/ts-solid-assemble-compare" "$OUT/assemble-compare-$MODE"
        cp "$bin/ts-solid-carry-compare" "$OUT/carry-compare-$MODE"
        cp "$bin/ts-solid-display-compare" "$OUT/display-compare-$MODE"
        cp "$bin/ts-solid-import-compare" "$OUT/import-compare-$MODE"
        cp "$bin/ts-solid-backend-compare" "$OUT/backend-compare-$MODE"
        cp "$bin/ts-solid-roll-station" "$OUT/roll-station-$MODE"
        cp "$bin/ts-solid-roll-step" "$OUT/roll-step-$MODE"
        cp "$bin/ts-solid-roll-correction" "$OUT/roll-correction-$MODE"
        cp "$bin/ts-solid-pipe-compare" "$OUT/pipe-$MODE"
        cp "$bin/ts-solid-runtime-failure-compare" "$OUT/runtime-failure-$MODE"
        cp "$bin/ts-solid-roll-compare" "$OUT/roll-$MODE"
        cp "$bin/ts-solid-union-compare" "$OUT/union-$MODE"
        cp "$bin/ts-solid-hatch-compare" "$OUT/hatch-$MODE"
        cp "$bin/ts-solid-runtime-test" "$OUT/runtime-test-$MODE"
        cp "$bin/ts-solid-held-compare" "$OUT/held-$MODE"
        cp "$bin/ts-solid-corner-test" "$OUT/corner-test-$MODE"
        cp "$bin/ts-solid-mitre-test" "$OUT/mitre-test-$MODE"
        cp "$bin/ts-solid-corner-compare" "$OUT/corner-$MODE"
        cp "$bin/ts-solid-operation-compare" "$OUT/operation-$MODE"
        cp "$bin/ts-solid-rail-compare" "$OUT/rail-$MODE"
        cp "$bin/ts-solid-thread-compare" "$OUT/threads-$MODE"
        cp "$bin/ts-solid-flat-test" "$OUT/flat-$MODE"
        cp "$bin/ts-solid-axis-compare" "$OUT/axes-$MODE"
        cp "$bin/ts-solid-axis-test" "$OUT/axisbody-$MODE"
        cp "$bin/ts-solid-outline-compare" "$OUT/outline-$MODE"
        cp "$bin/ts-solid-level-compare" "$OUT/levels-$MODE"
        cp "$bin/ts-solid-region-compare" "$OUT/regions-$MODE"
        cp "$bin/ts-solid-record-compare" "$OUT/records-$MODE"
        cp "$bin/ts-solid-dxf-compare" "$OUT/dxf-$MODE"
        cp "$bin/ts-solid-dxf-path-compare" "$OUT/dxf-path-$MODE"
        cp "$bin/ts-solid-planar-compare" "$OUT/planar-$MODE"
        cp "$bin/ts-solid-ball-compare" "$OUT/balls-$MODE"
        "$bin/ts-solid-edit-test"
        cp "$bin/ts-solid-edit-test" "$OUT/edit-$MODE"
        cp "$bin/ts-solid-crossing-compare" "$OUT/crossing-$MODE"
        cp "$bin/ts-solid-refit-compare" "$OUT/refit-$MODE"
        cp "$bin/ts-solid-net-compare" "$OUT/nets-$MODE"
        cp "$bin/ts-solid-segment-compare" "$OUT/segment-$MODE"
        cp "$bin/ts-solid-flush-compare" "$OUT/flush-$MODE"
        cp "$bin/ts-solid-patch-test" "$OUT/generator-$MODE"
        cp "$bin/ts-solid-fit-time" "$OUT/fit-$MODE"
        cp "$bin/ts-solid-placement-time" "$OUT/placement-time-$MODE"
        cp "$bin/ts-solid-placement-compare" "$OUT/placement-$MODE"
        cp "$bin/ts-solid-body-compare" "$OUT/body-$MODE"
        leaks --atExit -- "$bin/ts-solid-io-test" "$OUT/$MODE.step"
        leaks --atExit -- "$bin/ts-solid-scan-test" "$OUT/open3d.pcd"
        leaks --atExit -- "$bin/ts-solid-mesh-io-test" "$OUT/$MODE.3mf"
        python3 "$SUITE/verify-tags.py" "$OUT/$MODE.3mf"
        "$OUT/step-reference" "$OUT/$MODE.step"
        "$bin/ts-solid-allocations"
        mkdir "$OUT/exchange-$MODE"
        "$bin/ts-solid-io-stress" "$OUT/exchange-$MODE" 5000 > "$OUT/exchange-$MODE/timing.csv"
        cp "$bin/ts-solid-plane-compare" "$OUT/plane-$MODE"
        cp "$bin/ts-solid-point-set-compare" "$OUT/point-set-$MODE"
        cp "$bin/ts-solid-closest-compare" "$OUT/closest-$MODE"
        cp "$bin/ts-solid-edge-compare" "$OUT/edge-$MODE"
        cp "$bin/ts-solid-topology-compare" "$OUT/topology-$MODE"
        cp "$bin/ts-solid-cubic-compare" "$OUT/cubic-$MODE"
        cp "$bin/ts-solid-property-compare" "$OUT/property-$MODE"
        cp "$bin/ts-solid-curve-compare" "$OUT/curve-$MODE"
        cp "$bin/ts-solid-knot-compare" "$OUT/knot-$MODE"
        cp "$bin/ts-solid-elevation-compare" "$OUT/elevation-$MODE"
        cp "$bin/ts-solid-interpolation-compare" "$OUT/interpolation-$MODE"
        cp "$bin/ts-solid-end-fit-compare" "$OUT/end-fit-$MODE"
        cp "$bin/ts-solid-projection-compare" "$OUT/projection-$MODE"
        cp "$bin/ts-solid-length-compare" "$OUT/length-$MODE"
        cp "$bin/ts-solid-compare" "$OUT/$MODE"
        "$OUT/$MODE" "$OUT/data/random.txt" "$OUT/$MODE.bin" 1 > "$OUT/$MODE.log"
        "$OUT/$MODE" "$OUT/data/random.txt" "$OUT/$MODE-cut.bin" 1 cut > "$OUT/$MODE-cut.log"
    '
done
for mode in pool tbb; do
    cmp "$OUT/serial.bin" "$OUT/$mode.bin"
    cmp "$OUT/serial-cut.bin" "$OUT/$mode-cut.bin"
    cmp "$OUT/serial.3mf" "$OUT/$mode.3mf"
    cmp "$OUT/serial.step" "$OUT/$mode.step"
done
python3 -B "$SUITE/topology.py" "$OUT/topology-serial" "$OUT/topology-reference" "$OUT/topology-base.json" --timing "$OUT/topology-timing.json"
python3 -B "$SUITE/topology.py" "$OUT/topology-serial" "$OUT/topology-reference" "$OUT/topology-stress.json" --count 100000 --seed 44557
python3 -B "$SUITE/contacts.py" "$OUT/topology-serial" "$OUT/contacts-reference" "$OUT/contacts-base.json" --timing "$OUT/contacts-timing.json"
python3 -B "$SUITE/contacts.py" "$OUT/topology-serial" "$OUT/contacts-reference" "$OUT/contacts-stress.json" --count 100000 --seed 83161
python3 -B "$SUITE/parts.py" "$OUT/topology-serial" "$OUT/contacts-reference" "$OUT/parts-base.json" --timing "$OUT/parts-timing.json"
python3 -B "$SUITE/parts.py" "$OUT/topology-serial" "$OUT/contacts-reference" "$OUT/parts-stress.json" --count 100000 --seed 4297
python3 -B "$SUITE/compound.py" "$OUT/topology-serial" "$OUT/contacts-reference" "$OUT/compound-base.json"
python3 -B "$SUITE/smlib-separation.py" "$OUT/topology-serial" "$OUT/smlib-topology" "$OUT/smlib-separation.json"
python3 -B "$SUITE/topology-grid.py" "$OUT/topology-serial" "$OUT/topology-reference" "$OUT/topology-grid.json"
python3 -B "$SUITE/face-projection.py" "$OUT/closest-serial" "$OUT/smlib-closest" "$OUT/closest-reference" "$OUT/closest-base.json" --timing "$OUT/closest-timing.json"
python3 -B "$SUITE/face-projection.py" "$OUT/closest-serial" "$OUT/smlib-closest" "$OUT/closest-reference" "$OUT/closest-stress.json" --count 100000 --seed 710038
python3 -B "$SUITE/smlib-planes.py" "$OUT/plane-serial" "$OUT/smlib-planes" "$OUT/smlib-planes-base.json" --timing "$OUT/smlib-planes-timing.json"
python3 -B "$SUITE/smlib-planes.py" "$OUT/plane-serial" "$OUT/smlib-planes" "$OUT/smlib-planes-stress.json" --count 100000 --seed 514807
python3 -B "$SUITE/plane-charts.py" "$OUT/plane-serial" "$OUT/smlib-planes" "$OUT/plane-reference" "$OUT/plane-charts-base.json"
python3 -B "$SUITE/plane-charts.py" "$OUT/plane-serial" "$OUT/smlib-planes" "$OUT/plane-reference" "$OUT/plane-charts-stress.json" --count 100000 --seed 514807
python3 -B "$SUITE/bilinear.py" "$OUT/plane-serial" "$OUT/smlib-planes" "$OUT/bilinear.json" --timing "$OUT/bilinear-timing.json"
python3 -B "$SUITE/smlib-edges.py" "$OUT/edge-serial" "$OUT/smlib-edges" "$OUT/smlib-edges-base.json" --timing "$OUT/smlib-edges-timing.json"
python3 -B "$SUITE/smlib-edges.py" "$OUT/edge-serial" "$OUT/smlib-edges" "$OUT/smlib-edges-stress.json" --count 100000 --seed 201392
python3 -B "$SUITE/smlib-topology.py" "$OUT/topology-serial" "$OUT/smlib-topology" "$OUT/topology-reference" "$OUT/smlib-topology.json"
python3 -B "$SUITE/smlib-properties.py" "$OUT/property-serial" "$OUT/smlib-properties" "$OUT/smlib-properties-base.json"
python3 -B "$SUITE/smlib-properties.py" "$OUT/property-serial" "$OUT/smlib-properties" "$OUT/smlib-properties-holdout.json" --seed 21773 --count 100096
python3 -B "$SUITE/smlib-cubic.py" "$OUT/cubic-serial" "$OUT/smlib-cubic" "$OUT/cubic-reference" "$OUT/smlib-cubic-base.json"
python3 -B "$SUITE/smlib-cubic.py" "$OUT/cubic-serial" "$OUT/smlib-cubic" "$OUT/cubic-reference" "$OUT/smlib-cubic-holdout.json" --seed 75187 --count 12288
python3 -B "$SUITE/smlib-cubic.py" "$OUT/cubic-serial" "$OUT/smlib-cubic" "$OUT/cubic-reference" "$OUT/smlib-cubic-stress.json" --seed 41879 --count 100000
python3 -B "$SUITE/smlib-profile-time.py" "$OUT/property-serial" "$OUT/cubic-serial" "$OUT" "$OUT/smlib-profile-timing.json"
python3 -B "$SUITE/smlib-curves.py" "$OUT/curve-serial" "$OUT/smlib-curves" "$OUT/smlib-curves.json" --shape --timing
python3 -B "$SUITE/smlib-curves.py" "$OUT/curve-serial" "$OUT/smlib-curves" "$OUT/smlib-curves-holdout.json" --shape --seed 99371
python3 -B "$SUITE/smlib-lengths.py" "$OUT/length-serial" "$OUT/smlib-lengths" "$OUT/smlib-lengths.json"
python3 -B "$SUITE/smlib-lengths.py" "$OUT/length-serial" "$OUT/smlib-lengths" "$OUT/smlib-lengths-holdout.json" --seed 89761
python3 -B "$SUITE/smlib-lengths.py" "$OUT/length-serial" "$OUT/smlib-lengths" "$OUT/smlib-lengths-edges.json" --edges
python3 -B "$SUITE/smlib-lengths.py" "$OUT/length-serial" "$OUT/smlib-lengths" "$OUT/smlib-lengths-timing.json" --count 1024 --runs 6
python3 "$SUITE/prisms.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/prisms.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/step-exchange.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/step.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/fillets.py" "$SOLIDCRAFT/solidcore" "$OUT/body-reference" \
    "$OUT/body-serial" "$OUT/fillets.json" --rotations 512
python3 -B "$SUITE/step-corpus.py" "$SOLIDCRAFT/solidcore" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/step-corpus.csv" --sheet-report "$OUT/sheets.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/roofs.py" "$OUT/body-reference" "$OUT/generator-serial" "$OUT/roofs.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/patches.py" "$SOLIDCRAFT/solidcore" "$OUT/body-reference" \
    "$OUT/body-serial" "$OUT/patches.json" --random-rotations 512 --iterations 12
RAYON_NUM_THREADS=1 python3 -B "$SUITE/roofs.py" "$OUT/body-reference" "$OUT/generator-serial" \
    "$OUT/generated-cylinders.json" --cylinders
RAYON_NUM_THREADS=1 python3 -B "$SUITE/roofs.py" "$OUT/body-reference" "$OUT/generator-serial" \
    "$OUT/generated-tubes.json" --tubes
RAYON_NUM_THREADS=1 python3 -B "$SUITE/roofs.py" "$OUT/body-reference" "$OUT/generator-serial" \
    "$OUT/frustums.json" --frustums
RAYON_NUM_THREADS=1 python3 -B "$SUITE/tapers.py" "$SOLIDCRAFT/solidcore" "$OUT/body-reference" \
    "$OUT/body-serial" "$OUT/tapers.json" --random-rotations 512 --iterations 12
RAYON_NUM_THREADS=1 python3 -B "$SUITE/walls.py" "$SOLIDCRAFT/solidcore" "$OUT/body-reference" \
    "$OUT/body-serial" "$OUT/walls.json" --random 512 --sweep --iterations 24
RAYON_NUM_THREADS=1 python3 -B "$SUITE/trims.py" "$SOLIDCRAFT/solidcore" "$OUT/body-reference" \
    "$OUT/body-serial" "$OUT/trims.json" --samples 8192 --trials 5 --rotations 64
RAYON_NUM_THREADS=1 python3 -B "$SUITE/profiles.py" "$SOLIDCRAFT/solidcore" "$OUT/body-reference" \
    "$OUT/body-serial" "$OUT/profiles.json" --random 64 --iterations 12
RAYON_NUM_THREADS=1 python3 -B "$SUITE/revolutions.py" "$SOLIDCRAFT/solidcore" "$OUT/body-reference" \
    "$OUT/body-serial" "$OUT/revolutions.json" --random 128 --iterations 24
RAYON_NUM_THREADS=1 python3 -B "$SUITE/assemblies.py" "$SOLIDCRAFT/solidcore" "$OUT/body-reference" \
    "$OUT/body-serial" "$OUT/assemblies.json" --random 512 --sweep --large --iterations 24
RAYON_NUM_THREADS=1 python3 -B "$SUITE/round-exchange.py" "$OUT/body-reference" \
    "$OUT/body-serial" "$OUT/round-exchange.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/patches.py" "$SOLIDCRAFT/solidcore" "$OUT/body-reference" \
    "$OUT/body-serial" "$OUT/cylinder.json" --cylinder --random-rotations 512 --iterations 12
python3 -B "$SUITE/materials.py" - "$OUT/body-serial" "$OUT/materials-stress.json" --count 100000 --jobs 3
for family in cross islands asymmetric; do
    RAYON_NUM_THREADS=1 python3 -B "$SUITE/materials.py" "$OUT/body-reference" "$OUT/body-serial" \
        "$OUT/materials-$family-time.json" --family "$family" --count 32 --runs 5
done
# 差异复核。仅当原始证据与已核实的两例完全匹配时才继续。
RAYON_NUM_THREADS=1 python3 -B "$SUITE/materials.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/materials.json" --count 4096 --jobs 5 || cmp "$OUT/materials.json" "$SUITE/results/release/materials.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/offsets.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/offsets.json" --count 4096 --jobs 8
RAYON_NUM_THREADS=1 python3 -B "$SUITE/offset_limits.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/offsets-limits.json"
python3 -B "$SUITE/offsets.py" - "$OUT/body-serial" "$OUT/offsets-stress.json" --count 100000 --jobs 2
for family in offset shell transform draft thicken symmetric; do
    RAYON_NUM_THREADS=1 python3 -B "$SUITE/offsets.py" "$OUT/body-reference" "$OUT/body-serial" \
        "$OUT/offsets-$family-time.json" --family "$family" --count 64 --runs 5
done
RAYON_NUM_THREADS=1 python3 -B "$SUITE/blends.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/blends.json" --count 4096
python3 -B "$SUITE/blends.py" - "$OUT/body-serial" "$OUT/blends-stress.json" --count 100000
for family in chamfer round distances each; do
    RAYON_NUM_THREADS=1 python3 -B "$SUITE/blends.py" "$OUT/body-reference" "$OUT/body-serial" \
        "$OUT/blends-$family-time.json" --family "$family" --count 64 --runs 5
done
RAYON_NUM_THREADS=1 python3 -B "$SUITE/booleans.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/booleans.json" --count 1152
python3 -B "$SUITE/booleans.py" - "$OUT/body-serial" "$OUT/booleans-stress.json" --count 100008
for family in corner through skew comb; do
    RAYON_NUM_THREADS=1 python3 -B "$SUITE/booleans.py" "$OUT/body-reference" "$OUT/body-serial" \
        "$OUT/booleans-$family-time.json" --family "$family" --count 64 --runs 5 --closed
done
python3 -B "$SUITE/splits.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/splits.json" --count 4096
python3 -B "$SUITE/splits.py" - "$OUT/body-serial" "$OUT/splits-stress.json" --count 100000
for kind in box imprint sheet; do
    RAYON_NUM_THREADS=1 python3 -B "$SUITE/splits.py" "$OUT/body-reference" "$OUT/body-serial" \
        "$OUT/splits-$kind-time.json" --kind "$kind" --count 256 --runs 5
done
python3 -B "$SUITE/sheet-trims.py" - "$OUT/body-serial" "$OUT/sheet-trims-stress.json" --count 8192
python3 -B "$SUITE/sheet-trims.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/sheet-trims.json" --count 1024
python3 -B "$SUITE/fit-time.py" "$OUT/fit-reference" "$OUT/fit-serial" "$OUT/fit-time.json"
# Keep the strict comparator. Accept only a byte-for-byte replay of the recorded discrepancies.
python3 -B "$SUITE/curves.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/curves.json" --inputs "$OUT/curves.txt" || cmp "$OUT/curves.json" "$SUITE/results/release/curves.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/selection.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/selection.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/wall.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/wall.json" --inputs "$OUT/wall.txt" --timings "$OUT/wall-time.json" || \
    { test -s "$OUT/wall-time.json" && cmp "$OUT/wall.json" "$SUITE/results/release/wall.json"; }
RAYON_NUM_THREADS=1 python3 -B "$SUITE/wall.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/wall-grooves.json" --count 4096 --jobs 3 --recess || \
    cmp "$OUT/wall-grooves.json" "$SUITE/results/release/wall-grooves.json"
python3 -B "$SUITE/wall.py" - "$OUT/body-serial" "$OUT/wall-direct.json" --count 100000 --jobs 2
RAYON_NUM_THREADS=1 python3 -B "$SUITE/wall.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/wall-stress.json" --count 100000 --jobs 5 || \
    cmp "$OUT/wall-stress.json" "$SUITE/results/release/wall-stress.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/query.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/query.json" --inputs "$OUT/query.txt" --timings "$OUT/query-time.json" || \
    { test -s "$OUT/query-time.json" && cmp "$OUT/query.json" "$SUITE/results/release/query.json"; }
RAYON_NUM_THREADS=1 python3 -B "$SUITE/query.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/query-stress.json" --count 100000 --jobs 5 || \
    cmp "$OUT/query-stress.json" "$SUITE/results/release/query-stress.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/develop.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/smlib-band" "$OUT/develop.json" --inputs "$OUT/develop.txt" --timings "$OUT/develop-time.json" || \
    { test -s "$OUT/develop-time.json" && cmp "$OUT/develop.json" "$SUITE/results/release/develop.json"; }
RAYON_NUM_THREADS=1 python3 -B "$SUITE/develop.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/smlib-band" "$OUT/develop-stress.json" --count 100000 || \
    cmp "$OUT/develop-stress.json" "$SUITE/results/release/develop-stress.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/develop.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/smlib-band" "$OUT/probe-sheet.json" --probes --count 12000 --smlib-surface "$OUT/smlib" || \
    cmp "$OUT/probe-sheet.json" "$SUITE/results/release/probe-sheet.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/affine.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/smlib-band" "$OUT/affine.json" --inputs "$OUT/affine.txt" --tiny-turns "$OUT/affine-tiny.json" --timings "$OUT/affine-time.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/affine.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/smlib-band" "$OUT/affine-stress.json" --count 100000
RAYON_NUM_THREADS=1 python3 -B "$SUITE/sketch.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/sketch-extrema.json" --count 10000 --extrema --inputs "$OUT/sketch-extrema.txt"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/sketch.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/sketch.json" --inputs "$OUT/sketch.txt" --rounds 7 --timings "$OUT/sketch-time.json" || \
    { test -s "$OUT/sketch-time.json" && cmp "$OUT/sketch.json" "$SUITE/results/release/sketch.json"; }
RAYON_NUM_THREADS=1 python3 -B "$SUITE/sketch.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/sketch-stress.json" --count 120000 || \
    cmp "$OUT/sketch-stress.json" "$SUITE/results/release/sketch-stress.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/rims.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/rims.json" --inputs "$OUT/rims.txt" --rounds 5 --timings "$OUT/rims-time.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/rims.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/rims-stress.json" --count 100000
RAYON_NUM_THREADS=1 python3 -B "$SUITE/analytic.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/analytic-stress.json" --count 5000 || \
    cmp "$OUT/analytic-stress.json" "$SUITE/results/release/analytic-stress.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/analytic.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/analytic.json" --inputs "$OUT/analytic.txt" --rounds 5 --timings "$OUT/analytic-time.json" || \
    { test -s "$OUT/analytic-time.json" && cmp "$OUT/analytic.json" "$SUITE/results/release/analytic.json"; }
RAYON_NUM_THREADS=1 python3 -B "$SUITE/joints.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/joints.json" --inputs "$OUT/joints.txt" --rounds 5 --timings "$OUT/joints-time.json"
# Replay the nonuniform corpus with its own seed and retain the two sampled elevation failures.
RAYON_NUM_THREADS=1 python3 -B "$SUITE/joints.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/joints-irregular.json" --seed 928714 --irregular --inputs "$OUT/joints-irregular.txt" || \
    cmp "$OUT/joints-irregular.json" "$SUITE/results/release/joints-irregular.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/sections.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/sections.json" --inputs "$OUT/sections.txt" || cmp "$OUT/sections.json" "$SUITE/results/release/sections.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/section-time.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/section-time.json"
python3 -B "$SUITE/datums.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/datums.json" --inputs "$OUT/datums.txt"
python3 -B "$SUITE/motions.py" - "$OUT/body-serial" "$OUT/motions-stress.json" --count 100000
RAYON_NUM_THREADS=1 python3 -B "$SUITE/motion_timing.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/motions-time.json"
# The reference currently refuses ten coaxial screws. Keep the nonzero exit and the report.
RAYON_NUM_THREADS=1 python3 -B "$SUITE/motions.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/motions.json" --count 4096 --inputs "$OUT/motions.txt"
for mode in serial pool tbb; do
    "$OUT/body-$mode" --sketch-trial < "$OUT/sketch-extrema.txt" > "$OUT/sketch-extrema-$mode"
    cmp "$OUT/sketch-extrema-serial" "$OUT/sketch-extrema-$mode"
    "$OUT/body-$mode" --sketch-trial < "$OUT/sketch.txt" > "$OUT/sketch-$mode"
    cmp "$OUT/sketch-serial" "$OUT/sketch-$mode"
    "$OUT/body-$mode" --rim-trial < "$OUT/rims.txt" > "$OUT/rims-$mode"
    cmp "$OUT/rims-serial" "$OUT/rims-$mode"
    "$OUT/body-$mode" --analytic-trial < "$OUT/analytic.txt" | cut -d" " -f1,3- > "$OUT/analytic-$mode"
    cmp "$OUT/analytic-serial" "$OUT/analytic-$mode"
    "$OUT/body-$mode" --joint-trial < "$OUT/joints.txt" > "$OUT/joints-$mode"
    cmp "$OUT/joints-serial" "$OUT/joints-$mode"
    "$OUT/body-$mode" --joint-trial < "$OUT/joints-irregular.txt" > "$OUT/joints-irregular-$mode"
    cmp "$OUT/joints-irregular-serial" "$OUT/joints-irregular-$mode"
    "$OUT/body-$mode" --section-trial < "$OUT/sections.txt" > "$OUT/sections-$mode"
    cmp "$OUT/sections-serial" "$OUT/sections-$mode"
    "$OUT/body-$mode" --curve-trial < "$OUT/curves.txt" > "$OUT/curves-$mode"
    cmp "$OUT/curves-serial" "$OUT/curves-$mode"
    "$OUT/body-$mode" --curve-audit < "$OUT/curves.txt" > "$OUT/audit-$mode"
    cmp "$OUT/audit-serial" "$OUT/audit-$mode"
    "$OUT/body-$mode" --datum-trial < "$OUT/datums.txt" > "$OUT/datums-$mode"
    cmp "$OUT/datums-serial" "$OUT/datums-$mode"
    "$OUT/body-$mode" --motion-trial < "$OUT/motions.txt" > "$OUT/motion-$mode"
    cmp "$OUT/motion-serial" "$OUT/motion-$mode"
done
RAYON_NUM_THREADS=1 python3 -B "$SUITE/point_sweeps.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/point-sweeps.json" --count 4096 --jobs 3 --inputs "$OUT/point-sweeps.txt"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/point_limits.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/point-sweeps-limits.json"
python3 -B "$SUITE/point_sweeps.py" - "$OUT/body-serial" "$OUT/point-sweeps-stress.json" \
    --count 100000 --jobs 4
for mode in serial pool tbb; do
    "$OUT/body-$mode" --point-trial < "$OUT/point-sweeps.txt" > "$OUT/points-$mode"
    cmp "$OUT/points-serial" "$OUT/points-$mode"
done
for family in elbow taper_corner twist stretch follow_spline; do
    RAYON_NUM_THREADS=1 python3 -B "$SUITE/point_sweeps.py" "$OUT/body-reference" "$OUT/body-serial" \
        "$OUT/point-sweeps-$family-time.json" --family "$family" --count 32 --runs 5
done
RAYON_NUM_THREADS=1 python3 -B "$SUITE/helices.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/helices.json" --count 4096 --jobs 3 --inputs "$OUT/helices.txt"
python3 -B "$SUITE/helices.py" - "$OUT/body-serial" "$OUT/helices-stress.json" --count 100000 --jobs 4
RAYON_NUM_THREADS=1 python3 -B "$SUITE/helix_limits.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/helices-limits.json"
RAYON_NUM_THREADS=1 python3 -B "$SUITE/helix_exchange.py" "$OUT/body-reference" "$OUT/body-serial" \
    "$OUT/helices-step.json" --count 128
for mode in serial pool tbb; do
    "$OUT/body-$mode" --helix-trial < "$OUT/helices.txt" > "$OUT/helix-$mode"
    cmp "$OUT/helix-serial" "$OUT/helix-$mode"
done
for family in square circle law; do
    RAYON_NUM_THREADS=1 python3 -B "$SUITE/helices.py" "$OUT/body-reference" "$OUT/body-serial" \
        "$OUT/helices-$family-time.json" --family "$family" --count 32 --runs 5
done
python3 -B "$SUITE/lofts.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/lofts.json" --count 256
python3 -B "$SUITE/lofts.py" - "$OUT/body-serial" "$OUT/lofts-stress.json" --stress --count 7693
python3 -B "$SUITE/lofts.py" - "$OUT/body-serial" "$OUT/lofts-invalid.json" --invalid --count 1024
python3 -B "$SUITE/lofts.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/lofts-time.json" --count 32 --runs 5
python3 -B "$SUITE/paths.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/paths.json" --count 128
python3 -B "$SUITE/paths.py" - "$OUT/body-serial" "$OUT/paths-stress.json" --stress --count 1024
python3 -B "$SUITE/paths.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/paths-time.json" --count 16 --runs 5
python3 -B "$SUITE/extrusions.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/extrusions.json" --count 512
python3 -B "$SUITE/extrusions.py" - "$OUT/body-serial" "$OUT/extrusions-stress.json" --stress --count 7693
python3 -B "$SUITE/extrusions.py" - "$OUT/body-serial" "$OUT/extrusions-invalid.json" --invalid --count 1024
python3 -B "$SUITE/extrusions.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/extrusions-time.json" --count 64 --runs 5
python3 -B "$SUITE/turns.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/turns.json" --count 128 --runs 5
python3 -B "$SUITE/turns.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/turns-wide.json" --count 512 --runs 0
python3 -B "$SUITE/cylinders.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/cylinder-trial.json"
python3 "$SUITE/prism-timing.py" "$OUT/body-reference" "$OUT/body-serial" "$OUT/prisms.csv"
python3 "$SUITE/verify-io.py" "$OUT/exchange-serial" "$OUT/io-reference" "$OUT/serial" \
    "$OUT/smlib" "$OUT/files.csv" --compare "$OUT/exchange-pool" "$OUT/exchange-tbb"
python3 "$SUITE/compare.py" "$OUT/data" "$OUT/rust" "$OUT/smlib" "$OUT/serial" \
    "$OUT/tbb" "$SOLIDCRAFT/solidcore" "$OUT/report" --batches 3 --repeats 9
```

`run-clean.py` 自动清理每次 xmake 构建。外部参考程序和数据只留在 `OUT` 指定的临时目录。
