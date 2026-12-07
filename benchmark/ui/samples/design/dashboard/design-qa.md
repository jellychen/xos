# Themesberg Overview 设计稿验收

参考为 Themesberg《Figma Admin Dashboard (Free Version) v1.0.0》的 Overview 画板。原始 `.fig` 中画板标识为 `3:3111`，客户区为 1600 × 1760。此目录的 [reference.png](reference.png) 是作者放入同一个 `.fig` 封面的 Overview 原尺寸图层。它保留了销售菜单展开和图表提示的初始状态。 [原始画板](https://www.figma.com/file/302GJH45U1PrjA0ifcVVl1/Figma-Admin-Dashboard-Free-Version-v1.0.0?node-id=3%3A3111) · [发行源码](https://github.com/themesberg/figma-admin-dashboard-template/tree/v1.0.0)

界面和样式分别位于 [layout.xml](layout.xml) 与 [theme.xml](theme.xml)。表格、搜索框、状态徽标、卡片、图表轴文字和侧栏使用独立的组件节点。图标和走势来自原文件的矢量图层，头像从原文件提取并缩小至 128 × 128。应用加载随设计稿发布的四种 Inter 字重。版权和许可见 [Themesberg MIT](LICENSE-Themesberg.md) 与 [Inter OFL](assets/OFL-Inter.txt)。

## 复跑

```sh
xmake build ui_design_preview
xmake run ui_design_preview --dashboard
xmake run ui_design_preview --dashboard --smoke
xmake run ui_design_preview --dashboard --size 1600 1760 \
  --png /tmp/overview.png \
  --compare benchmark/ui/samples/design/dashboard/reference.png /tmp/overview-diff.png \
  --tolerance 8
xmake run ui_design_preview --dashboard --size 1080 720 --scale 2 --png /tmp/overview-compact.png
```

测试可以通过 `benchmark/run-clean.py` 在临时构建目录执行。像素对照以相同逻辑尺寸、1× 和预乘 sRGB 进行。超差区域会在差异图中标出。1080 × 720 是附加的桌面缩放场景，2× 输出为 2160 × 1440。

## 结果

- 首轮对照发现矢量曲线缩放重复、两栏宽度偏离和侧栏间距偏差。修正了 SVG 坐标、两栏的 Yoga 约束和侧栏间距。窄窗口的提示卡原先会盖住曲线的一段，调整后能完整显示曲线。
- 最近一轮校正了图表数轴的文字基线和曲线的横向位置。macOS 离屏对照在 2,816,000 像素中有 64,947 个超出 8/255 的通道阈值，占 2.31%，此前为 65,767 个。完全相同的像素占 95.08%。差异主要在字形、头像裁切边缘、图表细线和阴影过渡。
- 1080 × 720 的 AppKit 样例提交了 Skia GPU 帧，并通过搜索过滤、撤销、菜单折叠和滚动定位检查。Linux X11 和 Wayland 先前也通过了同样的交互检查，分别运行于 Xvfb 和嵌套 Weston。窗口外观的像素对照使用 CPU 离屏截图。
- Windows x86-64 验证了本次改动的 C++ 源文件可以交叉编译。链接与运行时验收仍待 Windows 环境。
- 样例交互覆盖 Overview 画板的搜索、Sales 菜单和页面内定位。其他导航项及图表提示保留画板中的展示状态。

原尺寸的像素对照仍返回差异状态 `2`。交互检查使用独立的 `--smoke` 命令。
