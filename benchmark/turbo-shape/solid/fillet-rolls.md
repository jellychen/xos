# 从接触轨迹重建倒圆面

[内核入口](../../../components/turbo-shape/solid/blend/fillet-roll.h) · [采集程序](roll-capture.h) · [回放驱动](../solid-roll-compare.cc) · [核对脚本](fillet-rolls.py) · [结果与摘要](results/release/fillet-rolls.json) · [计时原始记录](results/release/roll-replay-time.json)

## 比较范围

在 NVIDIA USD BRep 固定提交 `3fd5b954` 的独立测试程序中，对 4,000 个长方体的两条相邻边做不同半径的倒圆。临时观测程序和未经修改的原库返回的 4,000 行整件记录逐字节一致。内核独立编译，不链接原库。

| 输入 | 独立计算后逐位比较的字段 | 样本 | 差异 |
| --- | --- | ---: | ---: |
| 球心线与两条接触线的六个端点 | 六个齐次控制点、解析坐标系、极坐标系、两个半径、长度和圆心角 | 8,000 | 0 |
| 每张面 5 个 U 和 11 个 V | 原版 SmCone::EvaluatePoint 的 XYZ，包括端点容差两侧 | 440,000 | 0 |
| 最近两站的 UV | 向前延长一步后裁剪出的矩形和初值 | 6,950 | 0 |
| 重建的两张面及本地算出的初值 | 有解标记、两个参数点和有符号距离 | 3,475 | 0 |

输入限定为正交直边上的等截面圆柱，每条轨迹在两端各延长原长度的一半。5,443 个极坐标圆半径与圆柱半径的浮点表示不同。求交中 1,759 次曲面顺序与建面顺序相反。1,304 次有解，2,171 次无解。保留有符号零。测试驱动还独立检查反向输入、平移、过短的轴、不平行的轨迹、非有限输入以及域外参数。

原始轨迹端点和前后两站的 UV 仍由原版提供。本组记录了接入边界校正前的步进器。[完整实体回归](surface-pairs.md)中 3,848 件符合原有容差，152 件交线超差，其中 5 件质量属性也超差。上述 152 件的 304 张面及 196 次局部求解已在本组覆盖。详见[分支定位](mitres.md#分支定位)。现有步进器在同一批中修复 10 件。复验时保留全部 152 例的原版局部输入，再按[当前整件结果](mitre-boundary.md)检查本地实体。

## 复验耗时

同一台 macOS arm64 机器轮换执行顺序，测量启动 Python 到完成两个 Release 驱动及结果检查的墙钟时间，取七轮中位数。所有模式都实际运行串行和 TBB 构建，单个搜索在一个线程内完成。计时不含编译和原版整件采集。首次运行需要准备参考数据。

| 流程 | 中位耗时 | 工作范围 |
| --- | ---: | --- |
| 本轮优化前的文本回放 | 1.618 秒 | 解析原版面和搜索框，顺序运行两个程序，逐行比较结果，核对四份整件输出文件 |
| 从原始观测记录重新生成二进制数据 | 0.734 秒 | 额外重建并核对搜索框和初值，核对四份整件输出文件 |
| 复用已生成的二进制数据 | 0.171 秒 | 检查采集记录、生成器、整件输出文件和缓存摘要，重新运行两个程序 |
| 直接复验已固定的局部样本 | 0.115 秒 | 校验固定输入和期望值摘要，两个程序各自在本地逐位比较全部局部结果 |

固定样本复验比本轮首版文本流程快 14.1 倍。保留原始采集及整件输出文件检查时快 9.45 倍。两种加速都只针对测试流程。修改了完整倒圆、样本集或采集方式时，需重新运行原版与本地的整件对照。串行和 TBB 的退出泄漏检查均报告 0 字节泄漏。macOS 提示受保护进程的内存内容展示和保存受限。另用 Clang 21 的 ASan 与 UBSan 检查改动路径，结果摘要相同。

## 重现

先按[参考程序构建](README.md)和[整件复测](surface-pairs.md#复测)生成同一批输入和三份整件输出。第一条命令调用带只读观测的原库，第二条同时比较全部原始记录并生成本机可复用的二进制文件。

```bash
set -e
cd "$SUITE"
"$OUT/smlib-roll-trace" --mitres < "$OUT/pair-bodies.in" > "$OUT/roll-bodies.out" 2> "$OUT/rolls.trace"
python3 -B fillet-rolls.py --trace "$OUT/rolls.trace" --serial "$OUT/roll-serial" --tbb "$OUT/roll-tbb" \
    --reference-bodies "$OUT/smlib-operations.out" --observed-bodies "$OUT/roll-bodies.out" \
    --serial-bodies "$OUT/operation-serial.out" --tbb-bodies "$OUT/operation-tbb.out" \
    --cache "$OUT/rolls.bin" --output "$OUT/fillet-rolls.json"
```

单独改动局部算法后，可用下列命令重复执行固定样本。该命令校验仓库内已登记的输入、期望值摘要和记录数。任意一位不一致、截断或末尾多出数据都会失败。带检测的程序可用 `--sanitized` 一并执行。

```bash
python3 -B fillet-rolls.py --prepared "$OUT/rolls.bin" --serial "$OUT/roll-serial" \
    --tbb "$OUT/roll-tbb" --output "$OUT/roll-check.json"
```
