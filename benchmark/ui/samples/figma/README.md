# Figma 原生画板预览

在仓库根目录执行以下命令。编译需要启用 CanvasView、ImageView、Label 和 SvgView。默认申请 GPU，标题栏显示实际提交帧所用的后端。

```sh
xmake build ui_figma
xmake run ui_figma --blender
xmake run ui_figma --blender --cpu
```

| 画板 | 设计尺寸 | 可操作部分 |
| --- | --- | --- |
| AiDEA | 1440 × 900 | 日历、会议卡片、统计视图 |
| Blender | 1920 × 1080 | 拖动立方体、切换可见性、播放和拖动时间标记 |
| Cinema 4D | 1920 × 1080 | 材质、滑块、变换面板和时间标记 |
| Live Viewer | 1615 × 1080 | 材质、颜色选择、滑块 |
| Liquid Glass | 450 × 920 | 音量、亮度、控制中心按钮 |

画板保留原始比例，预览区会在多余空间居中显示。窗口根视图始终覆盖客户区。示例保留玻璃窗体，平台没有提供相应材质时由窗口后端处理降级。

## 检查方式

- `--check` 逐个加载和光栅绘制，检查切换页面会终止动画。
- `--png 输出目录` 按原尺寸生成五张 PNG，不包含窗口装饰和外层预览工具栏。
- `--smoke` 在原生窗口切换画板、拖动物体、播放时间标记，并检查实际渲染模式。
- `--resize` 依次申请 96 个窗口尺寸，分别统计布局、绘制、原生提交及从请求到成功提交的耗时。超出一帧的次数单独列出。可以附加 `--no-cache` 关闭 Blender 各层的 SVG 缓存。
- macOS 的 `--fullscreen` 通过 AppKit 连续进入和退出原生全屏，检查已提交的尺寸、玻璃前景、图层覆盖范围以及切换结束时的实际状态。每次检测到不匹配都会计入失败。
- 原生检查可追加 `--cpu`。Linux 可以用 `--x11` 或 `--wayland` 指定后端。

`split.py` 依赖指定画板的导出结构。只有更新源素材时才需要运行 `python3 benchmark/ui/samples/figma/split.py 导出目录`。目录应包含同名的 `aidea.svg`、`blender.svg`、`cinema.svg`、`lava.svg` 和 `glass.svg`。运行会重写示例资源。

[设计对照和验收边界](design-qa.md)
