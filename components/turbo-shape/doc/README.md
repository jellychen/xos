# Turbo Shape 建模内核

在 [Surface](surface/README.md) 做多边形编辑，在 [Soup](soup/README.md) 读写文件和整理独立面环，在 [Tris](tris/README.md) 处理三角片。需要在这些表示之间切换时，先查 [Convert](convert/README.md) 的输入与返回类型。

[全部可运行示例](examples.md) · [建模算子与重载](operators.md) · [逐函数清单](functions.csv) · [按模块统计](inventory.md) · [构建与维护](maintenance.md) · [测试与性能数据](../../../benchmark/turbo-shape/README.md)

## 从任务进入

| 我要做什么 | 从这里开始 | 结果怎样验收 |
| --- | --- | --- |
| 曲面构造、带孔轮廓拉伸与回退 | [Solid 曲面与实体建模](solid/guide.md) | 核对参数域、裁剪环、流形、体积、面号与编辑快照 |
| 读入网格，写回文件或字节串 | [格式与读写](soup/io/guide.md) · [OBJ 内存往返](soup/start.md) · [STL 与截断检测](soup/io/start.md) | 检查读写错误、面数和角点层，导入后再诊断几何 |
| 选中点、边或面做编辑 | [拾取](surface/picker/README.md) · [算子目录](surface/operator/README.md) · [面中心拖动](surface/start.md) · [连续拖动和独立诊断](surface/operator/example-drag.md) | 在快照上编辑，失败回到前一版本，拓扑变化后重取句柄 |
| 镜像编辑、内插和挤出 | [修改器栈与镜像](surface/modifier/guide.md) · [双轴示例](surface/modifier/start.md) · [调整顺序](surface/modifier/example-stack.md) | 确认接缝共用顶点，提交后检查显示网格 |
| 自由切割、投影或无限平面切割 | [切割方式与限制](surface/operator/face/knife-guide.md) | 分清未切到、成功切割和非法输入，检查封口 |
| 倒角、倒圆与变形 | [倒角](surface/operator/chamfer/README.md) · [变形](surface/operator/deformation/README.md) | 复核端部、面朝向、材料体积及自交 |
| 处理打印模型 | [水密与自交](surface/doctor/guide.md) · [修复开口](surface/doctor/example-repair.md) · [拆分扇区](tris/example-split.md) | 分别验证拓扑、接触、自交、闭合及方向 |
| 做并集、交集或差集 | [低层布尔](boolean/start.md) · [保留编辑属性的布尔](surface/boolean/guide.md) | 单独判断计算失败与合法空集，再检查实体 |
| 细分、三角化、UV 展开 | [细分通道](subdivision/guide.md) · [三角化](tessellation/guide.md) · [展开](unfold/start.md) | 顶点号、角点号、纹理接缝与三角索引分别核对 |
| 生成软管，雕刻与重建 | [路径和端盖](lathe/guide.md) · [雕刻会话](sculpter/guide.md) · [距离场](voxels/start.md) | 预览通过后再提交，重建后重新拾取 |
| 骨骼绑定、刷权重、FK 与 IK 动画编辑 | [绑定后改网格](rig/guide.md) · [Blender 对照](rig/blender.md) | 分别核对骨骼姿态、权重、关键帧、网格形变和撤销 |

## 按源码模块浏览

| 模块 | 主要内容 | 最小示例 |
| --- | --- | --- |
| [scripter](../scripter/README.md) | 可选的 Python 模块、宿主对象与脚本运行器 | [绑定内核](scripter/start.md) |
| [base](base/README.md) | 数学、空间算法、容器、COW 和并行 | [分块写入](base/start.md) |
| [soup](soup/README.md) | 多边形输入、属性、索引、读写和渲染 | [内存模型](soup/start.md) |
| [surface](surface/README.md) | 半边存储、流形、算子、历史、修改器 | [快照与回撤](surface/start.md) |
| [tris](tris/README.md) | 三角网格、流形检查和四边化 | [开口判定](tris/start.md) |
| [tessellation](tessellation/README.md) | 单面剖分、投影、对角线和剪耳 | [四角面剖分](tessellation/start.md) |
| [subdivision](subdivision/README.md) | 拓扑细化和可选 UV | [一次细分](subdivision/start.md) |
| [bvh](bvh/README.md) | 包围盒树、射线、表面投影和凸包 | [提取凸包](bvh/start.md) |
| [occlusion](occlusion/README.md) | 局部空间 BVH、批量可见性和最近命中 | [提交三角形与相机](occlusion/start.md) |
| [boolean](boolean/README.md) | 闭合实体的集合运算 | [交集](boolean/start.md) |
| [convert](convert/README.md) | 各种表示之间的转换 | [往返检查](convert/start.md) |
| [lathe](lathe/README.md) | 路径、变截面与端口倒圆 | [封口软管](lathe/start.md) |
| [sculpter](sculpter/README.md) | 笔刷、对称、预览与笔画回滚 | [撤回笔画](sculpter/start.md) |
| [rig](../rig/rig.h) | 自动绑定、FK 与 IK、权重转移与动作编辑 | [绑定和网格编辑](rig/guide.md) |
| [voxels](voxels/README.md) | 距离场、偏移、布尔和提取 | [独立副本](voxels/start.md) |
| [unfold](unfold/README.md) | 切缝、约束求解、松弛和 UV 写回 | [单图展开](unfold/start.md) |

## 如何读函数页

文档目录沿用源码的相对路径，`surface/mesh.h` 对应 [surface/mesh.md](surface/mesh.md)。同名函数按完整签名分别列出，定义与声明互相链接。字段和枚举表展示默认值，参数说明及返回约束来自维护在代码旁的注释。

- **模块示例** 列出所需的头文件和一个返回 `bool` 的函数，独立编译运行。可用 [示例检查工具](../../../benchmark/turbo-shape/doc-examples.py) 一次验证全部示例。
- **测试调用与内核调用** 是 Clang 解析到的调用表达式。参数初始化、返回值处理及错误分支可点击旁边的文件和行号查看。测试中也包含故意提交非法输入的情况。
- **按签名构造的调用片段** 使用当前作用域中的对象和形参名。`self` 表示接收对象，模板参数、外部存储与回调由调用方提供。私有成员及局部函数只说明内部协作，不作为外部 API。已删除的拷贝操作用编译期约束展示。
- 修改器是 [surface/modifier](surface/modifier/README.md) 下的单独构建开关。UV 模块目录为 `unfold`，开关沿用 `uv_unfold`。具体依赖见 [构建配置](../xmake.config.lua)。

## 设计与验收

[流形约束](../AGENTS.md) · [建模能力与待办](modeling-gaps.md) · [Blender 修改器对照](blender-modifiers.md) · [Cinema 4D 能力对照](cinema-4d-geometry.md) · [压力测试和重放命令](../../../benchmark/turbo-shape/README.md#暴力测试与单例重放)
