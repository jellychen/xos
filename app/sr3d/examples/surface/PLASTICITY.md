# Plasticity 26.1.3 与 Sr3D 曲面模式的操作对照

记录来自 macOS 上的独立测试窗口、前次[实测记录](VERIFICATION.md)及下列手册。搜索列表是一次菜单盘点，不能代表所有功能或所有上下文都已验证。早期测试中有过点击画布后命令意外退出的情况。此前在独立窗口复测了连续绘制、闭合、选区和挤出。最近一次重试时，在两个新窗口中都遇到了直线命令在首点后退出的情况。分区及内孔仅完成 Sr3D 端验证。以下将本机观察、手册说明和 Sr3D 的设计选择分开。

## 功能覆盖结论

**仍未全面对齐。** 201 个搜索入口中，35 个有直接对应操作，82 个只覆盖部分场景，69 个尚未在曲面编辑中接入，15 个待复核。统计包含重复入口、文件命令和视图命令，不能换算成建模完成率。

| 工作流 | 目前能完成 | 重要缺口 |
| --- | --- | --- |
| 导入与编辑 | STEP 实体和部分装配、IGES 128、未裁剪的 OBJ 自由曲面，另支持内核可读的 STEP、IGES 和 DXF 独立曲线。普通多边形走网格流程 | 复杂裁剪片、专有格式、原装配层级、DXF 块引用及跨单位换算待核对 |
| 绘制 | 直线、过点与控制点曲线、圆与圆弧、空间捕捉、区域、桥接、修剪、控制点调整、平面曲线偏移 | 多对象相切、复杂偏移修剪与约束 |
| 成形 | 多区域挤出、实体布尔、圆角、推拉、基础扫掠与直纹面 | 开放曲面布尔、引导线放样、边界补面、连续性匹配、投影、压印 |
| 视图和组织 | 无限网格、过滤与选区转换、按件可见性、卷尺、预览材质 | 关联实例、分组、持久标注、定量连续性检查 |

### 重点建模命令抽查

以下按工作流选取 30 项，编号对应下方原表。每行按命令计数，不按使用频率加权。已接入只表示存在对应命令，不能作为拖柄、快捷键、浮窗和几何结果一致的证明。

| 工作流 | 已接入 | 部分 | 未接入 | 待复核 | 对照编号 |
| --- | ---: | ---: | ---: | ---: | --- |
| 绘制和修剪 | 2 | 8 | 0 | 0 | 8, 14, 18, 23, 26, 68, 78, 115, 120, 130 |
| 实体建模 | 0 | 10 | 0 | 0 | 3, 25, 27, 34, 47, 48, 60, 87, 97, 123 |
| 曲面建模与检查 | 0 | 4 | 6 | 0 | 6, 13, 67, 70, 71, 72, 73, 80, 85, 118 |

验收一项命令时，应复现实例的选择条件、交互提示、数值输入、预览、确认与取消、撤销和重做。改变几何的命令还要保存重开，并核对几何量。只有图标、同名命令或通过单个算例，均不能证明已全面对齐。

## 逐工具对照标准

使用同一尺寸、单位、视角和选择顺序，分别截取 Plasticity 与 Sr3D 的初始状态、悬停、拖动中、边界、回拉、松手和提交结果。每项保留键鼠步骤，核对数值、拓扑、体积及撤销重做。测试正常速度、快速甩动、短拖、Shift 精调、切换参数、越界立即松手和等待预览时取消。比较箭头、杆身、球头、指针、引导线、配色、浮窗位置和输入反馈。界面沿用 Sr3D 风格和无限网格。缺任一端的证据就保留待核标记。

