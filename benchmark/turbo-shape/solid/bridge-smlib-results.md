# 等阶平面桥接的 NVIDIA 实测

固定 [NVIDIA USD BRep 3fd5b95 的 SmSurface::CreateBlendSurface](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmSurface.cpp#L15356-L15469)，在独立进程中生成原面。[原库驱动](bridge-smlib.cc)直接链接该版 SMLib。[本地驱动](bridge-local.cc)调用 `HeldKernel::BlendBetween`。两套驱动都从两个独立实体开始。产品不链接参考库。

## 适用条件

每侧拾取盒子顶面的一条直棱。两侧同阶，分别测 G1、G2、G3。两侧 crown 为 0，不传 align，显式传入两个起点作为 seam。给定间距、沿棱平移、竖向高差、两边长度和起点后独立构造箱体。水平间距大于高度差，确保本地按中点方向挑选出的支撑面都是顶面。每组输入为阶数、站数、间距轴、第一起点 xyz 和长度、第二起点 xyz 和长度。间距轴 0 代表 X，1 代表 Y。输入方向有 ±X、±Y，各有 8 种形状、6 种站数（5、11、17、21、53、101）、3 种阶数，共 576 件。

[原始驱动](bridge-smlib.cc)从真实顶面读取两个端点，沿递增坐标构造同一物理直棱的单位区间一次 B 样条，直接传给该顶面支持曲面的 `CreateBlendSurface`。不走面缝合或自动方向推断。两顶面实际测得的参数法向均为 +Z。令沿棱的单位方向为 T，顶面法向为 N，原库用 T × N 表示面向棱方向观察时的右侧。两个开关均按从第一条边到第二条边的横向导数方向选择。终边的导数仍沿 V 增加方向，因此与从终边往回看的离开方向相反。

| 跨越方向 | 两条边的 T | bOffToTheRight | bInFromTheLeft |
| --- | --- | --- | --- |
| +X | +Y | true | true |
| −X | +Y | false | false |
| +Y | +X | false | false |
| −Y | +X | true | true |

## 数值和计算顺序

- `SmDerivSurfDefinition` 保留默认切向比例 1 和无尖角设置。G1、G2、G3 依次使用 `SM_CT_NO_CURVATURE`、`SM_CT_G2_FROM_SURFACE`、`SM_CT_G3_FROM_SURFACE`。插值公差传 0，`m_lNumSamples` 传站数减 1。原库[在两端和区间内等参数采样](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmSurface.cpp#L3016-L3065)。
- 每一站取对应端点的连线，投影到各支撑平面并单位化，再按[原版变换](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmSurface.cpp#L3133-L3259)乘该连线的三维长度。投影保留沿棱位移。直线平面支撑的二、三阶目标导数为零。原版用[两端导数插值横截面](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmSurface.cpp#L3355-L3423)并[按导轨的最高次数蒙皮](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmSurface.cpp#L3503-L3546)。本组 U 沿棱、次数 1，V 横跨两棱、次数 3、5、7。两条边不等长时，站间的一阶导数为相邻站导数的线性插值。
- 第一条棱从 (10, 0, 3) 到 (10, 8, 3)，第二条从 (20, 0, 4) 到 (20, 8, 4)，17 站的 G2 案例在两个端面测得 dV 为 (10.04987562112089, 0, 0)。第二条棱沿 +Y 平移 4 后，在 U=0、V=0 测得 dV 为 (10.043010951179802, 4.0172043804719175, 0)。旧版两例 dV 分别为 (3.3499585403736276, 0, 0)、(3.6055512754639878, 0, 0)。差异来自旧版沿棱使用三次插值，切向长度取弦长的三分之一并消去了沿棱分量。

本地按原生 [ComputeParamDirection](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmSurface.cpp#L8744-L8781) 用支撑面两个参数导矢组装二阶 Gram 方程。原生 `GetSampleValues` 与 [smgu_DirectionalDerivs](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmGeomUtility.cpp#L6166-L6210) 分别单位化一次，舍去第二次会使本组的 174 件产生末位偏差。转换到三维后逐分量先乘弦长，再除以导矢长度。求解横截面后，按 [N_CrvRefineToKnotVector](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvAdv.cpp#L8770-L8880) 的一次曲线分支由高到低插结，将两侧边界控制点替换为各自细化后的直线控制点。最后按原有标准验证控制网的正则性。

## 平行直棱结果

[逐件结果](bridge-smlib-status.csv)列出旧路径和新路径，`directions` 记录两侧法向的 Z 分量与两个布尔开关。全部 576 件双侧求解成功，节点向量逐位一致。共比较 119,808 个控制点、46,656 个面内与边界位置，以及每阶 10,368 个边界导数。额外用投影公式独立验证原版的一阶导数和边界位置。每件比较完整控制网和 9 × 9 参数点，及两端在 9 个 U 位置的横向一至三阶导数。匹配要求次数和节点一致，控制点与位置的欧氏距离各不超过 1e−8，请求阶以内的各阶导数差不超过 1e−7。逐位一致要求所有节点、控制点、位置和三阶以内导数的 binary64 一致。

| 阶数 | 逐位一致 | 另在容差内 | 最大控制点差 | 最大位置差 | 最大一阶导数差 |
| --- | ---: | ---: | ---: | ---: | ---: |
| G1 | 192 | 0 | 0 | 0 | 0 |
| G2 | 192 | 0 | 0 | 0 | 0 |
| G3 | 192 | 0 | 0 | 0 | 0 |

所有二、三阶导数偏差也为零。[同一输入上的改动前后对照](bridge-smlib-projection.csv)中，`before` 是改动前的自动模式，`local` 是当前自动模式。自动模式逐位相同数由 32 提高至 576。原生参考驱动的默认输出、全部节点和控制网与改动前逐字节相同。[主表](bridge-smlib-status.csv) 的 `before` 仍为保留的 `BridgeMethod::STATIONS`，与原库的 576 件全部存在差异，最大位置偏差 3.209251，最大一阶导数偏差 17.88448。另将固定 [155 件站点模式回归](bridge-results.md) 与改动前本地程序比较，双方 145 个成功、10 个拒绝，16,408 个控制点及边界距离均零差。

## 斜交与倾斜支撑面

[新增 288 件](bridge-smlib-skew.csv)保留第一条 +Y 导轨，第二个盒子先绕世界 Z 轴旋转 −18°、0° 或 22°，再绕自身 +Y 轴转 −14°、0° 或 17°，去掉两个角度均为零的组合。每个方向有两组高差、侧移和轨长，覆盖 G1 至 G3 和原有六种站数。共比对 59,904 个控制点、23,328 个位置和每阶 5,184 个端点导数。两侧独立造箱，每次均从真实实体拾取直棱。额外用三维投影公式核对原生两条边的位置和一阶导数。

| 跨接阶数 | 两边独立造箱逐位一致 | 另在容差内 | 同一实际输入逐位一致 |
| --- | ---: | ---: | ---: |
| G1 | 42 | 54 | 96 |
| G2 | 44 | 52 | 96 |
| G3 | 46 | 50 | 96 |

独立造箱的 288 件均通过原标准。最大控制点差 2.843e−14，位置差 1.081e−14，横向一至三阶导数差分别为 2.930e−14、1.140e−13 和 2.274e−12。

`native_support` 和 `local_support` 分别记录两套箱体在求解前的第二条边起点、终点、面 U 和 V 导矢。独立造箱后，108 件端点和导矢均有差异，108 件仅导矢不同，其余 72 件相同。端点最大差 1.777e−15，导矢最大差 1.272e−16。案例 180 的第二条边终点 Y 值分别为 7.9902869819675129、7.990286981967512。原生按底面轴系构造并连接六个面，本地从顶面索引顶点构壳，`Frame` 会再次单位化面参数轴。

`local_*` 保留独立造箱对照。`replay_*` 单独核对桥接求解器，将本地造箱后、求解前的 12 个输入标量交给原生 `SmPlane::CreateCanonical` 和 `SmBSplineCurve::CreateLineSegment`，原生重新检查导矢并独立调用 `CreateBlendSurface`。第一条边仍取自原生实体。该组不传递任何桥接输出。相同输入的 288 件全部逐位相同。此结果只适用于上述采样和输入，独立造箱仍有 156 件末位差异。

测试未覆盖不同阶、非零 crown、显式 align、曲线边、多边链、自动 seam、切向需反射或非平面支撑的情况。输出是独立的开口曲面，未验证后续缝合成闭合实体。当前仍保留反向切向和不满足全局正则条件时的拒绝。

## 串行和 TBB 构建复核

使用最终的两份静态库分别链接本地驱动，未单独替换桥接对象文件。两种配置各运行 576 件平行组和 288 件倾斜组，并各对平行组重跑一次旧自动模式对照。两次构建产生的三份 CSV 分别与仓库文件逐字节一致。此处验证编译配置对结果的影响，未测量并行加速比。

| 产物 | SHA-256 |
| --- | --- |
| `total-serial.a` | `4b675ecccfef414ca35b503596530c9908284aa93ef9f10e6d0d8f43cb95974b` |
| `total-tbb.a` | `f00c0e71d4c706f623de47effd25bc4011913f2fa4f3176a1ce831a6c0d93d7e` |
| `bridge-smlib-status.csv` | `3ae140c1618c9ad79b4260f099532d5137b74b57819b767c0e4d83679f137f7a` |
| `bridge-smlib-skew.csv` | `1dff2870ee044e431fd863cf6fb82b702cdc069e66ad36b9aaad4cb739478ee6` |
| `bridge-smlib-projection.csv` | `df2f134b1ae7b1e98867a7ba7a56952de4c9e0fb368599ee068967fd4bfa9022` |

## 复验

从仓库根运行。设置 `SMLIB` 为固定版 `source/SMLib` 目录，`SM_ARCHIVE` 为其静态库，`GLM` 为 glm 的包含目录，`KERNEL` 和 `KERNEL_TBB` 分别为串行与 TBB 静态库，`COMMON` 为同一构建的 `libcommon.a`，`TBB` 为 oneTBB 安装根目录。若保留了修改前的本地驱动，可将 `OLD_LOCAL` 指向该驱动以复核第三份表。

```sh
work=$(mktemp -d)
b=benchmark/turbo-shape/solid
s=components/turbo-shape
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -I "$SMLIB/inc" \
  "$b/bridge-smlib.cc" "$SM_ARCHIVE" -o "$work/native"
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DGLM_ENABLE_EXPERIMENTAL \
  -DTS_SERIAL=1 -DEIGEN_DONT_PARALLELIZE=1 \
  -I "$s" -isystem "$GLM" "$b/bridge-local.cc" \
  "$KERNEL" -lz -o "$work/serial"
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DGLM_ENABLE_EXPERIMENTAL \
  -I "$s" -isystem "$GLM" -isystem "$TBB/include" "$b/bridge-local.cc" \
  "$KERNEL_TBB" "$COMMON" -lz -L"$TBB/lib" -Wl,-rpath,"$TBB/lib" \
  -ltbb -ltbbmalloc -ltbbmalloc_proxy -o "$work/tbb"
set -e
for mode in serial tbb; do
  python3 -B "$b/bridge-smlib-check.py" "$work/$mode" --smlib "$work/native" \
    --stations --exact --csv "$work/$mode-status.csv"
  python3 -B "$b/bridge-smlib-check.py" "$work/$mode" --smlib "$work/native" \
    --skew --exact --csv "$work/$mode-skew.csv"
  cmp "$work/$mode-status.csv" "$b/bridge-smlib-status.csv"
  cmp "$work/$mode-skew.csv" "$b/bridge-smlib-skew.csv"
  if [ -n "${OLD_LOCAL:-}" ]; then
    python3 -B "$b/bridge-smlib-check.py" "$work/$mode" --smlib "$work/native" \
      --before "$OLD_LOCAL" --exact --csv "$work/$mode-projection.csv"
    cmp "$work/$mode-projection.csv" "$b/bridge-smlib-projection.csv"
  fi
done
```

`--stations` 增加保留路径的独立对照。已有旧二进制时可用 `--before 旧二进制` 替代。两份驱动均可传 `--net`，逐行输出 U、V 完整节点及每个 U 站上全部 V 控制点。输入流 SHA-256 为 `64c81fde19c909b65ef5d88c63d35277039366097cfc8a3c64e0472564c0a8f1`。

`--exact` 要求同一实际输入逐位一致，且保留独立造箱的全部容差验证。`--skew` 启用斜交组，行末增加第二个盒子 U、V 两个单位方向。斜交输入流 SHA-256 为 `872a44f174ef4b458615f17add9edf02a8046a7db10d4530b536654dfc5e85fe`。
