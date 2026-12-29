# Font

用可信的字体文件或内存数据，把一行 UTF-8 文本转换成贝塞尔轮廓、平面三角面或封闭实体。
模块独立构建，使用 C++20。xmake 负责引入 stb_truetype 和 Clipper2，公开头文件只需要标准库。

## 直接使用

在 xmake 目标中加入 `add_deps("font")`，包含 `components/font/pipeline.h`。

```cpp
#include "components/font/pipeline.h"

using namespace XOS::Font;

FontHandle font = Face::FromFile(path, 0);
if (font) {
    auto mesh = font->GetMesh("B8");
    if (mesh) {
        Draw(mesh->positions_, mesh->triangles_);
    }
}
```

`path` 是本机文件路径，`Draw` 代表调用方的网格消费接口。内存入口为
`Face::FromMemory(bytes, index)`，其中 `bytes` 是完整文件的 `std::span<const std::uint8_t>`。
返回后可以释放原始内存。文件路径不能包含内嵌 NUL。集合索引从 0 开始。支持 TrueType 和 stb_truetype 能读取的 CFF 轮廓。
解析器对嵌套字体数据的检查有限，请勿传入不可信文件。

默认字号为 12 个模型单位，生成总厚度 1 的直壁实体。默认按轮廓高度自动控制弦误差，单条贝塞尔最多 16 段。
直接调用和 `Pipeline` 使用相同默认值。只需要平面时调用 `SetExtrusion(false)`。

## 测量单行文本

`font->GetTextAdvance("AV ", 24)` 返回 `std::optional<double>`，表示绘制完这行字后笔尖沿基线前进的距离。它和 `GetOutline` 共用字宽与字偶距计算，包含末尾空格，无需生成轮廓或网格。该距离可用于定位下一段文字，可见轮廓可能伸出这段范围。空文本返回 0，缺字、非法 UTF-8、无效字号或结果溢出时返回 `std::nullopt`。

## 交互编辑

```cpp
Pipeline text(font, "字体 B8", 24);
text.SetTolerance(0.02).SetMaxCurveSegments(16);

auto outline = text.GetOutline();
auto face    = text.SetExtrusion(false).GetMesh();
auto solid   = text.SetExtrusion(true, 3).GetMesh();
auto chamfer = text.SetBevel(Bevel::CHAMFER, 0.4).GetMesh();
auto fillet  = text.SetBevel(Bevel::ROUND, 0.4).GetMesh();
```

所有设置都延迟到取结果时生效。字体句柄、曲线和网格快照可跨线程只读共享。
每个编辑线程使用自己的 `Pipeline`。已经返回的快照在后续修改后仍然有效。

| 设置 | 行为 |
| --- | --- |
| `SetFont(font)`、`SetText(text)`、`SetSize(size)` | 更换输入。字号表示一个 em 对应的模型长度，坐标以基线为原点，Y 向上 |
| `SetTolerance(0.02)` | 根据模型空间弦误差目标选择曲线和自动倒圆段数。0 使用轮廓相对基线的最大绝对高度除以 1024 |
| `SetCurvatureThreshold(0.12)` | 按子段控制多边形的累计绝对转角细分，单位为弧度。优先拆分转角最大的子段，拐点两侧不会相互抵消 |
| `SetCurveSegments(8)` | 固定每段贝塞尔的弦数，0 恢复按弦误差采样 |
| `SetMaxCurveSegments(16)` | 限制每个二次或三次曲线段的弦数，范围 1 到 16，超出上限时按 16 处理。直线始终直接连接端点 |
| `SetCornerRadius(0.12)` | 平面轮廓先内缩再外扩，圆化凸角。默认 0 保留原始轮廓 |
| `SetExtrusion(false)`、`SetExtrusion(true)` | 切换平面和实体，保留上次设置的厚度和倒边 |
| `SetExtrusion(true, 3)` | 总厚度 3，包括两侧倒边。上下端盖分别位于 Z 为正负 1.5 的平面 |
| `SetBevel(Bevel::ROUND)`、`SetBevel(Bevel::CHAMFER)` | 自动使用总厚度的六分之一作为半径，修改厚度时同步更新 |
| `SetBevel(Bevel::ROUND, 0.4, 6)` | 两侧各用 6 段近似四分之一圆。省略段数时按弦高计算，自动范围 2 到 256 |
| `SetBevel(Bevel::CHAMFER, 0.4)`、`SetBevel(Bevel::NONE)` | 切换单段倒角或直壁 |

