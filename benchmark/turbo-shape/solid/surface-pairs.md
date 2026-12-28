# 曲面公共法线与有向距离

[公共接口](../../../components/turbo-shape/solid/query/surface-pair.h) · [原始对照程序](../solid-pair-compare.cc) · [复测脚本](surface-pairs.py) · [分组数据](results/release/surface-pairs.json) · [逐例误差和复现输入](results/release/surface-pair-differences.csv) · [完整倒圆](mitres.md)

本页记录公共法线接入前后的原始基线。后续[倒圆边界校正](mitre-boundary.md)已更新正式步进器，整件数据以该页的 8,000 件复验为准。

## 四种局部查询

同一个生成器构建 100,000 组曲面对，每组分别执行四种操作。输入覆盖平行平面、正交圆柱片、近重合曲面、二次和三次曲面、不同权重与受限搜索区域。用独立程序直接调用 NVIDIA USD BRep 固定提交 `3fd5b954` 的 `SmSurface::LocalSurfaceSolve`。每条记录包含有解标记。有解时逐位比较四个 UV 分量和距离，保留带符号零。另用 Bernstein 基函数从齐次控制点重新采样，检查参数范围、距离和方向，距离绝对误差须小于 1e-12。

| 操作 | 返回候选 | 无解 | 与原版不同 |
| --- | ---: | ---: | ---: |
| 公共法线 | 90,136 | 9,864 | 0 |
| 局部极小 | 96,149 | 3,851 | 0 |
| 局部极大 | 96,149 | 3,851 | 0 |
| 有向距离 | 71,273 | 28,727 | 0 |
| 合计 | 353,707 | 46,293 | 0 |

极小和极大沿用相同的法线方程和边界终止规则，只返回给定初值下的局部候选。有向查询多一个方向乘子，保留输入向量的长度。最初有 10 次近重合曲面的有向查询发生偏差。第 319787 号输入在两个边界点取得相同残差，按原版规则，仅当当前残差更差时恢复保存的候选。可用 `"$OUT/pair-serial" 1 319787` 单独复现。非法初值、空曲面、退化区间和无效方向由本地测试单独检查。

## 两个半径不同的倒圆面

对 4,000 个实体执行原版倒圆。在 `SmSurfaceIntersector::ComputePointValues` 调用公共法线之后，[只读观测程序](pair-capture.h)提取控制点、搜索域、初值以及圆柱和极坐标系。观测程序在临时副本中编译。对比未加观测的原版执行结果，全部 4,000 行实体输出保持一致。四个坐标分量与距离只出现在期望输出中。

- 保留原始解析坐标系时，3,475 次内部调用中 1,304 次有解，2,171 次无解。串行、TBB 和带检测的构建均与倒圆过程中原版实际返回值逐位一致。
- 单独把相同的六个控制点重建为普通 NURBS 时，独立的原版张量查询与本地也逐位一致，1,312 次有解，2,163 次无解。
- 两条原版路径之间有 1,260 次数值不同，42 次只在解析路径有解，50 次只在张量路径有解。原版 `SmCone::Evaluate` 保留张量导数，并由极角、半径和轴向距离计算位置。在圆弧端点容差内，独立重采样使用对应的精确端点。

完整倒圆采用 [原有判据](mitres.py)。有向面环、边的两侧使用、顶点对应和实体有效性全部通过。节点和控制点按 1e-9 绝对误差检查，面积和体积分别除以原版面积和体积计算相对误差，质心按最大分量绝对误差检查。整件输出与引入本次求解器前的构建逐字节一致。

| 实体批次 | 有向拓扑一致 | 满足全部比较阈值 | 控制点个数不同 | 同数量曲线超差 | 质量属性超差 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 前 2,000 件 | 2,000 | 1,925 | 41 | 34 | 0 |
| 后 2,000 件 | 2,000 | 1,923 | 44 | 33 | 5 |

