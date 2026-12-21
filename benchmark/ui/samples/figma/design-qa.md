# 画板对照与窗口验收

## 对照范围

| 画板 | 使用的绘制方式 | 验收边界 |
| --- | --- | --- |
| Blender | 工作区、网格、工具栏和侧栏分层绘制，立方体与时间标记独立移动 | 立方体是可拖动的矢量图形。没有接入三维场景编辑器。 |
| Cinema 4D 和 Live Viewer | 独立矢量图层、原始位图和可拖动控件 | 预览图沿用设计稿素材，材质切换演示局部状态变化。 |
| Liquid Glass | 玻璃面板、模糊、透明填充、发光和矢量图标 | 原生窗口材质与画板内部的模糊分别绘制。不同系统的原生材质有差异。 |
| AiDEA | 侧栏、文字、卡片、日历和图表由组件重建，头像和小图标从图稿取样 | 源画板是扁平图片，字号、字重和间距由视觉对照估算。 |

五张画板都按导出尺寸检查了布局与主要内容。对照图用于检查视觉和部分交互，未完成所有图层的逐像素差分，也未实现原软件的完整业务功能。

## 窗口尺寸

窗口客户区的物理像素、逻辑尺寸和缩放比例共同决定一帧是否可用。测试会改变单轴和双轴尺寸，并检查缓冲区、布局和提交记录。几何发生变化时，旧帧不得确认新尺寸。刷新率独立变化无需废弃像素。

macOS 全屏测试以带玻璃背景的 Blender 预览为场景。测试在提交回调和事件循环返回后读取原生视图及呈现层尺寸。切换期间发现尺寸不匹配、未收到切换完成事件、未绘制目标尺寸、非预期后端或出现正常绘制路径像素回读，均应检查。关闭缓存可复测耗时较高的矢量绘制。显示器扫描输出不在事件循环采样范围内。

```sh
xmake run ui_figma --fullscreen
xmake run ui_figma --fullscreen --no-cache
xmake run ui_figma --fullscreen --cpu
xmake run ui_tests --native-appkit-maximize
xmake run ui_tests --native-appkit-resize
xmake run ui_tests --native-appkit-metal-recovery
```

通用原生检查在各系统的桌面会话中分别运行。严格模式需要支持最大化和还原的原生窗口管理器，两个操作都必须产生匹配当前视口的新帧。Linux 需分别选择 `--x11` 和 `--wayland`。Windows 需在 Win32 桌面确认 DPI、最大化、还原和子窗口尺寸。交叉编译不能验证原生显示效果。

```sh
xmake run ui_stability_tests --native cpu --strict
xmake run ui_stability_tests --native gpu --strict
xmake run ui_figma --resize
xmake run ui_figma --resize --cpu
```
