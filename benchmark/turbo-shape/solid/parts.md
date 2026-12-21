# 实体分组与拆分

## 行为边界

[按外壳拆分](../../../components/turbo-shape/solid/topo/separate-bodies.cc) 对照 [NVIDIA SmBrep::CreateOneBrepPerBody](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmBrep.cpp#L38564)。按外部区域列出的外壳顺序拆分，遍历相邻区域的壳，保留内部所有空腔和岛。SMLib 会转移对象所有权，本地保留原快照。SMLib 闭壳的两侧在本地共用一份壳记录。

[按组选择](../../../components/turbo-shape/solid/topo/parts.cc) 对照 [SolidCore 的 Brep::part](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/cad-values/src/brep/part.rs#L238)。输入使用 HeldBody::parts 约定的材料位置，跳过外部区域和空腔。保留选中材料的空腔，将同时选中的岛放回对应空腔，未选容器中的独立岛归到外部区域。面、边和顶点按首次出现编号，保留原边上仍然存在的使用位置，并把新的首个使用位置转到最前。空组、组内重复和越界会使整批失败。空列表成功返回零组。

[原生组合](../../../components/turbo-shape/solid/topo/body-compound.h) 按 HeldKernel::join_pieces 约定接收至少两个已确认分离的闭壳。按组读取时继续持有原生几何，不改控制点、裁剪线或各实体局部编号。这个接口不检测相交或重合。对含空腔的拓扑记录可以分组和重编号，尚不能把任意多壳记录转成单个可编辑 Body。

## SolidCore 对照

[输入生成器](parts.py) 用 25 类记录覆盖四面体方向、闭壳、空腔、递归岛、仅保留父体或岛、并列空腔、开放面、极点环、独立线框和嵌入线、共享边和多面共边、重复选择及损坏的环或壳。[原版调用](parts-reference.rs) 和 [本地调用](../solid-topology-compare.cc) 逐字节对照每个分组的面、边、顶点来源表、各区域壳列表、面方向、环、边端点和完整用边次序。生成器另按场景检查应该返回的组数和失败状态。

| 输入 | 成功 | 按预期拒绝 | 输出分组 | 差异 |
| --- | ---: | ---: | ---: | ---: |
| [常规 2,000 份](results/release/parts-base.json) | 1,280 | 720 | 2,320 | 0 |
| [独立种子 100,000 份](results/release/parts-stress.json) | 64,000 | 36,000 | 116,000 | 0 |

[原生组合对照](results/release/compound-base.json) 分 1,000 组，合计 5,491 个独立实体，含 1,383 个盒子、1,324 个圆柱、1,386 个圆台、1,398 个空心管。先检查各自的闭合流形，再将原生环和有向边交给 [Rust 组合函数](parts-reference.rs)。来源映射转换成同一格式后，拓扑输出全部一致。原版测试使用结构占位几何，不比较两套内核的曲面坐标。[原生回归](../solid-body-test.cc) 另验证带孔板与空心管的体积、原壳地址、嵌套选择来源、失败后源快照和 1,024 个独立盒子逆序拆分。

## NVIDIA 对照

[原版测试](smlib-topology.cc) 创建真实盒子，每个样例有零至四组外壳，包含至多六层同心嵌套及同一父体中的并列空腔。构造器默认把盒子放在外部区域，测试在拆分前按已知布局关联父子区域。没有测试从空间坐标自动推断包含关系。

[240 组结果](results/release/smlib-separation.json) 共拆出 480 个实体、1,832 个区域，其中 648 个空腔。1,352 个几何壳、8,112 个面、16,224 条边和 10,816 个顶点。按实体顺序核对各类数量、原始面号、逐区域空腔标记和每侧壳的面集合。[独立检查](smlib-separation.py) 验证壳的双侧引用、每个盒子的拓扑计数和每个原面只归属一个结果。无差异。该分支不覆盖任意非流形壳之间的配对。

## 性能和回归

[十轮计时](results/release/parts-timing.json) 在 macOS arm64 串行 Release 下，预热一次，再交替运行常规集前 500 份记录。每轮核对输出。排除解析、初始编号、打印和返回结果销毁。C++ 中位数 2.970 毫秒，Rust 5.770 毫秒。Rust 复制并检查几何数据，C++ 返回拓扑与来源映射。耗时比约 1.94，不能作为相同几何操作提速的结论。

串行 Release、oneTBB 构建和串行 ASan/UBSan 均通过实体、常规分组、原生组合和 NVIDIA 拆分测试。查询自身保持串行。三个配置还各自重放了 100,000 份分组记录，报告逐字节一致。macOS leaks 分别对实体回归和 2,000 份常规分组报告零泄漏，受限进程的内存展示受系统限制。

[结构检查](../../../components/turbo-shape/solid/topo/structure.cc) 允许无法直接编辑的记录，例如多面共边。上述结果不代表可以把这些记录直接提交成流形实体。
