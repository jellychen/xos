# 本地内核的连续性与版本

[查询接口](../../../components/turbo-shape/solid/held/held-kernel.h) · [等级定义](../../../components/turbo-shape/solid/held/capabilities.h) · [几何回归](../solid-capabilities.cc) · [原版对照](capabilities.py)

`HeldKernel::ContinuityLevels` 表示本地构造可接受的连续性要求。申请某等级前，先检查该项是否存在，再检查 `Builds`。当前只开放 8 个经过实算的选项，SolidCore 开放 29 个。其余 21 个都保留为缺口。单个模型仍需经过建模操作自身的输入、几何和流形检查。

```cpp
#include <solid/held/held-kernel.h>

using namespace XOS::TS::Solid;

constexpr auto levels = HeldKernel::ContinuityLevels(Construction::FILLET);
static_assert(levels && levels->Builds(Continuity::G1));
static_assert(!levels->Builds(Continuity::G2));
static_assert(HeldKernel::ContinuityLevels(Construction::BRIDGE)->Builds(Continuity::G3));
```

## 逐项核对

固定 SolidCraft 提交 `2e34587e1c246dbce92b509ae07a7022344798c8`。[HeldKernel 默认实现](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/held.rs#L941-L949) 委托给 `ContinuityLevels::default_for`，而 `LoopbackKernel` 选择 `crates/kernel-solidcore/src/continuity_order.rs` 中的 `solidcore_levels`。下表分别列出两者的实测结果。空白能力在本地返回 `std::nullopt`，不会暗中改用更低等级。

| 构造 | 默认实现 | SolidCore | 本地支持范围 |
| --- | --- | --- | --- |
| Patch | G0–G1 | G0–G4 | G0，平面闭环补面 |
| Bridge | G0–G1 | G0–G3 | G0–G3，平面支撑的开放直线边链，详见[桥接实测](bridge-results.md) |
| Network | G0–G1 | G0–G2 | 暂无 |
| Match | G1 | G1–G3 | 暂无 |
| BlendCurve | G1 | G1–G4 | 暂无 |
| Fillet | G1 | G1–G2 | G1，圆弧倒圆与支撑面 |
| FilletCorner | G1 | G1–G2 | G1，三条正交等半径倒圆形成的球面交角 |
| Extend | G1 | G1–G2 | 暂无 |
| LoftEnds | G0–G1 | G0–G3 | G0，放样首尾截面 |

`HeldKernel::Backend()` 返回 `turbo-shape`。本模块尚无单独版本号，`Version()` 返回空值，诊断信息可显示 `unknown`。SolidCraft 的默认后端接口和 Loopback 在这一项也返回空值。上游提交号只定位对照数据。

## 验证边界

- 对照脚本通过 Git 对象读取上游的枚举、等级查询和版本方法，抽取原方法体，用 Rust 编译独立驱动，逐个检查 9 类构造与 G0 至 G4 的 45 种组合。未构建完整的 SolidCraft 路由或用户界面。SMLib 没有对应这两个后端声明的入口。
- 串行 C++20 回归使用 128 组箱体尺寸、8 个角方向和 13 种半径。每组执行平面补面、首尾错位的放样、单边倒圆、三边交角，合计 512 个构造。另有 128 次过大半径拒绝，复查原实体仍通过完整检查。补面按开放片体验证拓扑、四条边及各边 33 处参数映射。放样检查两个端部的八条直边及闭合实体。
- 每组倒圆检查 8 条支撑接缝和 3 条球面交接弧，每条取 33 点。共 46,464 个站点，位置距离和有向单位法向量之差均小于 `1e-11`。其中 256 处球面极点的参数导数退化，使用已知球心和半径计算该点的法向，并在相邻规则采样点对照球面径向。
- 原版 NVIDIA USD BRep `3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5` 的 [SMLib 驱动](../solid-compare.cc) 接收相同的有理控制网、节点及 UV。接缝每侧的非平面支撑单独计数，共调用 `N_SrfDerivs` 一阶求值 59,136 次。位置、V 导数、U 导数的 532,224 个双精度值全部有限且逐位一致，含零的符号。两份原始字节流 SHA-256 均为 `c89e4ae885d0253f22e6d046bdc69a424f9b12fa12dd8e2cce16cf6fc1621795`。
- 逐位核对只覆盖这些构造的曲面求值。SMLib 自身如何生成完整实体、其他拓扑和半径组合、任意曲面上的高阶连续性均未由本项验证。采样通过也无法证明连续参数域每一点都满足约束。
- 测试驱动启用 UBSan 后通过本地回归，所链接的串行内核静态库为常规优化构建。当前环境的 ASan 在初始化时超时，只有标准输出的最小程序也停在相同位置。本轮没有取得 ASan 或内存泄漏检查结论。

## 复现

在仓库根目录准备与本次测试一致的串行本地静态库 `KERNEL`、GLM 头文件根目录 `GLM`、固定提交的 SolidCraft Git 仓库 `SOLIDCRAFT`、含 `inc` 的原版目录 `SMLIB` 和原版静态库 `SM_ARCHIVE`。使用 Python 3.10 以上及支持 2024 edition 的 rustc。以下命令只将测试程序和中间数据放入独立临时目录。

```sh
set -eu
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
bench=benchmark/turbo-shape
clang++ -std=c++20 -O3 -DNDEBUG -DGLM_ENABLE_EXPERIMENTAL -DTS_SERIAL=1 \
  -Icomponents/turbo-shape -isystem "$GLM" -Wall -Wextra -Werror \
  "$bench/solid-capabilities.cc" "$KERNEL" -o "$work/native"
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
  -I"$SMLIB/inc" -w "$bench/solid-compare.cc" "$SM_ARCHIVE" -o "$work/smlib"
python3 "$bench/solid/capabilities.py" "$SOLIDCRAFT" "$work/native" "$work/smlib"
```

只执行本地回归时，可直接无参运行 `"$work/native"`。程序输出的整数按位表示等级，最低位对应 G0，最高位对应 G4。
