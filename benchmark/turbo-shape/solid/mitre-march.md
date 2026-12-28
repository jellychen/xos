# 从箱体开始复核双半径倒圆

[导轨](rail-seeds.md) · [空间交线](../../../components/turbo-shape/solid/blend/roll-trace.cc) · [切点](../../../components/turbo-shape/solid/blend/roll-tangency.cc) · [逐件比较](mitre-boundary.py) · [固定组报告](results/release/mitre-march.json)

## 验收范围

使用固定的 NVIDIA USD BRep `3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5`。两端分别从箱体尺寸、拾取点和半径建模。整件测试调用未插桩的 SMLib。产品不链接原库，不读取原版导轨、交点、步长或判定结果。

限定最小角在原点的正向轴对齐长方体及两条相邻正交棱，两端自由，半径不等。按原始选边顺序建立支撑面和导轨，再按大、小半径顺序求初始交点、裁剪预测步长、迭代校正。步长放大失败后回除并重算。两圆柱相切时沿主曲率方向确定极限切线，再把末站接到共用拓扑点。保留其他坐标系的原局部算法。边界生成线的双根、单调末段和相切二次曲线使用正交圆柱专用计算，未验证一般曲面算法逐分支等价。

每件要求 12 个顶点、18 条边和 8 个有向面环，验证两侧边的使用方向和顶点一一对应关系。重复使用[既有阈值](mitres.py)，完整比较三次样条的阶次、节点、齐次控制点和方向。顶点和交线用绝对距离，面积和体积用相对误差，重心用分量绝对误差，阈值均为 1e-9。另核对 65 个曲线采样和 65 个弦向截面。未检查每张面的全局自交。

| 组别 | 编辑次数 | 整件符合上述阈值 | 交线逐位相同 | 控制点最大距离 |
| --- | ---: | ---: | ---: | ---: |
| 固定第一组 | 4,000 | 4,000 | 4 | 2.917e-12 |
| 固定第二组 | 4,000 | 4,000 | 7 | 2.721e-12 |
| [连续尺寸和半径](results/release/mitre-march-continuous.json) | 480 | 480 | 0 | 2.575e-12 |
| [23 个历史样例的 48 种朝向](results/release/mitre-march-orientations.json) | 1,104 | 1,104 | 1 | 1.095e-12 |
| [5,008 个箱体各两种选边顺序](results/release/mitre-march-orders.json) | 10,016 | 10,016 | 11 | 2.392e-12 |

各组可能共用输入，不将编辑次数视为独立几何体数。原版与本地之间采用容差判据。串行和 oneTBB 两套本地构建在各组中逐字节相同。前两组及连续组另有全量 ASan 加 UBSan 构建逐字节复核，且对比了 `FilletEach` 和 `FilletRadii` 的两套 Release 输出。

[上次 8,000 件](mitre-boundary.md)有 158 件控制点数不同，135 件同数量但交线超差，合计 293 件，其中 12 件质量属性也超差。此次复跑原版、新旧内核并核验两组输入、原版输出和旧版输出摘要，分别修复 142 和 151 件，无新增超差。固定组最大体积相对误差 2.663e-12，最大重心分量误差 3.820e-11。8,000 行质量属性均存在浮点差别。

## 分面与顺序

[分面报告](results/release/mitre-march-charts.json)沿用先前的 2,000 件几何体。4,000 张倒圆面的有理控制网和参数范围、样条节点及 UV 控制点均在阈值内。UV 最大分量差为 3.375e-11。26 个积分量按绝对差除以 max(1, 原版值绝对值) 比较。前 17 列全部符合阈值，最后 9 列的体积二阶矩、混合矩及惯性矩有 408 张面超差，最大归一化误差 3.103e-8。3,592 张面的全部字段符合阈值。报告中的 `failed` 保留面号和原始用例号。

[内核压力测试](../solid-mitre-test.cc)在串行和 oneTBB 下各完成 10,000 组，含轴向箱体和旋转平移后的实体，并核对渲染网格、失败隔离、取消和撤销重做。其中 5,008 个轴向箱体在原版上按两种顺序各算一次。17 对的原版体积差超过 1e-9，测试固定这 17 对的两份原版体积，检查各自相对误差、差值方向和有符号差值。差值残差限为 max(1e-9, 原体积的 1e-13)。其他输入继续检查两次结果绝对体积差小于 1e-9。反向选择不能用来代替各自的原版对照。

全量 ASan 加 UBSan 构建另外完成 512 组压力测试和 223,029 次独立常规步进核对。macOS `leaks --atExit` 检查 96 组串行倒圆压力测试，进程退出时报告 0 字节泄漏。该检测仅覆盖这次进程执行。

## 时间

[五轮实测](results/release/mitre-march-time.json)在同一台 macOS arm64 上交替运行修改前后的串行 Release 构建。固定组前 1,000 件，每轮核对各自输出。使用 `solid-operation-compare.cc` 内的 `operation_ns`，不含文本导出和 Python 比较。每件中位耗时从 1.895 毫秒到 1.818 毫秒，约 1.04 倍。样本和测量范围有限，未证明十倍加速。

## 复测

按[构建说明](README.md)设置 `OUT`，准备未插桩原版和本地程序。在本目录按[固定输入生成方法](mitre-boundary.md)生成 `boundary.in`。下列命令将结果写到临时输出目录。保留前版程序输出时，可在固定组比较追加 `--before` 及其路径和 `--baseline results/release/mitre-boundary.json`。全量插桩构建可另跑相同的 `--mitres` 并追加 `--sanitized` 及其输出路径。

```bash
set -e
python3 -B -c 'import runpy,sys;sys.stdout.buffer.write(runpy.run_path("rail-seeds.py")["continuous_stock"]())' > "$OUT/continuous.in"
"$OUT/mitre-test-serial" --orders > "$OUT/orders.in"
for name in boundary continuous orders
do
    flags=()
    if [ "$name" != boundary ]; then flags+=("--$name" "$OUT/$name.in"); fi
    for exe in smlib-operations operation-serial operation-tbb
    do
        "$OUT/$exe" --mitres < "$OUT/$name.in" > "$OUT/$exe.$name"
    done
    if [ "$name" != orders ]; then
        for mode in serial tbb
        do
            "$OUT/operation-$mode" --mitres-each < "$OUT/$name.in" > "$OUT/$mode.$name.each"
            flags+=("--each-$mode" "$OUT/$mode.$name.each")
        done
    fi
    python3 -B mitre-boundary.py -j 4 "${flags[@]}" --reference "$OUT/smlib-operations.$name" \
        --serial "$OUT/operation-serial.$name" --tbb "$OUT/operation-tbb.$name" \
        --output "$OUT/$name.json" --differences "$OUT/$name.csv"
done
for group in charts orientations
do
    python3 -B "mitre-$group.py" "$OUT/smlib-operations" "$OUT/operation-serial" \
        "$OUT/operation-tbb" "$OUT/mitre-march-$group.json" --jobs 4
done
```
