# SolidWorks 零件建模能力对照

[使用指南](guide.md) · [SolidCore 接口清单](../../../../benchmark/turbo-shape/solid-api.csv) · [STEP 实体对照](../../../../benchmark/turbo-shape/solid/step.md)

SolidWorks 是长期建模能力目标。SolidCore 固定版本是可执行的算法基准。两项验收分别记录。下表依照 SolidWorks 官方帮助设计零件任务，尚未在 SolidWorks 中自动重放这些模型。

## 用实际零件验收

以 [特征建模](https://help.solidworks.com/2025/English/SolidWorks/acadhelp/c_Feature_based_Models.htm) 和 [特征说明](https://help.solidworks.com/2025/english/SolidWorks/sldworks/c_Features_Top.htm?id=4067bb4f38cf46b4b2b81c05a0b9dcbd) 为参照，同一零件要能生成、修改、检查、回退、重开和继续编辑。独立曲面的计算结果和可供布尔运算的实体分开记录。

| 建模任务 | 现在可执行的部分 | 通过完整验收还需要 |
| --- | --- | --- |
| 多孔安装板 | 直线、圆弧与样条轮廓，圆孔及斜向拉伸，[多区域直边拉伸与镜面对称检查](../../../../benchmark/turbo-shape/solid/materials.md)，正棱柱可改高度，快照撤销与重做，平面 STEP 文件和内存往返 | 尺寸与几何约束、沉头孔、阵列、孔位置依赖、斜切和带孔圆柱面的实体交换 |
| 带肋支架 | [凹截面拉伸、相切圆角拔模与直壁底段](../../../../benchmark/turbo-shape/solid/extrusions.md)，[有限片体分割、选面分界和多体切割](../../../../benchmark/turbo-shape/solid/splits.md)，[平面实体布尔和轴向钻孔](../../../../benchmark/turbo-shape/solid/booleans.md)，[选边、圆角、倒角和端口加工](../../../../benchmark/turbo-shape/solid/blends.md)，短边和间隙检查 | 在已有面上建草图，任意曲面上的合并与切除，肋、自由曲面拔模、通用曲面倒角、沿边变半径圆角及引用保持 |
| 台阶轴和车削槽 | [任意角度旋转](../../../../benchmark/turbo-shape/solid/turns.md)、台阶、环槽、通孔、锥尖、带孔扇形和有理样条母线，原生圆柱、圆管和圆台沿高度分割，[轴截面螺旋扫掠](../../../../benchmark/turbo-shape/solid/helices.md)，闭壳三角化与 STEP 复读 | 多区域合并、封闭内腔、标准螺纹与退刀槽、通用裁剪与剖切后的特征引用 |
| 弯管和变径接头 | [多截面放样、尖顶与圆顶、直线和圆弧弯管、闭合管路、仿射截面](../../../../benchmark/turbo-shape/solid/lofts.md)、[空间折线、样条、变径和导轨](../../../../benchmark/turbo-shape/solid/point-sweeps.md) | 按[扫掠](https://help.solidworks.com/2025/english/SolidWorks/sldworks/HIDD_DVE_FEAT_SWEEP.htm?id=23.6.37)和[放样](https://help.solidworks.com/2025/english/solidworks/sldworks/c_Lofts_top.htm)验证截面匹配、导轨、扭转、切向、双层管壁和闭壳 |
| 薄壁外壳 | [开口抽壳、平面加厚、选面移动、偏移和拔模](../../../../benchmark/turbo-shape/solid/offsets.md) | 任意曲面偏置与加厚、封闭内腔、厚度变化、消失面处理、自交与局部修复 |
| 导入零件编辑 | 单壳平面与张量积曲面组合、多体 STEP、单位换算、识别可调高度的棱柱、替换同边界的样条面、独立圆形面片 | 任意裁剪环、周期缝、多壳与空腔、IGES 实体、缝合修复、持久拓扑命名 |
| 装配 | STEP 多级产品、引用同一实体的不同实例、局部和世界变换、按密度累计质量与惯性 | 配合与关节求解、干涉分析、按刚性组汇总、持久引用和完整装配编辑历史 |
| 参数化重建 | 单体不可变快照、修改后提交、失败保持旧版本 | 带依赖的特征树、抑制与重排、稳定引用、增量重建、保存和恢复建模历史 |

## 导入后编辑的实际边界

[原版样本清单](../../../../benchmark/turbo-shape/solid/results/release/step-corpus.csv) 中 11 个文件可以整份往返。原版默认读取器接受 8 份，启用上游测试拟合器后也能读入带鼓包的锥壁和两个内容相同的圆角件。重复边样本在两端均拒绝。每个案例都要保留读入前后的顶点、边、面、包围盒及面积和体积对照。

| 优先回归样本 | 从原始记录核对的几何 | 验收重点 |
| --- | --- | --- |
| [直纹样条补片](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/tests/fixtures/ruled-spline-patch-reparametrised.step) | 5 个平面、1 张样条面、12 条拓扑边，其中 4 条空间曲线为样条 | 已核对双侧参数曲线、曲面重新参数化、共享边采样、闭壳体积与重新打开后的曲面精度 |
| [圆角立方体](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/tests/fixtures/rounded-cube-conic-corners.step) | 6 个平面、20 个有理样条面、48 条边 | 已核对塌缩极点、连接容差、裁剪端点、体积与焊接显示网格。圆角特征的生成与参数修改待实现 |
| [跨缝圆柱](../../../../benchmark/turbo-shape/solid/cylinders.md) | 2 个平面、2 个圆柱面、4 条半圆弧和 2 条直母线 | 已核对两弧端盖、跨周期参数、解析支撑面及整件 STEP 重读。另用 1,024 根空心轴验证孔环、反向内壁和质量属性。单面整圈可以按两片导入，任意裁剪仍需单独处理 |
| [阶梯锥孔](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/tests/fixtures/stepped_tapered_hole.step) | 8 个平面、2 个锥面、18 条拓扑边 | 原件两处自接缝已拆成 4 个锥面，保留环形台阶与孔底。逐面核对面积、两端半径和深度。尚缺按尺寸驱动的钻孔特征 |
| [曲边锥壁](../../../../benchmark/turbo-shape/solid/walls.md) | 2 个平面、1 张圆锥面、1 张直纹面，6 条边 | 两条三次样条作为共享空间边，检查完整闭壳、曲边间隙、六档网格与积分。原版粗容差下的锥面面积有可测偏差 |
| [带圆角的挤出件](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/tests/fixtures/discord-2026-10-30-fillet.step) | 上游拟合后 26 个顶点、39 条边、15 个面 | [已核对四凹口、圆柱分片、焊接网格、体积和 STEP 复读](../../../../benchmark/turbo-shape/solid/fillets.md)。独立编辑圆角半径待实现 |
| [装配提取](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/tests/data/assembly_extract.stp) | 2 个实体定义、10 条装配使用记录、1 个圆柱面 | 已核对两个零件的精确几何、4 个实例的世界变换、三档显示网格与整体质量属性。约束和干涉分析待补 |

## 正确性与速度

1. 每个新算子先对照 SolidCore 的输入约定、参数域、容差、退化分支和失败处理。再核对独立几何量、拓扑和最坏样本。显示三角形不得成为精确实体的唯一来源。
2. 按 [Check Entity](https://help.solidworks.com/2025/english/SolidWorks/Sldworks/t_check_entity_assembly.htm) 组织检查。当前平面及已支持的张量积曲面路径能定位短边和最大裁剪偏差，重新检查壳体连通、退化、定向与非法接触。后续补选区检查、最小曲率半径和所有异常位置。按[导入诊断](https://help.solidworks.com/2025/english/SolidWorks/sldworks/c_Import_Diagnostics_Overview.htm?id=d91ae26f812449eda3865c93397ed65e)另行验收修复后的缝隙、形变和面身份。
3. 修改尺寸、方向与上游草图时，记录依赖面、孔与边的对应，验证历史分叉、失败和取消。当前 STEP 往返保留几何，操作树尚未序列化。几何推断的拉伸方向可能有多个合法选择。
4. 同输入、同精度、同线程数、相同验证范围下单独测建模、检查、预览、三角化和读写。保留失败数、时间分布、峰值内存与样本生成器。10 倍是各项的优化目标。对不同范围的通用算法和专用路径分别报告耗时。
