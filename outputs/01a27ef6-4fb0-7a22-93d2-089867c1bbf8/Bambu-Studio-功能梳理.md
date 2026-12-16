# 拓竹 Bambu Studio 功能梳理

桌面端 FDM / FFF 熔融挤出打印　｜　[正式版 2.9.2.65](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.02.65)　｜　2026-12-16

用户能把设计文件做成可复用的打印工程，决定零件怎么摆、什么位置用哪种材料、喷嘴如何走，再把任务送到机器并跟踪结果。**对标整套产品时，需要分别核对本地软件、设备与固件、在线服务三部分。** [官方项目说明](https://github.com/bambulab/BambuStudio/tree/v02.09.02.65#what-are-bambu-studios-main-features)列出了核心流程，并说明拓竹联网插件可选。没有插件时仍可通过存储卡交付切片结果。

按用户操作归纳为 **22 个模块、220 项功能**。下表可以跳转到各模块。配套的 [Excel 功能清单](./Bambu-Studio-功能清单.xlsx) 可按模块及使用条件筛选，并附设置字段索引。

| 用户阶段 | 功能模块 | 项数 | 要解决的问题 |
| --- | --- | --- | --- |
| 获取模型与工程 | [工程与模型来源](#bs1)、[文件导入与转换](#bs2) | 18 | 打开社区或本地模型，整理成带配置和附件的工程。 |
| 打印准备与装配 | [视图与对象管理](#bs3)、[模型修复与编辑](#bs4)、[朝向与多盘排版](#bs5)、[装配与交付说明](#bs6) | 39 | 检查几何，修复、拆件、定向和分盘，保留装配关系。 |
| 机器和材料准备 | [预设与参数层级](#bs7)、[材料预设与料卷](#bs8) | 24 | 选机型、喷嘴、板材与工艺，区分材料预设和实际料卷。 |
| 切片工艺 | [表面与尺寸精度](#bs9)、[强度与内部结构](#bs10)、[速度与冷却](#bs11)、[支撑与附着](#bs12) | 37 | 控制尺寸、表面、强度、速度、散热、支撑和底板附着。 |
| 多色与多材料 | [配色与多材料](#bs13)、[喷嘴分配与换料](#bs14) | 23 | 把颜色落到材料、喷嘴和换料次序上，控制过渡料损耗。 |
| 切片与预览 | [切片与文件输出](#bs15)、[路径预览与估算](#bs16) | 22 | 生成路径与打印文件，检查走线、换料、时间和成本。 |
| 打印执行与设备 | [设备接入与发送](#bs17)、[打印监控与控制](#bs18)、[供料与烘干](#bs19)、[校准与设备维护](#bs20)、[队列、多机与归档](#bs21) | 49 | 发送、监看、控制、供料、校准、排队和回看记录。 |
| 客户端与帮助 | [客户端与帮助](#bs22) | 8 | 管理偏好、更新、教学和诊断。 |

## 用六个任务检查功能是否连得起来

下表是给自研产品的验收示例。每行贯穿几个模块，方便按用户任务评审覆盖范围。

| 任务 | 典型操作 | 相关模块 | 建议检查的结果 |
| --- | --- | --- | --- |
| 普通单色件 | 导入 STL，选机型、喷嘴、材料与板材。贴床后切片，检查首层与耗时，导出文件或直接打印。 | 01–03、05、07–12、15–18 | 工程能重开，目标机器能执行，预览的首层与实物对应。 |
| 大件拆分与组装 | 导入 STEP，切成带定位件的多个零件，跨盘排放。对照爆炸视图，导出组装指南。 | 02–06、15–16 | 排盘改变后，总成仍能恢复原位。说明书里的零件和打印件能一一对应。 |
| 同盘不同工艺 | 复制零件，给其中一个增加墙层数，只在卡扣附近提高填充。切回逐层预览查看差异。 | 03、07、09–10、16 | 未选中的对象保持原工艺，局部修改只影响指定体积。 |
| 彩色或异材件 | 把纹理映射为项目颜色，分配喷嘴，计算冲刷与擦料塔，再对应到实际料槽。 | 08、12–14、16–19 | 逐层看到预期颜色和喷嘴，换料次数、冲刷量与实装条件能对上。 |
| 打印异常处理 | 同盘多件中有一件脱落。查看相机与状态，在支持的机型跳过失败件，核对剩余任务。 | 16–18、20–21 | 区分任务暂停、单件跳过、整盘停止，能确认设备实际执行状态。 |
| 重复生产 | 复用工程与材料校准值，选择同型号的多台机器分发任务，分别核对发送与打印结果。 | 01、07–08、17–21 | 单机失败单独显示，文件传输成功和实物完成分开记录。 |

## 最容易低估的五处功能边界

1. **同为 3MF，交付目的有区别。** 项目 3MF 需要保留分盘、对象关系、涂色和设置。通用 3MF 方便交换几何。已切片的 `.gcode.3mf` 主要用于查看和执行已有任务。测试时应分别检查能否继续编辑、能否重切片、能否在目标机上打印。[文件菜单](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13337) · [切片包输出](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Plater.cpp#L27959)
2. **材料有四种身份。** “PLA 的温度和最大流量”是预设，“字用白色”是项目分配，“架上哪一卷白色 PLA 还够用”是料卷记录，“本次从哪个槽进料”是发送时的映射。改动其中一个，另外三个未必一起改变。[耗材预设](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L4883) · [料卷管理](https://github.com/bambulab/BambuStudio/releases/tag/v02.06.01.55) · [发送前映射](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L18316)
3. **彩色工作的成本取决于真实路径。** 例如黑底白字铭牌，先决定字与底是否同层，再检查颜色落在哪些层、是否需要频繁换料、清料进入哪里。换了喷嘴分组或实装料槽，还要重新看用料和时间。混合口径是额外能力，2.9.1 的 H3C 和 2.9.2 的 H2D 是官方明确列出的例子。[2.9.1](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.01.70) · [2.9.2](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.02.62)
4. **能切片、能送达、能遥控要分开验收。** 一款机器可有切片配置，却未必支持云打印、摄像头、跳件、回读校准值或异常检测。拓竹的网络插件、账号服务、固件和相关硬件各有作用。适配其他品牌时，逐项核实设备开放的接口。[联网与离线说明](https://github.com/bambulab/BambuStudio#license) · [跳件支持示例](https://github.com/bambulab/BambuStudio/releases/tag/v02.03.00.70)
5. **队列与农场分开算。** Studio 内既有单台设备的任务队列，也有启用后的多设备分发。将任务交给 Bambu Farm Manager 是另一条路径。独立农场软件的全部能力、MakerWorld 社区运营、Handy 移动端以及 Helio 服务内部能力不计入本表。[任务入口](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13221) · [独立农场软件说明](https://blog.bambulab.com/bambu-lab-introduces-local-fleet-control-with-bambu-farm-manager/)

## 功能明细

“本地”指能在桌面端准备或计算，实际打印依然需要兼容设备。“依机型”包含固件、网络通信和传感器条件。“云端”包含账号、区域和服务可用性的限制。链接指向主要依据，界面词条可以核对操作名称，版本说明可追溯引入时的适用范围。模块划分和编号用于本次评审。

<a id="bs1"></a>

### 01　工程与模型来源

**首页、项目**　把模型、设置和装配资料保存成能再次编辑的工程。3MF 工程与通用 3MF 能保留的信息不同。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 01.01 | 新建与最近项目 | 创建工程、打开本地文件，从最近记录继续编辑。 | 本地 | [主窗口 L3201](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/MainFrame.cpp#L3201) |
| 01.02 | 工程保存与另存 | 把多盘模型、摆放、配色和打印配置一起存入 3MF。 | 本地 | [项目说明](https://github.com/bambulab/BambuStudio/tree/v02.09.02.65#what-are-bambu-studios-main-features) |
| 01.03 | 中断恢复 | 按周期备份，异常退出后可尝试恢复未保存的项目。 | 本地 | [准备页 L11784](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Plater.cpp#L11784) |
| 01.04 | 项目介绍 | 编辑模型名称、作者、介绍和图片，随项目交付。 | 本地 | [界面词条 L4957](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L4957) |
| 01.05 | 附带资料 | 把物料清单、组装指南及其他附件放入项目。 | 本地 | [界面词条 L4963](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L4963) |
| 01.06 | 模型社区入口 | 从 MakerWorld 获取模型和打印配置，在桌面端继续调整。 | 云端 | [界面词条 L13270](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13270) |
| 01.07 | 发布与评价 | 向 MakerWorld 上传作品或配置，打印后评价所用配置。 | 云端 | [界面词条 L18742](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L18742) |
| 01.08 | 复用打印历史 | 从账号的打印历史重新打开可用模型。 | 云端 | [2.9.2.65 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.02.65) |

<a id="bs2"></a>

### 02　文件导入与转换

**准备、文件菜单**　把网格、CAD 装配或带纹理模型转换成可切片对象。部分格式只保留几何，纹理和工程设置需另核对。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 02.01 | 网格文件 | 导入 STL、OBJ、AMF，可一次载入多个文件。 | 本地 | [界面词条 L13337](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13337) |
| 02.02 | 3MF 导入方式 | 区分打开工程、仅导入几何和读取配置，避免误换现有参数。 | 本地 | [界面词条 L12816](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L12816) |
| 02.03 | 版本兼容提示 | 识别较新版本的 3MF 和不兼容预设，提示更新或处理。 | 本地 | [界面词条 L14149](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L14149) |
| 02.04 | STEP 与 STP | 把 CAD 曲面转换为网格，调整精度，保留可识别的零件。 | 本地 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/StepMeshDialog.cpp) |
| 02.05 | 彩色与纹理模型 | 读取 OBJ、glTF、GLB 的颜色或纹理，供后续颜色映射。 | 本地 | [2.7.0 首发说明](https://github.com/bambulab/BambuStudio/releases/tag/v02.07.00.55) |
| 02.06 | 标准 3MF 颜色 | 解析标准颜色属性，供模型表面分色使用。 | 本地 | [准备页 L12425](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Plater.cpp#L12425) |
| 02.07 | SVG 图形 | 导入矢量轮廓，可拆分零件或用于表面浮雕。 | 本地 | [界面词条 L17235](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17235) |
| 02.08 | 单位修正 | 纠正以英寸或米设计的模型，恢复正确的毫米尺寸。 | 本地 | [界面词条 L9935](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9935) |
| 02.09 | 外部模型更新 | 从磁盘重载选中零件，或用新的 STL 替换。 | 本地 | [界面词条 L9899](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9899) |
| 02.10 | 几何另存 | 导出单个或多个 STL，或不含拓竹扩展的通用 3MF。 | 本地 | [界面词条 L13353](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13353) |

<a id="bs3"></a>

### 03　视图与对象管理

**准备**　在三维场景中定位零件、查看尺寸并管理层级。对象、零件和实例的编辑范围不同。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 03.01 | 视角与导航 | 旋转、平移、缩放，切换正交方向视图和等轴测视图。 | 本地 | [界面词条 L13280](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13280) |
| 03.02 | 聚焦与选择 | 框选、多选、聚焦当前对象或全场，切换对象和零件选择。 | 本地 | [界面词条 L12943](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L12943) |
| 03.03 | 对象树管理 | 按盘、对象、零件和实例定位内容，重命名、删除或改类型。 | 本地 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/GUI_ObjectList.cpp) |
| 03.04 | 编辑历史 | 复制、粘贴、删除，撤销或重做编辑操作。 | 本地 | [界面词条 L4996](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L4996) |
| 03.05 | 克隆与实例 | 克隆多份对象，添加实例，或单独复制某个零件。 | 本地 | [2.8.2 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.08.02.60) |
| 03.06 | 排除打印 | 把参考对象设为不可打印，保留在场景中作对照。 | 本地 | [界面词条 L9887](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9887) |
| 03.07 | 空间变换 | 按轴移动、旋转、等比或分轴缩放，输入精确位置和尺寸。 | 本地 | [编辑工具 L106](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Gizmos/GLGizmosManager.cpp#L106) |
| 03.08 | 镜像与适配 | 沿 X、Y、Z 轴镜像，或自动缩放到可打印体积。 | 本地 | [界面词条 L9991](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9991) |
| 03.09 | 对齐与分布 | 按多个方向对齐对象或零件，等间距分布。 | 本地 | [2.4.0 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.04.00.70) |
| 03.10 | 模型属性 | 查看选中项的包围尺寸、实体体积和三角面数量。 | 本地 | [界面词条 L16848](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L16848) |
| 03.11 | 几何测量 | 选择点、边、面等特征，查看距离、夹角和各轴分量。 | 本地 | [界面词条 L10975](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L10975) |

<a id="bs4"></a>

### 04　模型修复与编辑

**准备、三维工具**　在打印前处理破面、过大网格和需要分件的模型。网格编辑面向打印准备，修复效果取决于几何和平台。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 04.01 | 缺陷诊断 | 识别非流形边、开放边等网格缺陷，定位异常零件。 | 本地 | [2.7.0 首发说明](https://github.com/bambulab/BambuStudio/releases/tag/v02.07.00.55) |
| 04.02 | 修复模型 | 调用可用修复功能处理问题网格，再检查剩余错误。 | 依系统与网格 | [界面词条 L9890](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9890) |
| 04.03 | 网格简化 | 按简化程度或目标面数减面，可保留已有绘制信息。 | 本地 | [2.9.2.62 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.02.62) |
| 04.04 | 网格细分 | 增加局部可用面片密度，便于表达更细的分色边界。 | 本地 | [界面词条 L10084](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L10084) |
| 04.05 | 添加几何体 | 插入方块、球、圆柱、圆环等形状或标准测试模型。 | 本地 | [界面词条 L9812](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9812) |
| 04.06 | 拆分与组合 | 把分离网格拆成对象或零件，再合并为多零件对象。 | 本地 | [界面词条 L9948](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9948) |
| 04.07 | 负零件 | 用另一个体积扣掉局部材料，形成孔、槽或缺口。 | 本地 | [界面词条 L9866](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9866) |
| 04.08 | 布尔运算 | 对多个对象或零件求并集、交集或差集。 | 本地 | [2.3.0 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.03.00.70) |
| 04.09 | 平面切割 | 调整切面、翻转方向，选择保留部分和切面落床方式。 | 本地 | [界面词条 L10487](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L10487) |
| 04.10 | 燕尾榫与连接件 | 在切面添加榫槽、定位销等连接结构，调整深度与间隙。 | 本地 | [界面词条 L10493](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L10493) |
| 04.11 | 文字压印与浮雕 | 选字体、字距、厚度及嵌入深度，把文字环绕到表面。 | 本地 | [界面词条 L11636](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L11636) |
| 04.12 | 图案浮雕 | 将 SVG 投影到表面，调整尺寸、方向和突出或嵌入程度。 | 本地 | [界面词条 L11175](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L11175) |

<a id="bs5"></a>

### 05　朝向与多盘排版

**准备、打印盘**　确定模型如何贴床、如何分盘以及各盘的打印顺序。摆得下还要检查打印头可达范围和逐件避让。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 05.01 | 选面贴床 | 选择一个面作底面，把模型放平到打印板。 | 本地 | [编辑工具 L109](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Gizmos/GLGizmosManager.cpp#L109) |
| 05.02 | 自动朝向 | 按接触面积、打印高度等目标调整模型姿态。 | 本地 | [界面词条 L9225](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9225) |
| 05.03 | 自动摆盘 | 整理当前盘或全部盘，控制间距、旋转和多材料同盘。 | 本地 | [界面词条 L9246](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9246) |
| 05.04 | 避让区域 | 摆盘时避开校准区等禁放区域，检查模型是否越界。 | 本地 | [界面词条 L9252](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9252) |
| 05.05 | 批量铺满 | 用同一零件的副本铺满打印板，制作一批相同件。 | 本地 | [界面词条 L10162](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L10162) |
| 05.06 | 多盘管理 | 增加、删除、改名、锁定和调整盘顺序，跨盘移动模型。 | 本地 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/PartPlate.cpp) |
| 05.07 | 盘级覆盖 | 不同盘可用不同打印板类型、打印顺序，也可跟随全局。 | 本地 | [界面词条 L15743](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L15743) |
| 05.08 | 逐层与逐件 | 全盘同步逐层打印，或依次完成单件并检查打印头间距。 | 本地 | [参数设置 L3462](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3462) |
| 05.09 | 摆放与路径检查 | 提示悬空、超高、跨盘、越界或工具路径超出打印范围。 | 本地 | [界面词条 L9413](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9413) |

<a id="bs6"></a>

### 06　装配与交付说明

**准备、装配视图**　把分散打印的部件还原成成品，并制作组装说明。自动生成步骤依赖模型的装配信息，需人工校对。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 06.01 | 装配定位 | 按点或面对齐两个零件，调整间距和旋转角度。 | 本地 | [界面词条 L10663](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L10663) |
| 06.02 | 装配与爆炸视图 | 在装配位置查看整体，拉开部件检查内部关系。 | 本地 | [项目说明](https://github.com/bambulab/BambuStudio/tree/v02.09.02.65#what-are-bambu-studios-main-features) |
| 06.03 | 配色联动预览 | 在分件涂色时同步检查整件拼装效果。 | 本地 | [2.5.3 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.05.03.62) |
| 06.04 | 生成装配步骤 | 根据 STEP 装配结构组织初始步骤，调整每步包含的零件。 | 本地 | [2.8.0 首发说明](https://github.com/bambulab/BambuStudio/releases/tag/v02.08.00.50) |
| 06.05 | 步骤查看与标注 | 仅显示当前步骤或透视查看，添加文字、框选和连接标记。 | 本地 | [2.8.0 首发说明](https://github.com/bambulab/BambuStudio/releases/tag/v02.08.00.50) |
| 06.06 | 装配演示 | 调整视角、布局和爆炸过程，预览逐步装配动画。 | 本地 | [2.8.0 首发说明](https://github.com/bambulab/BambuStudio/releases/tag/v02.08.00.50) |
| 06.07 | 导出装配指南 | 将指南输出为 PDF、Markdown 或 MP4。 | 本地 | [界面词条 L14593](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L14593) |

<a id="bs7"></a>

### 07　预设与参数层级

**准备、设置**　用打印机、耗材和工艺三类预设建立可复用配置。全局、盘、对象、零件及局部可覆盖的参数集合不同。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 07.01 | 设备配置向导 | 启用需要的打印机、喷嘴和材料组合，添加自定义机型。 | 本地 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/ConfigWizard.cpp) |
| 07.02 | 机器可打印空间 | 设打印板形状、限高、排除区、打印头避让尺寸和附件。 | 本地 | [参数设置 L5672](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L5672) |
| 07.03 | 喷嘴与挤出机 | 指定喷嘴口径、可用层高、偏移、回抽及换料设置。 | 本地 | [参数设置 L6196](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L6196) |
| 07.04 | 运动能力 | 配置各轴速度、加速度和速度突变限制。 | 本地 | [参数设置 L6081](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L6081) |
| 07.05 | 固件与指令格式 | 按目标机器指定 G-code 风格、挤出坐标方式及固件回抽。 | 依机型 | [参数设置 L5782](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L5782) |
| 07.06 | 机器指令模板 | 配置开机、结束、换层、换料、暂停及延时摄影指令。 | 本地 | [参数设置 L5820](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L5820) |
| 07.07 | 预设维护 | 选择系统预设，另存用户版本，重置修改、导入或导出配置。 | 本地 | [界面词条 L13343](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13343) |
| 07.08 | 预设比较与批量管理 | 对照两份预设的差异，集中管理用户保存的配置。 | 本地 | [界面词条 L15526](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L15526) |
| 07.09 | 预设兼容与迁移 | 切换机型或工艺时检查兼容性，可保留或放弃参数改动。 | 本地 | [界面词条 L17127](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17127) |
| 07.10 | 参数查找与解释 | 切换基础和高级选项，搜索设置，查看说明及部分图示。 | 本地 | [2.9.1 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.01.70) |
| 07.11 | 全局与对象覆盖 | 给整个工程设默认值，再为选中对象、零件单独调整。 | 本地 | [项目说明](https://github.com/bambulab/BambuStudio/tree/v02.09.02.65#what-are-bambu-studios-main-features) |
| 07.12 | 空间与高度修改器 | 用体积、层高范围或按层周期指定局部工艺。 | 本地 | [参数设置 L4502](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L4502) |
| 07.13 | 参数表格 | 在表格中查看、调整多个对象的参数差异。 | 本地 | [界面词条 L9933](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9933) |
| 07.14 | 用户配置同步 | 登录后同步个人打印机、耗材和工艺预设。 | 云端 | [界面词条 L17139](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17139) |

<a id="bs8"></a>

### 08　材料预设与料卷

**准备、耗材管理**　分别管理材料怎么打印、项目需要什么和实际还有几卷。耗材预设、项目耗材、实体料卷和设备槽位各自独立。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 08.01 | 耗材规格 | 设置材质、品牌、颜色、直径、密度、价格和收缩系数。 | 本地 | [参数设置 L4883](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L4883) |
| 08.02 | 材料适用性 | 标记可溶、支撑用途及喷嘴硬度要求，判断兼容性。 | 本地 | [参数设置 L4890](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L4890) |
| 08.03 | 打印温度 | 设置喷嘴、首层、后续层及不同打印板的温度。 | 本地 | [参数设置 L4962](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L4962) |
| 08.04 | 流量与吞吐上限 | 配置流量比例和最大体积速度，约束实际挤出速度。 | 本地 | [参数设置 L5041](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L5041) |
| 08.05 | 材料专属覆盖 | 让特定材料改用独立回抽、接缝和启停指令。 | 本地 | [参数设置 L4701](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L4701) |
| 08.06 | 项目耗材列表 | 增加、替换或删除项目中的耗材，维护颜色与模型的对应。 | 本地 | [准备页 L7212](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Plater.cpp#L7212) |
| 08.07 | 料卷台账 | 手动录入料卷，维护自建品牌、备注、总重和余重。 | 云端 | [2.9.1 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.01.70) |
| 08.08 | 料卷查询 | 检索、分组、筛选和编辑已登记料卷。 | 云端 | [2.6.1 首发说明](https://github.com/bambulab/BambuStudio/releases/tag/v02.06.01.55) |
| 08.09 | 自动匹配料卷 | 匹配 AMS 识别到的耗材，遇到同类多卷时选择对应项。 | 设备与云 | [界面词条 L4642](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L4642) |
| 08.10 | 跨端同步 | 在 Studio 与 Handy 之间同步料卷信息及余量。 | 云端 | [2.6.1 首发说明](https://github.com/bambulab/BambuStudio/releases/tag/v02.06.01.55) |

<a id="bs9"></a>

### 09　表面与尺寸精度

**准备、质量**　把模型转成每层的轮廓，控制精细度和表面痕迹。表面预览可以检查走线，外观和尺寸仍需实打。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 09.01 | 固定层高与线宽 | 分别设置首层、常规层以及墙、填充、支撑的线宽。 | 本地 | [参数设置 L3106](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3106) |
| 09.02 | 可变层高 | 自动生成或手绘高度曲线，在细节处减小层高并平滑过渡。 | 本地 | [界面词条 L9120](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9120) |
| 09.03 | 轮廓精度 | 控制切片分辨率、细小缝隙闭合及圆弧拟合。 | 本地 | [参数设置 L3140](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3140) |
| 09.04 | 尺寸补偿 | 分别补偿孔、外轮廓、首层象脚和 Z 向高度。 | 本地 | [参数设置 L3144](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3144) |
| 09.05 | 墙生成算法 | 选择经典或 Arachne 变线宽算法，调整细节保留方式。 | 本地 | [参数设置 L3162](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3162) |
| 09.06 | 接缝策略 | 选择起点分布、接缝间隙、悬垂避让和斜拼接缝。 | 本地 | [参数设置 L3122](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3122) |
| 09.07 | 手绘接缝 | 在表面指定优先或避开的接缝区域，隐藏外观面的竖线。 | 本地 | [编辑工具 L117](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Gizmos/GLGizmosManager.cpp#L117) |
| 09.08 | 顶面熨烫 | 用额外走线改善平整度，调图案、速度、间距和挤出量。 | 本地 | [参数设置 L3153](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3153) |
| 09.09 | 绒毛表面 | 生成颗粒纹理，可手绘限定区域，调厚度、点距和噪声。 | 本地 | [界面词条 L10829](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L10829) |
| 09.10 | 特殊切片模式 | 选择轮廓处理方式，或用螺旋花瓶模式连续打印单壁。 | 本地 | [参数设置 L3460](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3460) |

<a id="bs10"></a>

### 10　强度与内部结构

**准备、强度**　安排壳体、内壁和填充，平衡用料、强度和表面质量。结构参数能改变路径，承载能力仍需另做验证。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 10.01 | 墙层数与顺序 | 决定墙的圈数、打印先后和是否交替增加额外墙。 | 本地 | [参数设置 L3192](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3192) |
| 10.02 | 薄壁与窄缝 | 识别薄壁，控制窄区实心填充和微小缝隙的处理。 | 本地 | [参数设置 L3197](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3197) |
| 10.03 | 顶底壳厚度 | 分别设定封顶与封底层数、最小厚度和垂直壳体厚度。 | 本地 | [参数设置 L3199](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3199) |
| 10.04 | 表面图案 | 独立选择顶面、底面、次顶面及内部实心区的填充图案。 | 本地 | [2.9.1 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.01.70) |
| 10.05 | 稀疏填充 | 设置密度和图案，如网格、蜂窝、螺旋体等。 | 本地 | [参数设置 L3215](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3215) |
| 10.06 | 填充方向与间隔 | 设线条角度、旋转、倍数和合并层数，改变内部支撑密度。 | 本地 | [参数设置 L3235](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3235) |
| 10.07 | 墙与填充结合 | 调整重叠宽度、锚固长度和内嵌墙，让内部与壳体连接。 | 本地 | [参数设置 L3245](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3245) |
| 10.08 | 桥接与沉孔 | 针对跨空走线设置方向、流量和厚桥接，处理沉孔顶面。 | 本地 | [参数设置 L3171](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3171) |

<a id="bs11"></a>

### 11　速度与冷却

**准备、速度、耗材**　为不同路径安排速度、加减速、空驶和散热。实际速度受体积流量、机器运动限制和固件约束。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 11.01 | 分区速度 | 分别设置首层、墙、小轮廓、顶面、填充和支撑速度。 | 本地 | [参数设置 L3262](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3262) |
| 11.02 | 悬垂与桥接降速 | 按悬垂程度分段降速，独立设置桥接和间隙速度。 | 本地 | [参数设置 L3277](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3277) |
| 11.03 | 高模型降速 | 随打印高度逐步降低速度和加速度，减轻高件晃动。 | 本地 | [参数设置 L3280](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3280) |
| 11.04 | 加减速控制 | 分路径设置加速度、短程空驶和 XY 速度突变约束。 | 本地 | [参数设置 L3298](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3298) |
| 11.05 | 避开外壁 | 减少空驶路径穿过模型表面的次数，限制绕行距离。 | 本地 | [参数设置 L3186](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3186) |
| 11.06 | 回抽与抬升 | 控制空驶前后回抽、补偿、擦拭和 Z 轴抬升。 | 本地 | [参数设置 L6252](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L6252) |
| 11.07 | 小层冷却 | 根据单层所需时间调风扇和打印速度，给小截面散热时间。 | 本地 | [参数设置 L5089](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L5089) |
| 11.08 | 分风扇控制 | 为部件、辅助及排风扇设不同策略，首层后逐层提速。 | 依机型 | [2.5.3 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.05.03.62) |

<a id="bs12"></a>

### 12　支撑与附着

**准备、支撑、其他**　处理悬空、支撑拆除和首层翘边。可溶或异材接触面需要可用换料方式及兼容材料。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 12.01 | 支撑类型 | 选择普通、树状或混合支撑及自动、手动模式。 | 本地 | [项目说明](https://github.com/bambulab/BambuStudio/tree/v02.09.02.65#what-are-bambu-studios-main-features) |
| 12.02 | 自动生成范围 | 按悬垂阈值、仅从底板生成、关键区域等规则生成。 | 本地 | [参数设置 L3326](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3326) |
| 12.03 | 表面绘制 | 高亮悬空面，画出强制支撑、禁止支撑区域或擦除标记。 | 本地 | [界面词条 L10753](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L10753) |
| 12.04 | 体积控制 | 放置支撑生成体或屏蔽体，限定局部支撑。 | 本地 | [界面词条 L9872](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9872) |
| 12.05 | 树枝几何 | 调树枝角度、直径、间距和末端粗细。 | 本地 | [参数设置 L3404](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3404) |
| 12.06 | 支撑与模型间隙 | 分别控制上下 Z 间隙、水平距离及两者的优先级。 | 本地 | [参数设置 L3357](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3357) |
| 12.07 | 支撑主体与接触层 | 分别定图案、间距、界面层数、独立层高及接触面熨烫。 | 本地 | [参数设置 L3347](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3347) |
| 12.08 | 异材支撑 | 为支撑主体、上下接触面单独分配耗材。 | 依机型 | [参数设置 L3340](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3340) |
| 12.09 | 裙边与防翘边 | 设置裙边圈数，自动或手动生成内外 Brim 并调间距。 | 本地 | [参数设置 L3412](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3412) |
| 12.10 | 局部防翘片 | 在容易翘曲的角落放置圆形附着片，调大小和位置。 | 本地 | [编辑工具 L118](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Gizmos/GLGizmosManager.cpp#L118) |
| 12.11 | 筏层 | 在零件下方生成额外底座，控制层数、接触距离和展开。 | 本地 | [参数设置 L3336](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3336) |

<a id="bs13"></a>

### 13　配色与多材料

**准备、涂色**　把视觉颜色转换成可执行的材料分配。屏幕颜色是近似结果，混色受材料、层高和表面方向影响。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 13.01 | 对象与零件分色 | 给整件或独立部件指定耗材，批量改变同类零件颜色。 | 本地 | [界面词条 L9914](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9914) |
| 13.02 | 自由绘色 | 在模型表面用不同形状和尺寸的画刷上色、擦除。 | 本地 | [界面词条 L11093](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L11093) |
| 13.03 | 智能与批量填色 | 按相邻面、边缘和已有颜色扩展选择，修补细小色块。 | 本地 | [界面词条 L11111](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L11111) |
| 13.04 | 按高度上色 | 按指定高度区间刷色，在模型上形成横向色带。 | 本地 | [界面词条 L11123](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L11123) |
| 13.05 | 纹理转涂色 | 压缩纹理颜色数量，映射项目耗材，调整色块及边缘。 | 本地 | [2.9.1 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.01.70) |
| 13.06 | 颜色渗透 | 控制顶底面涂色深入的层数，以及能否跨越相邻零件。 | 本地 | [2.9.2.62 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.02.62) |
| 13.07 | 按走线分配材料 | 给墙、稀疏填充、实心填充分别指定材料。 | 依机型 | [2.9.1 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.01.70) |
| 13.08 | 材料交界咬合 | 在不同材料的连接处生成交错结构，调整宽度和深度。 | 本地 | [参数设置 L3480](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3480) |
| 13.09 | 手动混色与配色 | 按比例组合相容的同类材料，也可选目标色计算近似配方。 | 依材料组合 | [2.9.1 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.01.70) |
| 13.10 | 分层渐变 | 设定颜色随高度的变化曲线，可让各零件分别渐变。 | 依混色子层 | [2.7.1 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.07.01.57) |
| 13.11 | 混色子层 | 按适配预设用更细的分层组合形成视觉混色。 | 依机型与预设 | [2.9.1 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.01.70) |

<a id="bs14"></a>

### 14　喷嘴分配与换料

**准备、预览、发送**　把项目耗材分给打印头和供料通道，控制换色损耗。多色、多个料槽、多个喷嘴与混合口径是四项不同能力。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 14.01 | 手动与智能分配 | 指定材料由哪个喷嘴打印，或让软件推荐分组。 | 依机型 | [界面词条 L8674](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L8674) |
| 14.02 | 多喷嘴协作 | 规划不同打印头、热端与送料通道的组合和切换。 | 依机型 | [2.9.2.62 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.02.62) |
| 14.03 | 混合口径与层高 | 同一模型细节和主体用不同口径、不同层高，如 H3C、H2D。 | 依机型 | [2.9.2.62 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.02.62) |
| 14.04 | 耗材变轨器 | 在兼容配置下，让同一耗材供给左右不同喷嘴。 | 依配件 | [2.5.3 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.05.03.62) |
| 14.05 | 换色顺序 | 指定首层和后续层用料次序。混色时自定义顺序可能无效。 | 依切片模式 | [界面词条 L15737](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L15737) |
| 14.06 | 外挂料手动多色 | 在支持的任务中提示手动换卷，依次使用多种颜色。 | 依机型 | [界面词条 L18168](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L18168) |
| 14.07 | 冲刷量矩阵 | 按前后两种颜色调整过渡清料量，应用统一倍率。 | 本地 | [界面词条 L20348](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L20348) |
| 14.08 | 冲刷模式 | 选择适用的清料策略，权衡过渡料用量和颜色纯净度。 | 依机型 | [界面词条 L17897](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17897) |
| 14.09 | 擦料塔 | 设塔位置、宽度、加强结构和速度，稳定换料后的挤出。 | 本地 | [参数设置 L3421](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3421) |
| 14.10 | 缩短擦料塔 | 只在需要换色的高度附近生成料塔，受布局限制。 | 实验选项 | [2.8.2 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.08.02.60) |
| 14.11 | 复用过渡料 | 把可利用的过渡材料挤入填充、支撑或指定对象。 | 本地 | [参数设置 L3455](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3455) |
| 14.12 | 比较分组方案 | 比较换料次数和耗材克数，采纳分组后重新切片。 | 依机型 | [界面词条 L9013](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L9013) |

<a id="bs15"></a>

### 15　切片与文件输出

**准备、预览、文件菜单**　把可编辑工程转成目标打印机可以执行的任务。工程、通用几何文件及已切片任务有不同的复用范围。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 15.01 | 单盘和全部盘 | 只切当前盘，或依次处理工程中所有打印盘。 | 本地 | [界面词条 L13203](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13203) |
| 15.02 | 切片前检查 | 发现参数互斥、层高不合规、材料或摆放冲突并提示修改。 | 本地 | [界面词条 L19087](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L19087) |
| 15.03 | 后台切片 | 显示计算进度、允许取消，改动导致结果失效时提示重切。 | 本地 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/BackgroundSlicingProcess.cpp) |
| 15.04 | 生成路径和指令 | 按层计算轮廓、填充、支撑、空驶、挤出和温控指令。 | 本地 | [项目说明](https://github.com/bambulab/BambuStudio/tree/v02.09.02.65#what-are-bambu-studios-main-features) |
| 15.05 | 圆弧路径 | 对适用轨迹拟合 G2/G3 圆弧，需目标固件能解释。 | 依机型 | [项目说明](https://github.com/bambulab/BambuStudio/tree/v02.09.02.65#what-are-bambu-studios-main-features) |
| 15.06 | 输出规则与后处理 | 配置文件名、行号、对象标记和切片后处理脚本。 | 本地 | [参数设置 L3490](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3490) |
| 15.07 | 导出 G-code | 保存当前盘的机器指令，供兼容设备或查看器读取。 | 本地 | [界面词条 L13371](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13371) |
| 15.08 | 导出切片包 | 导出单盘或多盘 .gcode.3mf，保留已生成的任务。 | 本地 | [准备页 L27959](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Plater.cpp#L27959) |
| 15.09 | 离线交付 | 将切片文件写入可移动介质，交给兼容设备打印。 | 依机型 | [项目说明](https://github.com/bambulab/BambuStudio/tree/v02.09.02.65#what-are-bambu-studios-main-features) |
| 15.10 | 命令行自动化 | 用命令行加载配置、定向、排盘、选择盘切片和导出。 | 本地 | [命令行指南](https://github.com/bambulab/BambuStudio/wiki/Command-Line-Usage) |

<a id="bs16"></a>

### 16　路径预览与估算

**预览、G-code 查看器**　逐层检查真实走线，判断时间、成本与换料是否可接受。时间和成本来自切片估计，实际结果受设备状态影响。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 16.01 | 独立查看器 | 直接打开已有 G-code，查看路径，无需先导入原模型。 | 本地 | [界面词条 L13546](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13546) |
| 16.02 | 逐层逐步查看 | 滑动定位高度区间、单层或层内某一步，跳到指定层。 | 本地 | [界面词条 L13120](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13120) |
| 16.03 | 按类型筛查 | 区分内外墙、填充、桥接、支撑及不同对象的路径。 | 本地 | [界面词条 L8818](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L8818) |
| 16.04 | 打印参数着色 | 用颜色检查速度、温度、流量、层高、线宽、风扇和层时间。 | 本地 | [界面词条 L8920](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L8920) |
| 16.05 | 非挤出动作 | 显示空驶、接缝、回抽、恢复挤出、擦拭和换料位置。 | 本地 | [界面词条 L8947](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L8947) |
| 16.06 | 喷嘴与耗材追踪 | 查看每段路径对应的喷嘴、耗材和各材料预计时间。 | 本地 | [2.9.2.62 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.02.62) |
| 16.07 | 插入层事件 | 在指定层添加暂停、换料、自定义指令或模板，支持修改。 | 依固件与模式 | [界面词条 L12531](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L12531) |
| 16.08 | 预计时间 | 拆分准备、打印和延时摄影时间，比较可用速度模式。 | 本地 | [界面词条 L8998](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L8998) |
| 16.09 | 材料和成本 | 按耗材统计用量，区分模型、冲刷与擦料塔，估算材料费。 | 本地 | [界面词条 L8875](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L8875) |
| 16.10 | 多盘汇总 | 比较各盘耗时、耗材和总成本，决定先打印哪一盘。 | 本地 | [界面词条 L8860](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L8860) |
| 16.11 | 轨迹输出 | 将工具路径导出为 OBJ，用于外部展示或排查。 | 本地 | [界面词条 L13377](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13377) |
| 16.12 | 热仿真与优化 | 借助 Helio 分析热状态、查看历史结果并应用优化策略。 | 外部服务 | [界面词条 L12438](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L12438) |

<a id="bs17"></a>

### 17　设备接入与发送

**打印、发送**　确认目标机器、装料和启动选项，把切片转成设备任务。能导出文件不代表具有目标设备的远程控制权限。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 17.01 | 账号与绑定 | 登录账号，添加打印机，支持的设备可用 PIN 绑定。 | 设备与云 | [界面词条 L5212](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L5212) |
| 17.02 | 局域网接入 | 发现同网设备，使用设备地址和访问码在局域网连接。 | 依机型 | [界面词条 L17959](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17959) |
| 17.03 | 云端发送 | 向已绑定设备远程下发任务，在适用时回退到局域网。 | 设备与云 | [2.9.2.62 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.02.62) |
| 17.04 | 第三方打印主机 | 为适配的打印机配置打印主机、测试连接和上传文件。 | 外部服务 | [界面词条 L15665](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L15665) |
| 17.05 | 设备配置同步 | 读取已装喷嘴、直径、流量类型和配件，更新准备页。 | 依机型 | [界面词条 L20144](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L20144) |
| 17.06 | 耗材槽位映射 | 把项目耗材匹配到实际 AMS 槽或外挂料盘，可人工调整。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/AmsMappingPopup.cpp) |
| 17.07 | 按实装耗材重估 | 根据最终料槽映射更新打印时间，必要时返回调整分组。 | 依机型 | [界面词条 L18162](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L18162) |
| 17.08 | 发送前检查 | 检查目标机型、喷嘴、打印板、用料、存储和设备忙闲。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/PrePrintChecker.cpp) |
| 17.09 | 打印前选项 | 选择调平、动态流量校准、延时摄影等启动动作。 | 依机型 | [界面词条 L18270](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L18270) |
| 17.10 | 立即打印与仅发送 | 直接启动打印，或只把切片文件送入兼容设备存储。 | 依机型 | [界面词条 L18612](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L18612) |
| 17.11 | 发送进度与失败处理 | 显示打包、上传和发送结果，支持取消或失败后重试。 | 依机型 | [界面词条 L12752](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L12752) |

<a id="bs18"></a>

### 18　打印监控与控制

**设备、状态**　查看机器实际上在做什么，在失败扩大前干预。设备上的动作须由固件执行，检测能力还取决于传感器。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 18.01 | 任务进度 | 查看阶段、进度、当前层、预计完成时间和错误状态。 | 依机型 | [界面词条 L18636](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L18636) |
| 18.02 | 暂停点提醒 | 在进度条查看即将到来的暂停点与预计等待时间。 | 依机型 | [2.8.2 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.08.02.60) |
| 18.03 | 实时视频 | 打开实时画面、切换支持的摄像头或全屏查看。 | 依机型 | [2.7.1 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.07.01.57) |
| 18.04 | 暂停、继续与停止 | 对正在打印的任务暂停、恢复或终止。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/StatusPanel.cpp) |
| 18.05 | 跳过失败件 | 从当前任务中选出异常对象，跳过其后续路径和无用换色。 | 依机型 | [2.3.0 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.03.00.70) |
| 18.06 | 速度档位 | 查看或切换静音、标准、运动等设备速度模式。 | 依机型 | [界面词条 L8370](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L8370) |
| 18.07 | 温度与风扇 | 查看和调节喷嘴、热床、腔温及可用风扇。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/StatusPanel.cpp) |
| 18.08 | 运动与照明 | 控制回原点、移动各轴、挤出退回和机内灯光。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/StatusPanel.cpp) |
| 18.09 | 首层与打印板检测 | 配置首层扫描、打印板类型、偏移和异物检测。 | 依机型 | [界面词条 L17639](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17639) |
| 18.10 | 打印异常监控 | 设置乱丝、裹头、废料堆积、空打、移位等检测及提醒。 | 依机型 | [界面词条 L17658](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17658) |
| 18.11 | 打印状态快照 | 按设置上传打印中异常或结束照片，供远程查看。 | 设备与云 | [界面词条 L17754](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17754) |
| 18.12 | 机内环境与反馈 | 设置打印结束后的空气净化、内部循环和提示音。 | 依机型 | [界面词条 L17712](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17712) |

<a id="bs19"></a>

### 19　供料与烘干

**设备、AMS**　管理实际装料、自动续料和耗材干燥。AMS 是自动供料系统，烘干、读标签及余量能力因型号而异。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 19.01 | 槽位与外挂料盘 | 查看槽位、当前在用料卷、材质、色值及备注。 | 依机型 | [2.9.2.62 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.09.02.62) |
| 19.02 | 标签读取与刷新 | 读取受支持料卷的 RFID，刷新颜色、类型和余量估计。 | 依配件 | [界面词条 L4674](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L4674) |
| 19.03 | 手工修正耗材 | 为未识别料卷填写材料、颜色和校准系数。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/AMSMaterialsSetting.cpp) |
| 19.04 | 进料与退料 | 选择槽位送入或退出耗材，查看进度和异常。 | 依机型 | [界面词条 L8312](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L8312) |
| 19.05 | 自动续料与优先级 | 将满足条件的料卷加入备用组，调整自动接续顺序。 | 依配件 | [界面词条 L8358](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L8358) |
| 19.06 | 料量不足提示 | 按选定料卷或续料组估算是否足以完成任务。 | 依配件 | [界面词条 L18457](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L18457) |
| 19.07 | 远程烘干 | 在带烘干能力的 AMS 设置温度和时长，开始或停止。 | 依配件 | [界面词条 L4339](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L4339) |
| 19.08 | 干燥状态 | 查看湿度、温度、剩余时间，部分设备支持转动料卷。 | 依配件 | [界面词条 L4381](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L4381) |
| 19.09 | 多套供料系统 | 识别不同 AMS 类型，管理已连接单元的排列顺序。 | 依配件 | [界面词条 L4717](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L4717) |

<a id="bs20"></a>

### 20　校准与设备维护

**校准、设备、助手**　让耗材参数与机器状态相匹配，保留校准结果。自动读取需要硬件支持，测试菜单随预设和模式变化。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 20.01 | 动态流量校准 | 按材料与喷嘴校准压力响应，保存和选择对应的 K 值。 | 依机型 | [界面词条 L5320](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L5320) |
| 20.02 | 流量比例校准 | 打印测试样件，自动或人工选取合适挤出比例并写回预设。 | 依机型 | [界面词条 L5550](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L5550) |
| 20.03 | 最大体积速度校准 | 测试可用流量上限，将结果保存到适用材料预设。 | 依机型 | [界面词条 L5556](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L5556) |
| 20.04 | 扩展测试模型 | 生成温度、回抽、压力提前、最大流量和振纹测试样件。 | 依预设与模式 | [主窗口 L3886](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/MainFrame.cpp#L3886) |
| 20.05 | 校准记录 | 查看、编辑既有动态流量结果，按耗材和喷嘴复用。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/CaliHistoryDialog.cpp) |
| 20.06 | 调平与运动补偿 | 启动自动调平、振动补偿和电机降噪等设备校准。 | 依机型 | [界面词条 L5408](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L5408) |
| 20.07 | 喷嘴及传感器校准 | 在适用设备运行喷嘴偏移、激光雷达等专用校准。 | 依机型 | [界面词条 L5417](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L5417) |
| 20.08 | 故障助手 | 查看 HMS 设备健康提示、错误信息和处理指引。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/HMSPanel.cpp) |
| 20.09 | 固件管理 | 查看设备固件版本和更新提示，在支持的设备上发起升级。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/UpgradePanel.cpp) |

<a id="bs21"></a>

### 21　队列、多机与归档

**设备、多设备**　跟踪排队与发送结果，回看存储文件和打印过程。单机打印队列、多机分发和独立农场软件分开核算。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 21.01 | 单机任务队列 | 把已切片的当前盘加入设备队列。耗材变轨器配置受限。 | 依机型 | [界面词条 L18267](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L18267) |
| 21.02 | 多设备总览 | 启用多设备管理，选择已连接打印机，集中看各机状态。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/MultiMachineManagerPage.cpp) |
| 21.03 | 批量分发 | 选择多台兼容机器发送任务，分别跟踪每台设备的结果。 | 依机型 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/SendMultiMachinePage.cpp) |
| 21.04 | 发送任务管理 | 区分正在发送和已发送的任务，查看失败、取消或完成。 | 依机型 | [界面词条 L14247](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L14247) |
| 21.05 | 转交农场客户端 | 将当前盘或全部盘交给独立的 Bambu Farm Manager 客户端。 | 外部服务 | [界面词条 L13221](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13221) |
| 21.06 | 设备文件浏览 | 切换查看内置或外部存储中的模型、录像和延时视频。 | 依机型 | [界面词条 L13643](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13643) |
| 21.07 | 下载与清理 | 按时间筛选、批量选择、下载或删除设备端文件。 | 依机型 | [界面词条 L13655](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13655) |
| 21.08 | 录像与延时摄影 | 选择录制和延时摄影模式、存储位置，打印后回看素材。 | 依机型 | [界面词条 L18180](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L18180) |

<a id="bs22"></a>

### 22　客户端与帮助

**偏好设置、帮助**　管理软件环境、学习工具、更新和故障排查。部分功能受操作系统、地区、插件版本和账号状态影响。

| 编号 | 功能 | 具体操作与结果 | 主要条件 | 官方依据 |
| --- | --- | --- | --- | --- |
| 22.01 | 桌面系统适配 | 提供 Windows、macOS、Linux 版本并关联常用模型文件。 | 依操作系统 | [项目说明](https://github.com/bambulab/BambuStudio/tree/v02.09.02.65#what-are-bambu-studios-main-features) |
| 22.02 | 界面与语言 | 切换语言、深色模式、工具栏样式及视图布局。 | 本地 | [界面词条 L17039](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17039) |
| 22.03 | 输入与快捷键 | 查看快捷键，调整滚轮、旋转灵敏度及三维鼠标选项。 | 本地 | [界面词条 L17165](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17165) |
| 22.04 | 入门与教程 | 使用首次指南、教程、每日提示及参数说明学习操作。 | 部分需联网 | [2.3.0 更新](https://github.com/bambulab/BambuStudio/releases/tag/v02.03.00.70) |
| 22.05 | 客户端更新 | 检查版本和更新说明，按偏好接收测试版提醒。 | 云端 | [界面词条 L17941](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L17941) |
| 22.06 | 预设与插件更新 | 分别检查系统预设和网络插件更新，按需安装。 | 云端 | [界面词条 L13257](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L13257) |
| 22.07 | 数据与隐私设置 | 查看隐私条款，管理账号和用户体验计划选项。 | 依账号与地区 | [功能源码](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Preferences.cpp) |
| 22.08 | 诊断与反馈 | 运行网络测试、查看日志和系统信息，或报告问题。 | 部分需联网 | [界面词条 L14304](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po#L14304) |

## 范围与核对方法

- 以 [官方发布页](https://github.com/bambulab/BambuStudio/releases) 和 [2.9.2.65 固定版本](https://github.com/bambulab/BambuStudio/tree/v02.09.02.65) 为基准，交叉核对主界面、编辑工具、配置页、中文词条和发行记录。部分新功能的详细说明最先出现在测试版记录，功能清单用这些说明帮助定位。没有逐机、逐地区或逐固件实测。
- 同一任务在菜单、右键和快捷键中重复出现时合并为一项。功能数是本次产品拆分结果，不代表官方总数。这里聚焦桌面熔融挤出打印，未把树脂切片、通用参数化 CAD、激光加工或切割软件纳入范围。
- Excel 的参数索引将 [Tab.cpp 的设置页](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/slic3r/GUI/Tab.cpp#L3100) 与 [PrintConfig.cpp 的定义](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/src/libslic3r/PrintConfig.cpp#L1792) 对应，按配置键去重，使用[中文资源](https://github.com/bambulab/BambuStudio/blob/v02.09.02.65/bbl/i18n/zh_CN/BambuStudio_zh_CN.po)整理名称。收录可定位的工艺 288 项、耗材 123 项、打印机 78 项。动态生成的选项、内部字段、界面偏好和完整下拉枚举未逐一收录。489 个字段不等于所有用户能同时看到的开关数。

