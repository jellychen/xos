# 桌面 UI 候选版本验收

在仓库根目录执行以下命令。先按 [README](README.md) 配置 Xmake 和项目使用的 Skia、Abseil、Expat 等依赖。记录操作系统、桌面合成器、GPU、驱动、显示刷新率、缩放以及构建选项。每套发布配置都要独立验证。

## 安装与接口检查

```sh
python3 -B components/ui/tools/install.py /path/to/new-sdk --verify \
  --skia-root /path/to/skia --skia-libdir /path/to/skia/lib \
  --abseil-root /path/to/abseil --expat-root /path/to/expat
```

目标必须是新目录或空目录。安装器使用当前 Xmake 配置构建静态库、运行基础检查并安装头文件、依赖声明、示例和 CMake 包。验证阶段会在独立目录里编译所有已安装的公开头文件，链接示例，并运行 C++ 与 XML 两个入口。可复制 `share/nxr-ui/examples` 开始新项目。应用通过 `find_package(XOSUI CONFIG REQUIRED)` 和 `target_link_libraries(app PRIVATE XOS::UI)` 接入。外部库仍须与构建配置一致。

- `--ui_skia_path=auto` 读取 Skia 库目录下的 `obj/skia.ninja`。若分发包缺少构建记录，请核实 Skia 的构建宏。启用 `SK_HIDE_PATH_EDIT_METHODS` 时配置 `--ui_skia_path=pathdata`，否则用 `legacy`。布局不匹配可能在跨库传递 `SkPath` 时损坏内存。
- `share/nxr-ui/sdk.json` 记录当前配置的文件摘要和许可材料。使用 Clang 且 CMake 能导出编译命令时，验证阶段还会生成 `public-api.json` 和 `docs/public-api.md`，按头文件列出公开声明。索引跳过内部 Detail 命名空间。默认参数、模板约束、枚举值、继承关系、对象布局和平台调用约定仍需另查。
- 可追加 `--compare-with /path/to/previous-sdk`。旧头文件被删除或修改时返回状态码 2。两版均有声明索引时会生成 `api-changes.json`，公开声明消失也会触发审查。版本比较应使用相同的工具链与功能开关。
- 当前为候选版本。公开头文件或静态库变化后，重新编译应用和扩展。发布前保留旧版调用样例，分别审查源码、二进制与 XML 兼容性，记录迁移方法和弃用周期。

## 调试与导入

```sh
xmake build ui_studio ui_quick_start ui_gallery
xmake run ui_studio
xmake run ui_studio --cpu /path/to/layout.xml
xmake run ui_studio --snapshot /path/to/preview.png /path/to/layout.xml
xmake run ui_gallery --backdrop sidebar
xmake run ui_gallery --backdrop transient --cpu
python3 -B components/ui/tools/figma-import.py design.json preview.xml --node 12:34 --images /path/to/images
xmake run ui_studio --check preview.xml
```

Studio 是独立示例。点选预览中的组件可查几何信息和 ID 路径，可改属性与主题色，出错时保留有效预览。复制 XML 后通过项目自己的资源流程保存。预览用静态声明，具名动作、应用控制器和自定义组件需要相应的运行环境。离屏截图只展示 Skia 内容，系统玻璃效果须在真实桌面验证。

导入器读取本地 Figma REST JSON，可选已导出的 `imageRef.png`、`.jpg`、`.webp`。输出文件须尚不存在。检查导入结果中的 `review` 计数。自动布局目前保留采样时的位置和尺寸，缺失矢量路径、组合形状、遮罩、复杂滤镜或字体替换可能造成偏差。逐稿比对参考图、遮挡、透明边缘、文本换行及不同缩放下的效果，单靠构建成功无法证明视觉一致。

## 性能与原生回归