| 本轮操作 | Plasticity 桌面观察 | Sr3D 结果与差异 |
| --- | --- | --- |
| 2 选顶边，C 5，A 30，D 4 | C 切到倒角，两侧联动显示 −5 cm。A 输入 30° 后显示 −5 和 −2.887 cm。D 返回 4 cm 倒圆。倒角有白环、黄色引导线和尺寸标签 | 已接入 C、A、D，支持联动、双距离与角度。测试按 mm 验证几何，显式倒角在界面上显示负距离，内核和历史使用正长度。相邻平面夹角相同时可在角度与双距离之间换算。引导线和动态反馈仍需对照 |
| 3 选顶面，E，D 5 | 先出现 Push Face，E 进入独立 Extrude，显示 5 和 0 cm，还提供两侧角度、厚度和目标体 | 平面推拉与面挤出分开，支持双向、对称及目标布尔。单面默认向外合并、向内切除。已支持 F 两点定向和 V 移动枢轴，支持沿法向的连续拔模，支持有符号壁厚，第二角度和第二厚度待核对 |
| 拖过极限，再反向或松手 | 100 cm 方块顶边向左上拖动，松开后两框仍显示 185.918 cm，未确认提交结果 | 按用户要求将拖动限制在可用边界。内核回归见[拖拽验收](VERIFICATION.md#拖拽边界与几何归因)，Sr3D 已实测倒圆越界、松手和回拉 |

### Fillet Shell 的选择范围

[Plasticity 手册](https://plasticity-document-revisions.vercel.app/solid/fillet-shell)描述的是选边倒圆和倒角。在 26.1.3 的默认立方体上，空选及仅选一个实体时，搜索 Fillet Shell 后均出现读取 views 的错误提示。选一条 100 cm 边后再搜索，出现 FILLET 面板和 Select edges，D 5 后显示 1 edge。两框同为 5 cm，第二框在点击链接按钮后可编辑。以上均未提交。

Sr3D 仅对可倒圆的边选区列出此命令，不自动扩展到全壳。等距圆角与倒角的第二距离跟随第一距离，定角倒角的第二距离按相邻平面换算，夹角不一致时省略该值。双距离倒角可通过两框右侧的链接按钮或下方模式按钮切换。圆角两框右侧的链接按钮可切换等半径与两个独立的横截面距离，当前适用于具有垂直端面和相邻平面的独立直边。变半径工具调整的是沿边半径。极端比例的修复与复测见 [SOLID-003](SOLID-003.md)。

### 双向挤出与链接状态

Plasticity 桌面复测中，确认 PUSH FACE 后按 E、D、5，浮窗显示两列距离 5 和 0 cm，画面有黄色引导线、球头、青色控制点与半透明预览。另一次第一距离 2 cm 时，在第二输入框键入 3，再点距离链接按钮，第二框灰显并保留 3 cm。按 S 解除链接后，第二框恢复可编辑且仍是 3 cm。最后取消，未提交参照模型。

Sr3D 沿用毫米、现有参数卡和无限网格。两端使用分开的黄色球头和白色定位环，拖动其中一端更新对应距离，S 对称时任一端均调整两侧。解除链接还原之前的独立距离。[实操与数据检查](VERIFICATION.md#双向挤出拖柄)。Plasticity 本次未能靠拖动下方黄色点改变第二距离，Tab 后输入 2 改变了第一距离。暂不将球头命中方式、Tab 顺序、预览着色和新版并排输入布局视作完全相同。

### 重建曲线

[Plasticity 重建曲线手册](https://plasticity-document-revisions.vercel.app/sketch/rebuild-curve)列出三种模式，可从搜索或建议菜单打开，右键确认。Sr3D 另提供右栏入口。[三种浮窗对照](rebuild-panels.png)为 Sr3D 实际组件离屏绘制。当前使用 Solid 的误差约束重拟合和带状方程求解器。指定参数的权重用于调节二阶差分惩罚，算法与 Plasticity 的逐点结果尚未实机对照。

## 绘制对照

| 操作 | Plasticity 依据 | Sr3D 本轮实现与差异 |
| --- | --- | --- |
| 启动直线 | 左栏第一项和 Shift+A 都显示两个输入框，提示 K 和 ⌘Z | 两个入口进入同一折线工具。首点后出现长度和角度。仍保留可拖动的参数卡。 |
| 连续画线 | [Line 手册](https://plasticity-document-revisions.vercel.app/tool/line) 描述连续点击和右键完成 | 蓝色已落线段，绿色续画段，右键确认已落点。点数不足时右键退出。Enter 也能完成。 |
| 输入尺寸 | [绘制基础](https://plasticity-document-revisions.vercel.app/tool/sketching-essentials) 说明 Tab 调出尺寸和角度 | 输入数字或按 Tab 开始，Tab 在两项间切换。Enter 添加一段并清空锁定。角度以当前工作平面的 U 轴为零，向 V 轴为正。输入期间 Esc 先清空。没有表达式求值。 |
| 曲线分型 | 第二项显示 Tab 切换与 K、⌘Z。前次四点对照见实测记录。[过点曲线](https://plasticity-document-revisions.vercel.app/tool/spline-curve)和[控制点曲线](https://plasticity-document-revisions.vercel.app/tool/control-point-curve)的区别在于落点含义 | Tab 保留原落点并切换算法，可用 F 搜索 Curve 或 Control Point Curve。四点过点样条两边均显示三次一段。Sr3D 新建开放过点曲线采用弦长参数与平均节点插值。六个落点生成三次三段。以同一张截图反投影验证两处内控制点、蓝线最上方及最右方、绿线最上方，容差为 3 个图像像素。此例不能证明所有点列的曲率相同。 |
| 动态预览 | 过点草稿中蓝线穿过已落点，绿色预览延伸到光标。灰线和小蓝点标出控制多边形。轴向吸附时有紫色长线与浅色方形标记 | 蓝线保留右键收笔的结果，绿色预览假定再加一点。灰色控制多边形对应已落点的曲线。沿用 Sr3D 圆形落点，约束原点用白环标识。 |
| 轴约束 | 直线和两种样条的手册均列有 X、Y、Z | 支持三个模型轴，包括垂直工作面的轴。按同一键释放，落点后从当前高度续画。视线正对轴时，Sr3D 用向上移动表示正方向。K 切割限定在面内。 |
| 捕捉 | [工作平面](https://plasticity-document-revisions.vercel.app/plasticity-essentials/plasticity-interface/construction-plane)与[吸附](https://plasticity-document-revisions.vercel.app/plasticity-essentials/plasticity-interface/snap)说明 2D 投影和临时捕捉。实机六点曲线的第四点落在方块立边上 | 默认允许跨高度捕捉实体、曲线与曲面。离面捕捉只改变该点的高度。2D 吸附投影离散特征，忽略自由面命中。轻按 Shift 设置参考线，Ctrl 临时启用对象吸附。 |
| 回退与修改 | 两个工具都有 ⌘Z | 草稿内逐点撤销、重做、拖动修改。确认后整条曲线作为一步。 |
| 闭合 | Shift+A 后依次点四个角并回到首点，生成 Polyline.001。精确吸附阈值和接缝算法未知 | Sr3D 采用 8 个界面像素内识别已有点。三点起，首点出现绿环时单击闭合，拖动可调整首点。折线保留尖角，样条用周期三次曲线。单笔闭合或多笔共面围合后，内部可选。 |
| K 切割 | 两者显示 K。手册要求绘制时捕捉待切面上的点 | 直边平面上可画直线、折线、过点和控制点样条。首尾须连接边界，面内可继续加点。未支持跨面切割，尚未实测参照软件的连续落点。 |

## 从绘制进入挤出

| 测试步骤 | Plasticity 实机观察 | Sr3D 对应操作 |
| --- | --- | --- |
| 点击折线内部后按 E | EXTRUDE 显示 1 region，区域为蓝色，黄色圆点从拾取位置沿法向伸出 | 蓝色区域和黄色法向手柄。闭合折线和周期三次样条可生成封闭实体。 |
| 按 S、D，输入 12 | 第二个距离栏变为不可编辑，第一栏显示 12.0 厘米 | S 开启对称时隐藏第二栏。保留 Sr3D 的毫米单位。手动模式可按 Tab 切换两侧。 |
| 连按两次 Enter | 第一次结束数值输入，第二次新增 Extruded.001，原 Polyline.001 仍在大纲 | 结束输入和提交分开，源线保留。新增几何件归入当前精确对象。 |
| 撤销，点同一折线的边再按 E | 显示 1 curve，两个距离栏均可编辑 | 轮廓线生成无端盖的精确曲面片。 |
| 画两点并右键，另画样条按 Tab 和 Esc | 大纲中有 Line.001，没有增加样条 | 右键完成有效笔画。Tab 切换拟合模式，Esc 退出未提交的绘制。 |

[挤出手册](https://plasticity-document-revisions.vercel.app/solid/extrude)还列出目标体、布尔模式、拔模角、壁厚等参数。Sr3D 可以挤出含内孔的共面区域。实体使用原始曲线的精确分段。现可 Shift 加选同一平面多个区域，沿法向一次生成多个新实体，或指定可见实体作为布尔目标。B、Q、W、Shift+E、Shift+Q、T 分别对应新实体、并集、差集、交集、切片、保留工具体。双矩形算例和工程往返见[几何验收](VERIFICATION.md#多区域挤出的几何验收)。单条独立曲线仍生成曲面片。可按 F 点击两点或拖动设定方向，V 重新放置拖柄，支持几何和空白画布落点。Plasticity 按 F 后点击顶面中心，面板消失且保留选面，完整拾取行为仍待对照。单面及闭合区域支持沿法向的[连续拔模](VERIFICATION.md#挤出端点和拔模角)。[薄壁挤出](VERIFICATION.md#薄壁挤出)已核对方形顶面的正负厚度。第二角度和第二厚度尚未接入。

## 布尔

在独立窗口中按 Q，左下浮窗默认差集，先选目标再选工具体。选完工具体后看到半透明蓝、红叠色和三轴手柄。浮窗还有 Region、Keep Tools 和高级材质来源选项。[布尔手册](https://plasticity-document-revisions.vercel.app/solid/boolean)列出了命令中的变换和模式切换。

| 操作 | Sr3D 对照结果 |
| --- | --- |
| 无预选 Q、预选后 Q | 支持两种入口，带角色计数、分组交换、重新选取和取消恢复。 |
| Q、W、Shift+E、Shift+Q、T | 对应并集、差集、交集、切片和保留工具体。保留工具体时预览仍能看清交集。 |
| G、R、S | 对工具体执行精确变换。回车先确认变换，再确认布尔。Esc 可退回上一级。 |
| Region、材质来源、开放曲面 | 尚未实现。当前测试对象是同一曲面模型里的封闭实体。 |

## 命令和选择

F 在本机打开带搜索框的命令列表，最多同时显示八行。方向键到末项后停止。Shift+F 的建议列表依选区启用项目。Sr3D 的 F 只列已接入的命令，按英文关键词搜索。Shift+F 列出可映射的子集。暂未匹配所有命令排序、可用条件和窗口位置。

在 Plasticity 的默认立方体上，A 选中实体，Ctrl+2 得到 12 条边并进入圆角。Ctrl+3 得到六个面，全选六面再转边为空，Ctrl+4 转回实体，实体转 Ctrl+1 为空。Sr3D 以 Solid 拓扑计算边界和邻面，转换以单个几何件为限。A 选中当前精确对象的可见几何件，不含独立曲线。按 5 同时打开点、边、面和体。/ 聚焦选区。Shift+Space 和 Ctrl+Shift+Space 对应选区及相机平面。保留物体模式的无限网格。

### 过滤、相邻面和可见性

按 [Plasticity 命令与快捷键](https://plasticity-document-revisions.vercel.app/all-commands/plasticity-essentials) 和[选择操作](https://plasticity-document-revisions.vercel.app/plasticity-essentials/selecting-objects)建立测试步骤。实机对照的场景为一个立方体。

| 参考操作 | 本机 Plasticity 观察 | Sr3D 当前范围 |
| --- | --- | --- |
| A、Ctrl+2、3 | 保留 12 条边和圆角面板，下一次拾取改为面 | 数字行改变过滤器，未开始编辑的选区保持。D 后数字用于输入。 |
| 单个面、Ctrl+Shift+=、Option+A | 五个面，再留下一个相对面 | 原生拓扑按共享边扩展一圈。反选限于同一几何件和同一类元素。 |
| 单条边、Ctrl+Shift+=、Option+A | 一条边保持不变，反选到其余 11 条边 | 仅在选面时处理扩选。Ctrl+= 仍是测距。 |
| A、H、A、Option+H | 隐藏所选，隐藏后不再全选，恢复可见 | 支持按几何件隐藏与独显。切换视图不应改变导出几何。跨实体数量变化的撤销会清空临时隐藏状态。 |
| Shift+D、Esc | 参考应用仍保留复制体 | Sr3D 取消未提交的复制，仍有差异。 |
| 未选中时 C | 出现 Cut，含屏幕方向与延伸选项 | C 先选目标再选刀具，S 切换屏幕方向，E 切换延伸，X、Y、Z 可改用轴向切分。 |

### 右侧工具与视口

| 参考界面 | Sr3D 操作及范围 |
| --- | --- |
| Shader Mode | 4 列 3 行材质球，独立控制边线、曲线和面的显示。后六个为视图法线着色，条纹和同心环用于观察反光变化。尚无 All Matcaps 浏览器和定量曲率分析。 |
| Camera | 透视、正交、水平 FOV 的拖动、键入和重置。正交时停用 FOV。暂不支持 Squish。 |
| Grid、Snapping、Planes | 按产品要求沿用无限网格。间距按钮调整吸附步长。对象吸附细分为五类，工作平面可开启 2D 投影。Ctrl+Space 和 Ctrl+Shift+Space 暂时都以模型局部原点为基点，尚不能另点锚点。 |
| Measure Distance | 左栏卷尺和 Ctrl+=，两次单击或拖动测两点之间的直线距离。未验证参照软件的全部测量模式。 |

### 建议列表的原始次序

Curve Array、Mirror、Cut、Join、Unjoin、Hollow、Thicken、Pipe、Loft、Sweep、Revolve、Extrude、Patch、Offset Curve、Raise Degree、Rebuild、Project、Imprint、Complete Edge、Fillet、Draft Face、Match Face。

| 本机选区 | 可用项序号，从 1 开始 |
| --- | --- |
| 空 | 1、3 |
| 单个实体 | 1、2、3、5、6、15 |
| 六个面 | 1、3、6、7、8、9、10、11、12、14、15、16、21、22 |
| 十二条边 | 1、3、9、13、14、19、20 |

### macOS 菜单盘点

| 菜单 | 观察到的命令或分组 |
| --- | --- |
| Plasticity | 关于、服务、隐藏、显示全部、退出 |
| File | 新建文件、新建窗口、打开、保存、另存为、导出、退出 |
| Edit | 撤销、重做、重复命令、剪切、复制、粘贴、全选 |
| Selection | 隐藏、取消隐藏、隐藏其他、反转隐藏、聚焦、全选、取消选择、转为点、边、面、实体或组 |
| View | 重新载入、开发者工具、全屏 |
| Window | 最小化、缩放、填充、居中、调整和排列窗口、全部置前、文档列表 |
| Help | 版本、紧急清理备份 |

## F 检索清单

命令顺序和按键来自本机搜索列表。表内状态只表示 Sr3D 曲面编辑的对应范围。已接入指有可执行的同类操作，部分指已知缺少重要选项或上下文，未接入指此模式内未提供该操作，待复核指现有证据不足。具体验证见[验收记录](VERIFICATION.md)。键位已接入不代表所有机器都经过实机验证。

| 序号 | Plasticity 命令及按键 | 范围 | Sr3D 实现和差异 |
| --- | --- | --- | --- |
| 1 | Align | 未接入 | 没有统一的几何对齐命令 |
| 2 | Alternative Duplicate ⌥D | 未接入 | 没有关联副本快捷操作 |
| 3 | Boolean Q | 部分 | 实体并、差、交、切片及保留工具体。缺开放片、区域限定和材质来源 |
| 4 | Bridge ⇧B | 部分 | Shift+B 启动两条独立曲线的桥接，未统一接入边与顶点 |
| 5 | Bridge Curve | 部分 | 可调端点、切向和 G0～G3。尚未自动保持后续联动 |
| 6 | Bridge Surface | 未接入 | 没有带边界连续性选项的桥接曲面 |
| 7 | Center Box | 部分 | 提供参数立方体，未实现从中心点交互放置 |
| 8 | Center Circle ⇧C | 部分 | Shift+C 绘制独立圆，支持直径、方向和区域挤出，缺全套约束 |
| 9 | Center Point Arc | 部分 | 按圆心、起点、终点绘制，可输入转角及翻转方向 |
| 10 | Center Rectangle | 部分 | 中心和角点定宽高，支持 Shift 正方形。可输出四条独立边，待实机对照 |
| 11 | Check | 待复核 | 需要核对检查项与错误定位 |
| 12 | Complete Edge | 未接入 | 没有补全边工具 |
| 13 | Constrained Surface | 未接入 | 缺约束曲面求解 |
| 14 | Control Point Curve | 已接入 | 已实测控制点与过点两种曲线的切换 |
| 15 | Convert Vertex | 未接入 | 缺顶点转换 |
| 16 | Copy With Placement | 未接入 | 缺复制时指定基点 |
| 17 | Corner Box | 部分 | 提供参数立方体，缺角点式放置 |
| 18 | Corner Rectangle | 部分 | 支持对角点及 Shift 正方形约束，可输出四条独立边，待实机对照 |
| 19 | Create Instance | 未接入 | 没有关联实例 |
| 20 | Create Outline | 未接入 | 缺投影视图轮廓 |
| 21 | Create Viewspace Construction Plane ⌃⇧space | 部分 | 相机方向，固定原点 |
| 22 | Create Viewspace Construction Plane At Origin ⌃space | 已接入 | 已接入，使用模型局部原点 |
| 23 | Curve | 部分 | 已实测开放过点样条和控制点切换，见上文 |
| 24 | Curve Array | 未接入 | 缺沿曲线路径阵列 |
| 25 | Cut C | 部分 | 支持轴向、直线、部分圆与平面刀具，含屏幕方向和延伸。任意样条切实体仍有限制 |
| 26 | Cut Curve | 部分 | C C 进入切割曲线，支持空间与投影交点、闭合接缝。重合曲线未全面验证 |
| 27 | Cylinder | 部分 | 有参数圆柱体，放置流程未全部对照 |
| 28 | Deform | 未接入 | 缺自由变形 |
| 29 | Delete ⇧backspace | 部分 | 限多件模型内删除单个整件，禁止删空精确对象 |
| 30 | Delete Redundant Topology | 未接入 | 没有冗余拓扑清理 |
| 31 | Deselect All | 已接入 | Esc 结束当前工具后再清空选区 |
| 32 | Dimension = | 未接入 | 卷尺只显示距离，没有持久尺寸标注 |
| 33 | Dissolve backspace | 未接入 | 未实现融解子元素 |
| 34 | Draft Face | 部分 | 支持实体面的拔模，参考方向及多面条件待复核 |
| 35 | Duplicate ⇧D | 部分 | Shift+D 进入复制，取消时行为有差异 |
| 36 | Ellipse | 未接入 | 无椭圆工具 |
| 37 | Export 3mf | 未接入 | 未接到曲面模式导出菜单 |
| 38 | Export Hidden Line | 未接入 | 无隐藏线导出 |
| 39 | Export Iges | 部分 | 右栏和 F 可导出 IGES，限内核支持的几何 |
| 40 | Export Obj | 待复核 | OBJ 网格输出与精确曲面导出不同，需另验 |
| 41 | Export Parasolid | 未接入 | 无 Parasolid 原生导出 |
| 42 | Export Sat | 未接入 | 没有 SAT 原生导出 |
| 43 | Export Step | 部分 | 右栏和 F 可导出 STEP，装配层级未完全保留 |
| 44 | Export Stl | 部分 | 需经现有离散网格导出流程 |
| 45 | Export Svg | 未接入 | 缺 SVG 曲线导出 |
| 46 | Extend | 未接入 | 缺统一延伸命令 |
| 47 | Extrude E | 部分 | 实体平面、同平面多区域、单曲线、双向、对称、目标体与四种布尔模式。支持 F 两点定向和 V 枢轴。已核对单面正负距离的自动布尔、相邻直角平面的 Individual 正向新实体和并集。支持法向连续拔模，支持正负壁厚，缺独立第二厚度和第二角度，其他面组合待核对 |
| 48 | Fillet B | 部分 | D 倒圆、C 倒角、A 角度及越界恢复。已验证双距离圆角、立方体同半径及连续不同半径编辑、法兰整圈和圆孔口，复杂转角仍有限制 |
| 49 | Fillet Shell | 部分 | 选边后搜索 Fillet Shell，按当前边集进入圆角。缺独立重选阶段和张力选项 |
| 50 | Find Boundary Edges | 未接入 | 没有自动查找裸边 |
| 51 | Fork Material ⇧M | 未接入 | 没有曲面模式的材质分支命令 |
| 52 | Freestyle Mirror | 未接入 | 现有镜像使用模型轴，缺自由镜面 |
| 53 | Freestyle Move | 未接入 | 现有移动使用轴约束，缺两点自由放置 |
| 54 | Freestyle Offset Planar Curve | 未接入 | 缺自由平面偏移 |
| 55 | Freestyle Rotate | 未接入 | 缺自定义旋转轴和基点 |
| 56 | Freestyle Scale | 未接入 | 缺自由参照缩放 |
| 57 | Group Selected ⌃G | 未接入 | 没有曲面编辑内的分组系统 |
| 58 | Hide Selected H | 部分 | H 隐藏选中的整个几何件，独立曲线暂不支持 |
| 59 | Hide Unselected ⇧H | 部分 | Shift+H 隐藏其他几何件 |
| 60 | Hollow | 部分 | 实体抽壳已接入，曲率与复杂厚度限制待验证 |
| 61 | Imprint ⇧I | 未接入 | 未支持实体或曲线压印 |
| 62 | Insert Knot | 已接入 | 曲面片可插 U/V 节点，独立夹持曲线支持画布点选或输入参数百分比。不含非夹持周期曲线 |
| 63 | Invert Hidden ⌃H | 部分 | Ctrl+H 反转几何件可见性 |
| 64 | Invert Selection ⌥A | 部分 | Option+A 反选当前几何件内的同类元素，整件反选跳过隐藏项 |
| 65 | Isolate . | 部分 | 小数点临时独显所选件，保留此前隐藏集合 |
| 66 | Isoparam ⌃R | 未接入 | 未提供等参线提取 |
| 67 | Join J | 部分 | Shift 多选独立曲线，J 连接无分叉曲线链，缺曲面片缝合 |
| 68 | Line ⇧A | 部分 | 连续落点、输入、收笔、撤销、闭合、轴向约束。K 支持单平面折线切面 |
| 69 | Lock Selected | 未接入 | 无单件锁定开关 |
| 70 | Loft L | 部分 | L 只支持两条边的直纹面，不能多截面放样 |
| 71 | Loft Guide ⌥L | 未接入 | 无引导线放样 |
| 72 | Match Face | 部分 | 平面推拉可对齐平行面，缺通用曲面匹配 |
| 73 | Measure Continuity | 未接入 | 缺接缝连续性测量 |
| 74 | Measure Distance ⌃= | 已接入 | 实测两点测量和拖动测量，见上文 |
| 75 | Measure Radius | 未接入 | 无半径卷尺 |
| 76 | Mirror ⌥X | 部分 | 支持模型轴镜像，未覆盖自由镜像 |
| 77 | Move G | 部分 | 支持单个几何件和控制点的轴向位移 |
| 78 | Offset Curve O | 部分 | 可偏移独立平面直线、折线、圆弧、圆和光滑样条，可选同一链的多条曲线。样条使用三次拟合，复杂自交未自动修剪 |
| 79 | Paste With Placement | 未接入 | 没有按基点粘贴 |
| 80 | Patch ⇧J | 未接入 | 能建基础片，不能从边界补面 |
| 81 | Pipe P | 未接入 | 能建基础管状体，不能沿任意路径生成管道 |
| 82 | Place ⌃D | 未接入 | 没有交互式贴面放置 |
| 83 | Polygon | 部分 | 有正多边形、边数、内接外切、方向切换和独立边输出 |
| 84 | PolySplines | 未接入 | 没有 PolySplines 工具 |
| 85 | Project I | 未接入 | 缺曲线或几何体投影命令 |
| 86 | Publish To Plasticity Share | 未接入 | 没有连接该发布服务 |
| 87 | Push Face | 部分 | 单面拖动、向内越界恢复、数值推拉和对齐平行面，复杂多面条件待验 |
| 88 | Radial Array | 部分 | 支持按局部轴和数量环形阵列，缺关联实例 |
| 89 | Raise Degree ⇧S | 已接入 | 独立夹持曲线可用 ⇧S 逐次升至 16 次，曲面片仍需指定 U/V。非夹持周期曲线未开放 |
| 90 | Realize Instances | 未接入 | 没有关联实例转普通物体 |
| 91 | Rebuild | 部分 | 独立曲线支持重拟合、控制点和指定参数三种方式，曲面片重建未接入 |
| 92 | Rectangular Array | 部分 | 直线阵列支持行数、行距和范围，未覆盖全部放置方式 |
| 93 | Remove Fillets From Shell | 未接入 | 缺自动移除壳体圆角 |
| 94 | Remove Material ⌥M | 未接入 | 未接入曲面内材质移除 |
| 95 | Remove Nominal Surface | 未接入 | 缺移除名义曲面命令 |
| 96 | Reverse | 已接入 | 曲面片反向、选中独立曲线后右栏或 F 搜索 Reverse。单条直线、样条和圆均已验证，未验批量操作 |
| 97 | Revolve | 部分 | 有轴向旋转成形，缺完整的自由轴选取 |
| 98 | Rotate R | 部分 | 支持按轴旋转实体和部分曲面片 |
| 99 | Scale S | 部分 | 支持单个几何件缩放 |
| 100 | Section Analysis | 未接入 | 无动态剖面分析 |
| 101 | Select Adjacent ⌃⇧= | 已接入 | Ctrl+Shift+= 对所选面按共享边扩展一圈 |
| 102 | Select All A | 部分 | A 选中所有可见几何件，不包含独立曲线 |
| 103 | Select All Curves | 未接入 | 独立曲线当前只能单选 |
| 104 | Select All Measurements | 未接入 | 测量结果没有独立对象集合 |
| 105 | Select All Sheets | 已接入 | F 搜索 Select All Sheets，选择可见曲面片和圆片 |
| 106 | Select All Solids | 已接入 | F 搜索 Select All Solids，选择可见封闭实体 |
| 107 | Select Next Entity Collection ⌃⇧T | 未接入 | 没有选择集合轮换 |
| 108 | Select Previous Entity Collection ⌃T | 未接入 | 没有选择集合轮换 |
| 109 | Set Material M | 未接入 | 着色预览不修改实体材质。面板的 M 用于推拉匹配 |
| 110 | Slide ⇧G | 未接入 | 缺曲线与曲面控制点滑移 |
| 111 | Slot | 未接入 | 缺直接画槽轮廓 |
| 112 | Smart Command | 未接入 | 没有统一智能命令 |
| 113 | Sphere | 部分 | 参数球体已接入，交互放置待核对 |
| 114 | Spiral | 部分 | 有平面螺旋线和圈数输入，未覆盖空间螺旋线 |
| 115 | Split Segment | 已接入 | 可以在独立曲线上按点分段 |
| 116 | Square | 未接入 | 缺四边界构面 |
| 117 | Subdivide | 未接入 | 未接入曲面细分命令 |
| 118 | Sweep ⇧P | 部分 | 支持限定边选区中的扫掠，缺完整的截面和轨道选项 |
| 119 | Sweep Tool | 待复核 | 需区分与 Sweep 的工具上下文 |
| 120 | Tangent Arc | 部分 | 可从独立曲线指定起点和切向，尚未接入实体边及双边相切 |
| 121 | Tangent Circle | 未接入 | 缺相切圆 |
| 122 | Text | 未接入 | 缺曲面编辑原生文本轮廓 |
| 123 | Thicken | 部分 | 基础加厚已接入，曲面类型和容错待核对 |
| 124 | Three Point Arc | 部分 | 指定起点、终点及途经点，支持优弧和劣弧 |
| 125 | Three Point Box | 未接入 | 缺三点放置立方体 |
| 126 | Three Point Circle | 部分 | 三个不共线点确定圆，非法点组不提交 |
| 127 | Three Point Rectangle | 部分 | 两点定底边、第三点定有向高度。支持 Shift 正方形，可输出四条独立边，待实机对照 |
| 128 | Toggle Curvature | 部分 | 独立曲线有曲率梳，未实现定量曲面曲率 |
| 129 | Toggle Points | 部分 | 曲线控制点随选区显示，缺全局独立开关 |
| 130 | Trim T | 部分 | 对独立曲线按交点修剪，未覆盖任意曲面边界 |
| 131 | Two Point Circle | 部分 | 直径两端点确定圆，可锁定直径和方向 |
| 132 | Ungroup Selected ⌥G | 未接入 | 没有曲面编辑内的组操作 |
| 133 | Unhide All ⌥H | 部分 | Option+H 恢复当前精确对象全部几何件 |
| 134 | Unisolate ⌥. | 部分 | Option+. 退出独显并恢复之前的隐藏集合 |
| 135 | Unjoin ⌥J | 部分 | 在内部满重节点拆开独立曲线，缺曲面片拆离 |
| 136 | Unlock All | 未接入 | 没有几何件锁定集合 |
| 137 | Untrim ⌥T | 未接入 | 缺恢复裁剪前曲面 |
| 138 | Unwrap Face | 未接入 | 缺曲面展开 |
| 139 | XNurbs | 未接入 | 无对应构面求解器 |
| 140 | Create construction plane ⌃⇧space | 部分 | 相机方向，固定原点 |
| 141 | Create construction plane at origin ⌃space | 已接入 | 已接入，使用模型局部原点 |
| 142 | Reset construction plane | 已接入 | 已接入，见上文 |
| 143 | Set construction plane to selection ⇧space | 已接入 | 已接入，见上文 |
| 144 | File: export ⇧⌘E | 部分 | Shift+Command+E 打开 STEP 导出，IGES 另有入口 |
| 145 | File: import ⇧⌘O | 部分 | Shift+Command+O 调用现有模型导入 |
| 146 | File: new ⌘N | 部分 | 沿用宿主新建文档流程，曲面新建仍以立方体起步 |
| 147 | File: open ⌘O | 部分 | Command+O 打开 Sr3D 工程 |
| 148 | File: quick save version | 未接入 | 没有一键版本快存 |
| 149 | File: save ⌘S | 部分 | Command+S 保存已确认的 Sr3D 工程 |
| 150 | File: save as ⇧⌘S | 部分 | Shift+Command+S 另存工程 |
| 151 | File: save as startup | 未接入 | 没有另存为启动模板 |
| 152 | Grid: decrease grid size | 部分 | 减小吸附步长，保留无限网格 |
| 153 | Grid: increase grid size | 部分 | 增大吸附步长，保留无限网格 |
| 154 | Grid: toggle grid snapping | 已接入 | 已接入右栏吸附开关 |
| 155 | Toggle object snapping | 已接入 | 已接入右栏吸附开关和 Ctrl 临时启用 |
| 156 | New window | 待复核 | 沿用宿主窗口管理，待单独验证 |
| 157 | Quit ⌘Q | 待复核 | 应用级退出，待核对多文档保存提示 |
| 158 | Repeat last command ⇧R | 部分 | Shift+R 在兼容选区重新启动工具，不重复删除或沿用前次参数 |
| 159 | Search F | 部分 | 已接入，见上文 |
| 160 | Sidebar: toggle left ⌃B | 部分 | Ctrl+B 切换左侧工具栏 |
| 161 | Sidebar: toggle right ⌃⇧B | 部分 | Ctrl+Shift+B 切换右侧属性栏 |
| 162 | Suggested commands ⇧F | 部分 | 已接入，见上文 |
| 163 | Orbit: dolly in | 待复核 | 已有视口手势，未逐一验证同名离散命令 |
| 164 | Orbit: dolly out | 待复核 | 已有视口手势，未逐一验证同名离散命令 |
| 165 | Orbit: pan down | 待复核 | 已有视口手势，未逐一验证同名离散命令 |
| 166 | Orbit: pan left | 待复核 | 已有视口手势，未逐一验证同名离散命令 |
| 167 | Orbit: pan right | 待复核 | 已有视口手势，未逐一验证同名离散命令 |
| 168 | Orbit: pan up | 待复核 | 已有视口手势，未逐一验证同名离散命令 |
| 169 | Orbit: rotate down | 待复核 | 已有视口手势，未逐一验证同名离散命令 |
| 170 | Orbit: rotate left | 待复核 | 已有视口手势，未逐一验证同名离散命令 |
| 171 | Orbit: rotate right | 待复核 | 已有视口手势，未逐一验证同名离散命令 |
| 172 | Orbit: rotate up | 待复核 | 已有视口手势，未逐一验证同名离散命令 |
| 173 | Selection mode: set all 5 | 已接入 | 已接入，见上文 |
| 174 | Selection mode: set control-point 1 | 已接入 | 已接入，见上文 |
| 175 | Selection mode: set edge 2 | 已接入 | 已接入，见上文 |
| 176 | Selection mode: set face 3 | 已接入 | 已接入，见上文 |
| 177 | Selection mode: set solid 4 | 已接入 | 已接入，见上文 |
| 178 | Selection: convert to control-points ⌃1 | 部分 | 已接入，见上文 |
| 179 | Selection: convert to edges ⌃2 | 部分 | 已接入，见上文 |
| 180 | Selection: convert to faces ⌃3 | 部分 | 已接入，见上文 |
| 181 | Selection: convert to groups ⌃5 | 未接入 | 没有组选择转换 |
| 182 | Selection: convert to solids ⌃4 | 部分 | 已接入，见上文 |
| 183 | Selection: toggle control-point | 已接入 | Shift+1 单独开关控制点过滤，保留被动选区 |
| 184 | Selection: toggle edge | 已接入 | Shift+2 单独开关边过滤，保留被动选区 |
| 185 | Selection: toggle face | 已接入 | Shift+3 单独开关面过滤，保留被动选区 |
| 186 | Selection: toggle solid | 已接入 | Shift+4 单独开关几何件过滤，保留被动选区 |
| 187 | Viewport: focus / | 部分 | macOS 实测聚焦所选直线 |
| 188 | Viewport: navigate to back ⌃numpad1 | 已接入 | 按键分发测试通过，待实体键盘复核 |
| 189 | Viewport: navigate to bottom ⌃numpad7 | 已接入 | 已在桌面发送 Ctrl+小键盘 7，硬件待测 |
| 190 | Viewport: navigate to front numpad1 | 已接入 | 按键分发测试通过，待实体键盘复核 |
| 191 | Viewport: navigate to left ⌃numpad3 | 已接入 | 按键分发测试通过，待实体键盘复核 |
| 192 | Viewport: navigate to right numpad3 | 已接入 | 按键分发测试通过，待实体键盘复核 |
| 193 | Viewport: navigate to selection space | 部分 | 优先正视工作平面，否则导航到选区 |
| 194 | Viewport: navigate to top numpad7 | 已接入 | 已在桌面发送小键盘 7，硬件待测 |
| 195 | Viewport: toggle curves | 已接入 | 已接入右栏着色开关 |
| 196 | Viewport: toggle edges | 已接入 | 已接入右栏着色开关 |
| 197 | Viewport: toggle faces | 已接入 | 已接入右栏着色开关 |
| 198 | Viewport: toggle orthographic camera numpad5 | 已接入 | 按键分发测试通过，待实体键盘复核 |
| 199 | Viewport: toggle overlays ⌥⇧Z | 部分 | Option+Shift+Z 切换线框及辅助网格 |
| 200 | Viewport: toggle render mode | 未接入 | 独立渲染工作区仍需单独切换 |
| 201 | Viewport: toggle xray mode ⌥Z | 部分 | Option+Z 切换实体透显与穿透边线 |
