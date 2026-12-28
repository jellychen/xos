# SOLID-003 · 双距离圆角在 5000∶1 接触距离下返回 PRECISION

[几何引擎修复专项](SOLID-ISSUES.md) · [逐例数据](conic-audit.csv) · [复现程序](../../../../benchmark/sr3d/solid-audit.h)

**已通过 Sr3D 独立复测。** GeoN 修复后的 Release 静态库 SHA-256 为 `f223dd53c6242c5757d271245359f97ac8f0c8d31ff0c67c864d5e0ec0089dc0`。联合脚本中 0.001 和 0.002 均返回状态 0。主矩阵原生与编辑器各 672/672 通过，缩放 16/16 通过。以下为修复前记录，CSV 保留用于回归对照。

## 修复前现象

macOS arm64 Release，单位为 mm。40 mm 立方体任取一条边，输入 5 和 0.001，Sr3D 无法按指定尺寸生成双距离圆角。用 Solid 直接构造立方体也能复现，无需导入文件、视口或拖柄。没有观察到崩溃。

## 最小复现

在链接 Turbo Shape Solid 的 C++20 测试程序中运行。每次调用都从未修改的同一个方块开始。

```cpp
#include "solid/held/held-kernel.h"
#include "solid/blend/curvature-section.h"
#include <array>
#include <iostream>

namespace CAD = XOS::TS::Solid;

int main() {
    const auto box = CAD::Box(glm::dvec3(40.), glm::dvec3(-20.));
    const auto stock = CAD::HeldKernel::Hold(box);
    if (!stock) return 2;
    const auto picks = std::array{box.Shell().EdgePoint(0, .5).value()};
    for (double b : {.001, .002}) {
        const auto result = CAD::HeldKernel::FilletTwoDistances(*stock, picks, {5., b});
        const auto raw = CAD::Detail::CurvatureBlend(
            box, std::array{CAD::EdgeBlend{0, CAD::BlendKind::DISTANCES, 5., b}});
        std::cout << b << ' ' << result.has_value() << ' ' << int(raw.Status()) << '\n';
    }
}
```

也可直接运行[三项联合复现程序](solid-repro.cc)。上面的最小示例已临时保存为 case.cc，在仓库根目录只链接几何内核验证。使用本机已有 Release 静态库及依赖路径，命令如下。

```sh
clang++ -std=c++20 -Icomponents/turbo-shape -I. -I/opt/homebrew/opt/glm/include \
  -Ibuild/sr3d-sdk/absl/include case.cc build/macosx/arm64/release/libnerion-cad-kernel.a \
  -o /tmp/sr3d-conic-case
/tmp/sr3d-conic-case
```

实测输出三列依次是第二距离、公共接口是否有值、按边号调用的返回状态。

```text
0.001 0 7
0.002 1 0
```

公共接口返回空值，绕过拾取直接按边号调用时，[BodyStatus](../../../../components/turbo-shape/solid/topo/body.h) 为 7，即 PRECISION。对照组的状态为 0。两个输入均大于[接口](../../../../components/turbo-shape/solid/held/curvature-fillet.cc)的最小参数阈值，且两个接触点都在相邻面的有效范围内。

| 第一距离 | 第二距离 | 期望体积 mm³ | 当前结果 |
| ---: | ---: | ---: | --- |
| 5 | 0.001 | 63999.957079633 | 12 条边均失败 |
| 0.001 | 5 | 63999.957079633 | 12 条边均失败 |
| 5 | 0.002 | 63999.914159265 | 12 条边均通过 |
| 3 | 0.001 | 63999.974247780 | 12 条边均通过 |

解析基准为直角截面的四分之一椭圆。每条边单独计算，剩余体积为 40³ − 40ab(1 − π/4)，a 和 b 为两侧接触距离。未在 Plasticity 上逐例量测。现有采样不能确定失败的精确比例阈值。

## 复跑与验收

仓库根目录使用 Sr3D 的 Release 构建环境运行。审计在发现差异时预期返回非零。

```sh
xmake build sr3d_cad_tests
build/macosx/arm64/release/sr3d_cad_tests --conic-audit > /tmp/sr3d-conic-audit.csv
```

- 主矩阵使用 40 mm 立方体经 STEP 写入再读回，12 条边各跑 14 个尺寸和 4 种排列，共 672 次，含重复的等值对照。原生与 Sr3D 各 24 次失败，失败行一致。CSV 中 −1 表示没有结果，−2 表示未通过闭合或分件检查，最后一列为按边号调用的状态。
- 另用原生 Box 的第 0 条边，按 0.1、1、10、100 倍同步缩放方块与两个距离。每个倍率分别测原顺序、交换、翻转、翻转加交换。16 次均失败，输出在标准错误流，未计入主矩阵。这里检查的是公共接口返回值和按倍率三次方归一化的体积。
- 退出码 2 表示 Sr3D 有差异或测试不完整，1 表示仍有原生或缩放差异，0 表示全部通过。修复后要求主矩阵和缩放组差异均为 0，闭合流形，体积绝对误差小于 0.00001 mm³。应保留零、负数和过大尺寸的拒绝行为。常规 CAD 测试还会校验两侧互换后的质心、拖动回拉与工程重放。

## 建议排查位置

[CurvatureBlend 的 Block 分支](../../../../components/turbo-shape/solid/blend/curvature-blend.cc)生成接触点、端部曲线和圆角曲面，随后调用 [Body::FromPatches](../../../../components/turbo-shape/solid/topo/patch-shell.cc)。对该量级的方块，建议优先跟踪 [MeasurePatches](../../../../components/turbo-shape/solid/topo/patch-mass.cc) 的各面测量和误差检查。当前证据定位到了原生精度状态，尚未确定具体失败子步骤。

Sr3D 的拖动恢复会寻找最近有效的千分之一毫米刻度。在本例中，第一距离固定 5 mm，第二距离由 3 mm 往下拖时，0.002 mm 可用，0.001 mm 失败。精确输入保留失败提示，不能用放大后的尺寸冒充成功。不要把 0.002 mm 写成全局最小值，3 和 0.001 的对照组可以成功。
