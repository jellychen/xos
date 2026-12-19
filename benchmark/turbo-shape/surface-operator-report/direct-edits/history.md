# Surface 调用者快照、回滚与重做

[两种构建的记录](history.csv) · [逐项检查代码](../../surface-operator-rollback.h) · [大网格驱动](../../surface-operator-scale.cc) · [拖动与镜像驱动](../../surface-operator-drag.cc) · [保存与回滚耗时](history-cost.md) · [分配和拖动](cost.md) · [逐步压力测试](history-stress.md)

串行、并行各通过 33 项，逐项输入、输出和属性摘要一致。19 项在 102,400 面的闭合环面上执行。另有 7 项连续拖动、1 项创建厚度和 6 项双轴镜像。镜像名称末尾为显示网格的面数，面数列统计实际编辑的控制网格。

1. 调用方在编辑前保存 COW 快照，独立记录坐标位模式、半边连接、删除槽、属性表和四类标签，另存点、边、半边、面选择标记、面角和顶点 UV、顶点颜色、顶点和面法线。
2. 操作后要求状态确实改变且原快照未变，保存重做版本。回滚到同一网格对象，逐字比较两组数据并验证半边拓扑。
3. 在回滚后的分支写入坐标、选择标记和 UV，再重做。逐字比对编辑结果和父版本，检查共享状态及拓扑。CSV 的摘要用于跨进程复核，程序内的比较保留完整数据。
4. 7 个拖动工具各自执行 32 批，每批 127 次绝对参数更新。每次更新后独立检查流形和对应端点。挤出和内插刚建立侧壁时也检查连接，允许坐标暂时重合。
5. 镜像同时覆盖 Clipping 开关，逐步核对控制网格和恢复后的预览。只验证拓扑流形，不检查穿模。测试与计时分开运行，未测的属性类型、选区和操作序列仍需独立验证。

| 操作 | 操作前面数 | 重做后面数 | 串行回滚与重做 | 并行回滚与重做 |
| --- | ---: | ---: | --- | --- |
| `VertexOps.Transform.2` | 102,400 | 102,400 | 通过 | 通过 |
| `EdgeOps.Transform` | 102,400 | 102,400 | 通过 | 通过 |
| `VertexOps.Connect` | 102,400 | 102,401 | 通过 | 通过 |
| `EdgeOps.CenterSplit.3` | 102,400 | 102,400 | 通过 | 通过 |
| `FaceOps.CenterSplit.2` | 102,400 | 102,403 | 通过 | 通过 |
| `EdgeOps.RingCut` | 102,400 | 102,720 | 通过 | 通过 |
| `EdgeOps.Dissolve.2` | 102,400 | 102,399 | 通过 | 通过 |
| `EdgeOps.Collapse` | 102,400 | 102,400 | 通过 | 通过 |
| `VertexOps.Delete.1` | 102,400 | 102,396 | 通过 | 通过 |
| `EdgeOps.Delete.1` | 102,400 | 102,398 | 通过 | 通过 |
| `FaceOps.Delete.1` | 102,400 | 102,399 | 通过 | 通过 |
| `FaceOps.Inset` | 102,400 | 102,404 | 通过 | 通过 |
| `FaceOps.Extrude.1` | 102,400 | 102,404 | 通过 | 通过 |
| `FaceOps.Triangulate` | 102,400 | 204,800 | 通过 | 通过 |
| `EdgeOps.CenterSplit.1` | 102,400 | 102,400 | 通过 | 通过 |
| `FaceOps.CenterSplit.1` | 102,400 | 409,600 | 通过 | 通过 |
| `FaceOps.CoplanarSubdivision.1` | 102,400 | 409,600 | 通过 | 通过 |
| `FaceOps.CatmullClark` | 102,400 | 409,600 | 通过 | 通过 |
| `WeightedSubdivision.Apply` | 102,400 | 409,600 | 通过 | 通过 |
| `DeformationOps.Substantialize` | 2 | 8 | 通过 | 通过 |
| `CubizationContext.SetPercentOffset` | 20 | 20 | 通过 | 通过 |
| `LaplaceSmoothingContext.SetPercentOffset` | 20 | 20 | 通过 | 通过 |
| `NormalOffsetContext.SetOffset` | 20 | 20 | 通过 | 通过 |
| `TaperContext.SetPercentOffset` | 20 | 20 | 通过 | 通过 |
| `SphericizeContext.SetPercentOffset` | 20 | 20 | 通过 | 通过 |
| `SubstantializeContext.SetFrontVerticesOffset` | 8 | 8 | 通过 | 通过 |
| `SubstantializeContext.SetBackVerticesOffset` | 8 | 8 | 通过 | 通过 |
| `XY.clip.1024` | 256 | 256 | 通过 | 通过 |
| `XY.free.1024` | 256 | 256 | 通过 | 通过 |
| `XY.clip.16384` | 4,096 | 4,096 | 通过 | 通过 |
| `XY.free.16384` | 4,096 | 4,096 | 通过 | 通过 |
| `XY.clip.102400` | 25,600 | 25,600 | 通过 | 通过 |
| `XY.free.102400` | 25,600 | 25,600 | 通过 | 通过 |
