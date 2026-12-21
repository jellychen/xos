# 可展面、截面与曲面查询

[SolidCore](https://github.com/tangency-labs/solidcraft/tree/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore) 的 [来源声明](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/ATTRIBUTION.md) 指明其几何内核和操作层源自 NVIDIA USD BRep v1.0.1 的 SMLib 与 SM_API。此次分别核对两套上游实现。外部程序直接调用 NVIDIA 的 [SmTol](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/inc/SmTol.h#L567) 和 `N_SrfDerivs`。展开、截面算法对照 Rust 的公开操作。生产目标独立构建，来源和改动见 [NOTICE](../../../components/turbo-shape/solid/NOTICE)。

## 逐项比较

[压力集](results/release/develop-stress.json)使用种子 593501，五类各 20,000 组。[曲面查询集](results/release/probe-sheet.json)使用种子 593502，六类各 2,000 组。[普通集](results/release/develop.json)为压力集的前 2,500 组，不重复计数。20 个方法共 368,000 次 Rust 对照，326,139 次返回值匹配、40,513 次双方均无结果、1,348 次有差异。模型容差要求数值相等。其他量要求字段数量相同且每项差值不超过 `1e-9 × max(1, |a|, |b|)`。双方均无结果包含本来就没有控制网的解析面，不能全部计为拒绝。

| Rust 方法分组 | 数量 | 对照与独立检查 |
| --- | ---: | --- |
| Developables.chart_* | 3 | 斜平面、偏移圆柱、正负半角、角度跨多圈和锥顶。14,000 组另核对正逆映射、两条切向量长度和内积 |
| Developables.hermite_* | 4 | 四阶复合导数界、余项、细分节点和三次控制点。另验节点覆盖、每段余项和端点导数 |
| Developables.smooth_* | 5 | 直线、圆、椭圆、折线和有理样条的分段、区间、导数界、舍入量及点和切向量 |
| Developables.flatten_curves | 1 | 17,992 次展开匹配，2,000 次双方拒绝，8 次仅 C++ 返回结果 |
| Sections | 2 | 等弧长采样和开截面反向判断。核对 333,148 个截面位置上的离开方向和高阶约束 |
| Probes.zone_tolerance_for_size | 1 | 18,946 次与 Rust 相等，1,054 次相差一个浮点间距。另有 20,000 次与 NVIDIA 精确相等 |
| Probes.surface_* | 4 | 检查求值器可构造性、点和一阶导数、投影、控制网。286 次平面投影差异。另有 2,000 张有理曲面与 NVIDIA 的点和一阶导数匹配 |

## 差异与精度

- Rust 在 8 条圆锥参数曲线上返回 `NotFinite`。C++ 允许在父区间未能界定导数时二分重试，最多 10 层。独立求值以 de Boor 算法计算原参数曲线，用解析公式展开，再与三次 Bernstein 求值比较。8 条曲线共 142 段，每段加密到 1,025 个点，145,550 次检查的最大误差占各自要求的 52.972%。原始编号和上游错误保存在压力集的 `rechecked`。
- 全集另查 54,000 个精确边采样点，以及 115,481 个三次段上的 1,039,329 个点。每段参数连续，报告界限不超过目标，最大实测误差占目标的 99.174%。采样检查允许在报告界限上加 `1e-12 × max(1, ‖P‖)` 的计算舍入量。抽样无法证明任意输入上的误差界限。
- [Rust 平面投影分支](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/eval/uv.rs#L305)只检查解是否有限。286 个目标点离平面 100 个单位，远超 `1e-7` 的接受距离。C++ 按接口距离约定拒绝。其余查询覆盖圆柱、圆锥、球、管角起点为零的环面和正权张量积曲面。独立检查用解析导数和有理 Bernstein 导数，另与 SMLib 比较的最大分量绝对误差为 `2.324e-14` 以内。
- 尺寸分档之外，[SolidCore](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/geom/tol.rs#L332)使用自身的幂和对数函数。C++ 采用与 NVIDIA 一致的公式。与 Rust 相差的最大绝对值为 `1.293e-26` 以内。保留该差异以便跟踪临界距离处的接受行为。

## 性能

[五轮记录](results/release/develop-time.json)来自 macOS arm64，Apple Clang 21 C++20 串行 `-O3 -DNDEBUG`，Rust release 单线程。两端预先读入原生曲线，每组输入调用 8 次。展开计入创建中性面、生成边和各自公开接口的内部转换。平滑分段计时不含后续的采样。排除流读写和 Python 验证。预热一轮，再交替安排五轮顺序，按每轮单次均值取中位数。只选两边成功且结果匹配的样本，各轮重验输出。

| 任务 | 输入数 | SolidCore 每次 | C++ 每次 | 比值 |
| --- | ---: | ---: | ---: | ---: |
| 精确边展开 | 150 | 504.44 ns | 67.23 ns | 7.50× |
| 样条平滑分段 | 200 | 1,793.70 ns | 317.64 ns | 5.65× |
| 圆锥三次逼近 | 299 | 114,637.23 ns | 20,754.65 ns | 5.52× |

三项均未达到十倍。数据只覆盖上述 C++ 和 Rust 公开操作。NVIDIA 在本次只作精度对照。

## 回归和范围

[生成器](develop.py)发现任何差异都会返回非零状态。[复现命令](README.md)另用 `cmp` 核对记录中的差异。结果文件会受平台浮点实现影响。串行、内置线程池、oneTBB 的 xmake Release 版本对普通集和曲面查询集回放逐字节一致，21 次 macOS `leaks` 检查均为零泄漏。ASan 和 UBSan 运行几何、实体、STEP 和曲面回归，普通集与 Release 一致，曲面查询集最大归一化分量差小于 `3e-16`。

[原生测试](../solid-patch-test.cc)另验 1 至 16 次样条、锥顶、非法权重及多边批次原子拒绝。[接口说明](../../../components/turbo-shape/doc/solid/guide.md)列出参数约定。当前展开处理单个解析中性面上的有序边。多面折弯、展开后排碰、全实体探查和完整流形验收仍需分别验证。