```sh
xmake build ui_update_tests ui_motion_tests ui_layout_tests ui_stability_tests
xmake run ui_update_tests --benchmark
xmake run ui_update_tests --parity
xmake run ui_motion_tests
xmake run ui_layout_tests --native cpu
xmake run ui_layout_tests --native gpu
xmake run ui_stability_tests --native gpu --strict --seconds 90
xmake run ui_stability_tests --native cpu --backdrop sidebar --strict --seconds 90
xmake run ui_stability_tests --native gpu --backdrop sidebar --strict --seconds 90
```

指定非空 `--backdrop` 时，压力测试要求在整个过程中保持原生材质和透明通道。无合成器或不支持材质的桌面可用 `ui_layout_tests` 验证普通背景回退。

| 范围 | 判定依据 | 还需现场确认 |
| --- | --- | --- |
| 属性与事件 | 对重复设置、未监听事件统计普通 C++ 分配及冗余失效。百万行虚拟列表跨区跳转验证复用上限 | 原生库分配、驱动内存、业务回调 |
| 动画与布局 | 模拟 60、90、120、144 Hz，检查过期时间戳、动画反向、文本基线和相邻物理边界 | 各实际刷新率和混合 DPI 的呈现时间 |
| 窗口 | 原生 CPU/GPU 提交检查尺寸、模式、空闲帧、缩放、窗体材质及回退。玻璃的角色和提供者见[系统窗体材质](README.md#系统窗体材质) | 拖拽、双击标题栏、跨屏、WebView 叠放和区域命中。检查慢动作录像是否拉伸、闪白或露出旧尺寸 |
| GPU | 正确性测试读回样本比较像素，原生测试覆盖指定故障的恢复 | 用平台图形跟踪确认正常路径没有读回。`gpu_readback_` 是保留字段，单看零值无法证明 |
| 稳定性 | 空闲阶段零持续提交，严格模式单核 CPU 不高于 5%。绘制与提交 p95 在一周期内，间隔 p95 不超 1.75 周期，超时样本至多 1%（短样本允许一次） | 保留 72 小时内存曲线，排查长期增长和平台原生资源泄漏 |

完整检查通过干净工作目录构建、安装并重新启动程序。以下示例使用精简功能集，请补齐本机依赖参数，按实际出货配置重跑。测试会打开真实桌面窗口。运行期间保持前台并暂停其他高负载任务。检查报告中的失败以及跳过项。

```sh
python3 -B benchmark/run-clean.py -m release --ui_only=y --ui_video=n --ui_nerion=n \
  --skia_root=/path/to/skia --skia_libdir=/path/to/skia/lib --abseil_root=/path/to/abseil \
  -- python3 -B benchmark/ui/tests/release-check.py --stage /path/to/new-candidate \
  --build --native --verify-performance --soak-seconds 90 --report /path/to/result.json
python3 -B benchmark/ui/tests/release-check.py --stage /path/to/new-candidate \
  --native --verify-performance --soak-seconds 259200 --soak-renderer gpu --report /path/to/gpu-72h.json
```

分别在 macOS、Windows、Linux X11 和 Wayland 图形会话执行。Linux 可用 `--backend x11` 或 `--backend wayland`。时长按渲染模式计算，`--soak-renderer both` 会依次执行两种模式。长期测试还检查持续超出预热基线的 RSS 和最终增量，默认容差为 64 MiB。为每套配置留存报告、二进制摘要及已知例外。

## 发布前许可材料

安装器检查 Yoga、fmt 和 nlohmann/json 随包声明，并可从匹配的源码目录收集 [Skia](https://raw.githubusercontent.com/google/skia/main/LICENSE)、[Abseil](https://raw.githubusercontent.com/abseil/abseil-cpp/master/LICENSE) 和 [Expat](https://raw.githubusercontent.com/libexpat/libexpat/master/expat/COPYING) 的许可文本。实际出货需针对使用的版本核对传递依赖、编解码库、字体、素材、浏览器和平台运行库的授权及再分发义务，明确产品许可条款并留存审查结果。文件存在只代表收集到了材料。