弦误差、转角阈值、固定段数三种曲线采样方式以最后设置的为准。每段硬上限优先于误差和转角目标。
转角衡量该子段的方向变化，缩放字号不会改变它。弦误差是采样目标，不是对偏移、量化和修复后的整体形状作出的误差保证。
只调整厚度或倒边时复用曲线和已验证的二维剖分。重复读取未修改的网格只返回同一份快照。

## 几何约定

- 曲线使用绝对坐标。每条 `MOVE` 开始新轮廓，遇下一条 `MOVE` 或到达末尾时隐式闭合。
  `Extrude(outline, options)` 可直接使用编辑后的曲线。文本按输入顺序进行单行水平排布，包含字宽和字偶距，不执行复杂文字整形或字体回退。
- 平面输出是朝正 Z 的有边界三角面。实体输出是一份共享索引的水密网格，可含多个分离的闭壳。
  `positions_` 存储双精度 XYZ，`triangles_` 是从零开始的索引三元组，从外部看按逆时针排列。
- 非零绕数并集消除重叠填充。端盖只使用边界点，逐顶点检查三角扇。沿简单轮廓连接同索引环，直壁每条边只用两个三角形。
  两侧倒边和端盖各自在 XY 投影中保持严格同向，结合单覆盖边界排除折叠与自交。这个判定仅适用于模块构造的分层实体。
- 端盖剖分未通过校验时，在整数网格上旋转 90 度重试，保留原始边界坐标。点接触仍无法消除时尝试微量偏移。
  大量轮廓按 X 方向的空隙分组，孔洞和外环一起处理。各组使用同一平面圆角半径，合并后再次校验。
- 过大的平面圆角会自动缩小。倒边高度最多为挤出厚度的一半。薄笔画优先局部减小水平内缩量，
  必要时减小整段的水平内缩上限。高度和段数保持不变，仍无法通过检查时可退回直壁。检查 `corner_radius_`、`rim_depth_`、`rim_segments_` 可知实际采用的平面半径、倒边高度和段数。
- 缺字、非法文本、无填充面积、非法参数或无法通过几何校验时，不返回无效网格。
  字体和流水线接口以空指针表示无结果，直接取值的接口以 `std::nullopt` 表示无结果。

## 验证

在仓库根目录执行以下命令。第二条命令仅加载字体模块的构建入口。

```sh
python3 benchmark/run-clean.py --font_only=y -y
python3 benchmark/run-clean.py -P components/font -y -- xmake test -P components/font
python3 benchmark/run-clean.py --font_only=y -y -- xmake run font_performance /path/to/font.ttf "B8"
python3 benchmark/run-clean.py --font_only=y -y -- xmake run font_performance /path/to/font.ttf "AB8" --stress
```

冒烟测试独立检查每个顶点的邻域、共边方向、三角形面积、重复点和有向体积，并以分离轴测试检查不共享顶点的三角形是否相交。该检测只在测试中运行。
性能测试分别测量初次生成、修改倒边、重复读取。压力测试逐字检查是否生成了实体并保留两种圆角。

## 十倍压力测试

```sh
python3 benchmark/run-clean.py --font_only=y -m release -y -- python3 benchmark/font/stress.py
```

默认运行基础冒烟测试、30 个长文本实体、418,980 个逐字实体。可用 `--scope runs` 或 `--scope glyphs` 单独运行一项，
用 `--jobs 4` 控制并发度。默认中文字体来自 macOS，其他环境可用 `--cjk` 指定一个或多个本地字体。
[测试矩阵及复现方法](../../benchmark/font/README.md)列出了字体、参数和判定标准。
