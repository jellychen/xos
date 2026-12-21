# SMLib 曲面等参数线对照

[原始分支](../../../components/turbo-shape/solid/surface/surface.cc)以 [N_SrfExtractIsoCrv](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfTool.cpp#L1173) 为准。固定 U 对应原版的 NL_VDIR，固定 V 对应 NL_UDIR。内部求出 [区间与重数](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L1597)，对同一截面预先保存所有插入系数。每条控制线按相同顺序用 [N_Combine2CPts](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_Math.cpp#L61) 的齐次公式更新，保留自由方向的节点。暂存区最多 136 对系数和 17 个控制点。测试涵盖完整三维坐标和显式正权重，未覆盖原版缺失维度标志。

[生成脚本](smlib-iso.py)和[双端适配程序](../solid-compare.cc)对 2,048 个张量面分别沿 U、V 取 8 个截面。包含两个精确端点、单节点、重复节点、断开节点、相邻可表示浮点参数和随机内部参数，次数从 1 到 16。通过独立 Cox–de Boor 递推在固定方向计算每个齐次分量，误差为绝对差除以期望分量绝对值和 1 的较大者，阈值 1e-10。

| [记录](results/release/smlib-iso.json) | 调用 | 修正前与原版不同 | 修正后不同 | 原版拒绝 | 原始形状超限 | 建模检查通过 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 夹持端点 | 7,790 | 0 | 0 | 0 | 0 | 7,790 |
| 固定 U 的内部参数 | 12,288 | 10,948 | 0 | 512 | 0 | 11,776 |
| 固定 V 的内部参数 | 12,288 | 10,917 | 0 | 512 | 0 | 11,776 |
| 非夹持端点 | 402 | 402 | 0 | 0 | 402 | 0 |
| 合计 | 32,768 | 22,267 | 0 | 1,024 | 402 | 31,342 |

旧实现直接加权求和，内部断开处给出单侧结果。改用原版插入顺序后，原始状态、自由方向节点和 554,869 个控制点全部逐字节一致。内部最大归一化误差 1.73e-14。非夹持端点处原版直接复制第一或最后一条控制线，在这批样本上与独立求值的最大归一化误差约 6.47。

`IsoCurveChecked` 先检查固定方向的参数范围和端点支撑，再检查返回曲线的权重和投影有限性。实体建模的 16 处调用使用该入口。测试逐条确认它拒绝了上表的断开处和不受支撑的端点，其余样本的返回内容与原始流一致。该检查无法证明实体闭合或无自交。

[独立扩大集](results/release/smlib-iso-large.json)使用另一种子生成 8,192 个张量面。131,072 次调用中，旧版有 89,346 次不同，现版的原始输出全部一致，涉及 2,211,135 个控制点。原版和现版共同拒绝 4,096 次，额外验收拦下 1,618 个非夹持端点，放行 125,358 次。内部最大归一化误差 2.20e-14 以内。

主集在串行、oneTBB、ASan/UBSan 下的原始输出及检查结果逐字节相同。macOS leaks 分别运行两条路径，两个测试进程均报告 0 泄漏。扩大集只测串行。附加 `--count 8192 --seed 67307` 可复现扩大集。

按[构建步骤](README.md#复现)准备两个独立的程序。执行下列命令可重算现版数据。可选参数 `--before` 接收修正前、已带 iso 测试入口的二进制程序。脚本在发现上述 402 个原版形状问题时写出报告并返回 1。

```bash
python3 -B "$SUITE/smlib-iso.py" "$OUT/serial" "$OUT/smlib" "$OUT/smlib-iso.json"
```