后批质量属性超差的编号为 13270、13726、17710、18010 和 21130，已包含在交线超差集合中。两批最大体积相对误差为 2.614e-9，最大质心分量误差约为 3.337e-8。当前 [FilletMitre::Trace](../../../components/turbo-shape/solid/blend/fillet-mitre.cc) 仍使用原有简化的圆柱求交路径。下一项是从输入实体独立构造与原版一致的滚动曲面和极坐标系，再核对跟踪起点、裁剪和逐步推进。回放原版已建好的曲面只能验收局部求解。

[轨迹重建回归](fillet-rolls.md)进一步去掉了对原版控制网、两个坐标系和搜索框的输入依赖。它从两条接触线、球心线和求交步的前后两个 UV 点重算这些值。对照数据沿用这里的 4,000 件和 3,475 次内部求解。

## 性能和内存

在同一台 macOS arm64 机器轮换三种构建的执行顺序，每种各跑三轮，每轮 400,000 次。表中是每轮计时除以查询数后的中位数。计时仅覆盖求解，排除建面、检查和文本输出。单次查询在一个线程内完成，TBB 列用于验证开关兼容性。这次基线测量时端到端倒圆没有使用这项新查询，表中数据不代表整件加速。

| 构建 | 每次查询 | 相对原版 |
| --- | ---: | ---: |
| NVIDIA SMLib | 27.04 微秒 | 1.00 倍 |
| 本地串行 | 9.51 微秒 | 2.84 倍 |
| 本地启用 TBB | 11.30 微秒 | 2.39 倍 |

Apple Clang 21 的 ASan 与 UBSan 覆盖新增查询、圆柱位置、张量求值和测试驱动，其余路径链接普通串行静态库。40 万次生成查询和两种倒圆回放结果相同，未报告异常。macOS `leaks` 对串行构建 40 万次查询的退出检查为 0 字节泄漏。两种构建分别通过 `ts-solid-mitre-test 1000`，其中包含回滚和交换两条边的验证。

## 复测

依照[参考程序与本地构建](README.md)准备 `SUITE` 和 `OUT`。本地构建只依赖内核。下列观测与原版执行都使用同一固定版本的独立测试程序。

```bash
set -e
cd "$SUITE"
python3 -B - <<'PY' > "$OUT/pair-bodies.in"
import radii
for kind, source, _ in radii.cases(24000):
    if kind == "two_distinct":
        print(source)
PY
"$OUT/smlib-pair-trace" --mitres < "$OUT/pair-bodies.in" > "$OUT/observed.out" 2> "$OUT/pairs.trace"
for driver in smlib-operations operation-serial operation-tbb
do
    "$OUT/$driver" --mitres < "$OUT/pair-bodies.in" > "$OUT/$driver.out"
done
python3 -B surface-pairs.py --smlib "$OUT/smlib-pair" --serial "$OUT/pair-serial" \
    --tbb "$OUT/pair-tbb" --trace "$OUT/pairs.trace" \
    --reference-bodies "$OUT/smlib-operations.out" --observed-bodies "$OUT/observed.out" \
    --serial-bodies "$OUT/operation-serial.out" --tbb-bodies "$OUT/operation-tbb.out" \
    --differences "$OUT/surface-pair-differences.csv" --output "$OUT/surface-pairs.json"
```

差异表中 `input` 列是两端驱动接受的完整单行输入。下面单独复现质心偏差最大的第 13726 号实体。

```bash
python3 -B - <<'PY' > "$OUT/worst.in"
import csv, os
from pathlib import Path
with (Path(os.environ["OUT"]) / "surface-pair-differences.csv").open() as stream:
    print(next(r["input"] for r in csv.DictReader(stream) if r["case_id"] == "13726"))
PY
"$OUT/smlib-operations" --mitres < "$OUT/worst.in"
"$OUT/operation-serial" --mitres < "$OUT/worst.in"
```

通过 `--sanitized` 指定带内存和未定义行为检测的驱动程序，通过 `--before` 指定改动前的 4,000 行整件输出。仓库内报告包含这两项。独立的 3 至 5 元线性方程组对照见[矩阵回归](division.md)。
