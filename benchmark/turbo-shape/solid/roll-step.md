# 双半径倒圆的法平面求交

[求解入口](../../../components/turbo-shape/solid/blend/roll-step.h) · [原版记录](roll-step-capture.h) · [本地驱动](../solid-roll-step.cc) · [脚本](roll-step.py) · [结果](results/release/roll-step.json) · [耗时](results/release/roll-step-time.json)

在 NVIDIA USD BRep `3fd5b954` 的 `SmSurface::LocalSurfaceIntersect` 内记录指定法向的四变量求解。以 4,000 件原始实体为输入，带观测的 SMLib 与未经插桩的 SMLib 返回完全相同的实体记录。

本地由每张圆柱面的三条线段重建 8,000 张面，输入包括原版步进器传入的两对预测 UV、法向、容差、锚点和面顺序。共 90,135 次调用的两张面顺序与建面顺序相反。原版求解的返回参数仅用于比较。串行、TBB 和 ASan 与 UBSan 联合插桩的状态及所有成功时的 UV 按二进制比较，包含带符号零。

| 平面经过的位置 | 有解 | 未找到解 |
| --- | ---: | ---: |
| 两个预测点的中点 | 166,980 | 56 |
| 第一张面的预测点 | 1,912 | 7,801 |
| 第二张面的预测点 | 57 | 196 |
| 合计 | 168,949 | 8,053 |

全部 177,002 次调用在上述字段上逐位一致。无解时不读未定义参数。未覆盖无指定法向的调用。边界解选择、[二次校正](roll-correction.md)和[整件倒圆](mitre-boundary.md)另行核对。

## 重放性能

macOS arm64 上交替执行五轮，每轮对串行和 TBB 两个程序各回放全部记录。完整模式读取原始文本，核对两份原版实体文件，逐字节比较两套输出。复验模式只读取上次全量通过后保存的 14,081,146 字节二进制预测输入，先查输入摘要，再按完整圆柱面对分批，按原序拼接并核对全部输出摘要。分批边界不会切断一对圆柱的输入。测试进程可用 `-j` 控制，与内核的编译开关独立。

单进程完整回放中位数为 1.747 秒，允许最多 10 个并发进程的固定输入回放为 0.253 秒，约 **6.91 倍**。计时包含脚本、进程启动、计算和比对。两种方式均不含采集 SMLib 轨迹的时间。该比值只适用于已有固定参考数据的重复验证。整件建模速度另测。

## 复测

按[构建说明](README.md)和[校正输入生成命令](roll-correction.md#复测)准备原版程序、`pair-bodies.in` 及 `smlib-operations.out`。在本目录运行下列命令。

```bash
"$OUT/smlib-roll-step" --mitres < "$OUT/pair-bodies.in" \
    > "$OUT/step.out" 2> "$OUT/step.trace"
python3 -B roll-step.py --trace "$OUT/step.trace" \
    --observed-bodies "$OUT/step.out" --reference-bodies "$OUT/smlib-operations.out" \
    --serial "$OUT/roll-step-serial" --tbb "$OUT/roll-step-tbb" \
    --save-inputs "$OUT/step.bin" --output "$OUT/roll-step.json"
python3 -B roll-step.py --prepared "$OUT/step.bin" -j 10 \
    --serial "$OUT/roll-step-serial" --tbb "$OUT/roll-step-tbb" \
    --output "$OUT/roll-step-repeat.json"
```

追加 `--sanitized` 可核对插桩构建。二进制数据使用本机字节序。变更参考版本或样本后需重新采集并复核，未经完整对照的输入无法通过复验模式的摘要检查。
