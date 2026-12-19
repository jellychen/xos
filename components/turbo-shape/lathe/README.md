# 曲线、软管与旋转体

[Tube](tube.h) 直接生成带共享顶点的 Soup。只需启用 base、tessellation、soup 和 lathe。角度使用弧度，长度使用模型单位。构建仅在调用期间读取点和截面数组，失败返回空指针。

```cpp
#include <lathe/tube.h>
#include <array>

using namespace XOS::TS::Lathe;

const std::array path{
    glm::vec3(0, 0, 0),
    glm::vec3(0, 0, 2),
    glm::vec3(1, 0, 4)
};
auto solid = Tube::Build(path, .2f);

TubeOptions options;
options.rounding_ = {1, .5f};
options.round_segments_ = 8;
options.inner_ratio_ = .65f;
auto pipe = Tube::Build(path, .2f, options);
```

## 端面和倒圆

- `cap_start_` 和 `cap_end_` 分别封住两个端口。未封口的结果保留简单边界环。
- `rounding_` 的两个分量分别控制首尾端口。0 为平盖，介于 0 和 1 时保留中央平面，1 生成完整圆头或连续的圆唇。`round_segments_` 控制每个四分之一圆弧的段数。
- 倒圆沿局部切线向外延伸。实心圆截面的伸长量等于端点半径乘以倒圆比例。带孔截面等于壁厚的一半乘以该比例。自定义截面按同一径向比例缩放。
- `inner_ratio_` 为内外半径比，取值区间为 [0, 1)。正值生成内壁。关闭 `hole_start_` 或 `hole_end_` 会将内壁底面向内缩一个采样区间。手工指定分段时需为内壁至少保留一个完整区间。
- `closed_` 焊接路径首尾，不重复输入起点。闭环忽略端盖，要求首尾变形连续。闭环旋转总量须为整圈。

## 曲线编辑与网格密度

| 操作 | 开发接口与约束 |
| --- | --- |
| 自由绘制 | `Tube::Stroke(samples, radius, tolerance)` 在三维折线上按模型距离简化，返回可编辑的控制点。容差约束简化后的折线 |
| 贴面 | `Tube::Snap(controls, project, offset)` 的回调负责射线或最近点查询，写入命中点及法线。偏移以局部半径为单位。任一投影失败则保留所有原控制点 |
| 路径 | `spline_` 可选 Catmull–Rom、B 样条、贝塞尔、折线。贝塞尔控制柄使用相对控制点的偏移 |
| 管径和旋转 | `TubePoint` 支持逐点半径、倾角、截面。`end_scale_` 和 `twist_` 控制整体渐变。弯曲时使用最小旋转标架，闭环沿弧长校正接缝 |
| 截面 | `sides_` 指定圆截面边数。`profile_` 使用绕原点逆时针且每对相邻向量叉积为正的单圈轮廓，大小决定边数。逐点截面和 `end_profile_` 需同样的顶点数量与对应关系 |
| 螺旋 | `spiral_offset_`、`spiral_angle_`、`spiral_phase_`、`spiral_scale_` 设置偏移距离、累计转角、起始相位和终点缩放 |
| 纵向密度 | `divisions_ = 0` 根据外侧截面边长估计近似方形的四边面。变径时按半径调整间距。正值指定路径总分段数，至少为控制点间隔数 |
| 纹理 | `uv_` 默认打开。管壁沿径向周长分段与路径弧长展开，角点 UV 独立跨缝。端面平面投影，纹理岛可能重叠 |
| 网格发布 | `max_faces_` 默认 400 万。拒绝索引越界、无定义标架、退化环和非相邻三角形接触。并行开关 `--turbo_shape_threads=n` 可禁用并行 |

原 [Performer::Do](performer.h) 继续处理二维剖面绕轴旋转。软管沿三维路径扫掠，两套入口独立。

## 对照范围

对照 [Nomad Tube](https://nomadsculpt.com/manual/tools) 和 [Blender 曲线几何](https://docs.blender.org/manual/en/5.4/modeling/curves/properties/geometry.html) 的建模参数。屏幕锁定、实例同步、预设管理、交互操纵器和多分辨率编辑仍需上层工具接入。当前有[解析体积和拓扑回归](../../../benchmark/turbo-shape/tube-test.cc)，尚缺同一笔迹的 Nomad 导出样本。
