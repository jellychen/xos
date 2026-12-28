# 桌面 UI 候选版本验收

[桌面 UI 商用目标](product-goals.md)列出各阶段的交付范围、体验要求与平台矩阵。以下命令用于收集验收证据。

在仓库根目录执行以下命令。先按 [README](README.md) 配置 Xmake 和项目使用的 Skia、Abseil、Expat 等依赖。记录操作系统、桌面合成器、GPU、驱动、显示刷新率、缩放以及构建选项。每套发布配置都要独立验证。

## 安装与接口检查

```sh
python3 -B components/ui/tools/install.py /path/to/new-sdk --verify \
  --skia-root /path/to/skia --skia-libdir /path/to/skia/lib \
  --abseil-root /path/to/abseil --expat-root /path/to/expat
```

目标必须是新目录或空目录。安装器使用当前 Xmake 配置构建静态库、运行基础检查并安装头文件、依赖声明、示例和 CMake 包。验证阶段会在独立目录里编译所有已安装的公开头文件，链接示例，并运行 C++ 与 XML 两个入口。可复制 `share/nxr-ui/examples` 开始新项目。应用通过 `find_package(XOSUI CONFIG REQUIRED)` 和 `target_link_libraries(app PRIVATE XOS::UI)` 接入。外部库仍须与构建配置一致。

Windows 验证时，`--expat-prefix` 指向包含头文件和库的 Expat 安装目录，`--expat-root` 指向同一版本含 COPYING 的源码目录。若 Abseil 安装包缺少许可文件，另传 `--abseil-source` 指向对应源码目录。在已配置 MSVC 的开发者终端可设 `$env:CMAKE_GENERATOR = "Ninja"` 运行验证。

独立应用把 SDK、Abseil 和 Expat 的安装目录加入 `CMAKE_PREFIX_PATH`，并指定 `XOS_SKIA_ROOT` 和 `XOS_SKIA_LIBDIR`。启用 WebView2 的 SDK 可以在构建后自动将加载器复制到可执行文件旁。精简 SDK 没有加载器时，同一调用不复制任何文件。

```cmake
find_package(XOSUI CONFIG REQUIRED)
add_executable(app main.cc)
target_link_libraries(app PRIVATE XOS::UI)
xos_ui_deploy_runtime(app)
```

验证示例还会逐字节比较应用目录和 SDK 中的 `WebView2Loader.dll`。清单的 `runtime` 字段记录安装目录 `bin` 下的文件摘要。打包时将加载器与应用一起分发，目标电脑仍需 WebView2 Runtime。

- `--ui_skia_path=auto` 读取 Skia 库目录下的 `obj/skia.ninja`。若分发包缺少构建记录，请核实 Skia 的构建宏。启用 `SK_HIDE_PATH_EDIT_METHODS` 时配置 `--ui_skia_path=pathdata`，否则用 `legacy`。布局不匹配可能在跨库传递 `SkPath` 时损坏内存。
- `share/nxr-ui/sdk.json` 记录当前配置的文件摘要和许可材料。使用 Clang 且 CMake 能导出编译命令时，验证阶段还会生成 `public-api.json` 和 `docs/public-api.md`，按头文件列出公开声明。索引跳过内部 Detail 命名空间。默认参数、模板约束、枚举值、继承关系、对象布局和平台调用约定仍需另查。
- 可追加 `--compare-with /path/to/previous-sdk`。旧头文件被删除或修改时返回状态码 2。两版均有声明索引时会生成 `api-changes.json`，公开声明消失也会触发审查。版本比较应使用相同的工具链与功能开关。
- 当前为候选版本。公开头文件或静态库变化后，重新编译应用和扩展。发布前保留旧版调用样例，分别审查源码、二进制与 XML 兼容性，记录迁移方法和弃用周期。

## 调试与导入

```sh
xmake build ui_studio
xmake build ui_quick_start
xmake build ui_gallery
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
xmake build ui_update_tests
xmake build ui_motion_tests
xmake build ui_layout_tests
xmake build ui_stability_tests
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

长测指定 `--report` 后，每个渲染模式的原始日志会单独保存在报告旁边，路径记录在对应检查的 `log` 字段。日志每个 `SOAK` 行包含一个 JSON 样本。首次采样在预热后，最长等待 30 秒，后续间隔约 1 到 60 秒。记录显示时钟驱动的累计提交数、已确认的缩放次数、长帧数、可见行数、RSS、Skia GPU 缓存和图块内存。不可用的字段记为 -1。缓存数据与进程内存可能重叠，不可直接相加。

每次改变窗口尺寸后，等到提交帧与目标客户区尺寸匹配才计入 `resizes`。等待达到 2 秒即失败。日志给出请求到提交的 p95 及最大耗时，`resize_max_us` 以微秒表示累计最大耗时。最终的 `SOAK_END` 记录保存在报告的 `measurement` 中，缺失或计数倒退都会失败。长测指定 `--target-hz` 时，每个至少 10 秒的采样区间也要达到目标的 95%，报告中的 `min_interval_fps` 记录这些区间里最低的提交速率。

在没有遮挡的 Windows SDR 桌面运行 `py -3 -B benchmark/ui/tests/win32-resize-pixels.py 路径/ui_stability_tests.exe`，或给发布检查追加 `--native --win32-resize-pixels`。CPU 和 GPU 各运行静止列表与滚动列表两种场景，每种场景检查 180 帧双向拉伸时的背景、最下行和最右列滚动条。静止列表在停止调整大小 350 毫秒后再次采样。最大化与还原先检查一轮系统动画结束后的画面，再仅对测试窗口关闭过渡动画，连续八轮采样首次 DWM 刷新后的画面。系统动画期间窗口矩形与屏幕上的合成位置不同，这项检查不覆盖动画中途的每个像素。

`--win32-resize-pixels` 还会执行 `ui_tests --native-win32-coverage`。这个测试在 CPU 和 DX12 窗口的绘制回调内等待三次桌面刷新，采样客户区内部、右边、下边和右下角。扩窗期间应完整保留上一帧，提交后四个位置均应切换到下一帧的颜色。每次改变尺寸只能绘制一次、提交一次。测试会短暂置顶自己的窗口，检测到遮挡时失败。

`ui_tests --native-win32-window` 在不透明 DX12 窗口上检查过渡期间的旧图层。新的同尺寸帧提交后立即解除旧内容，静止窗口在最后一次替换约 120 毫秒后通过窗口消息解除旧内容，期间不应增加绘制提交。测试还会模拟提前到达的旧消息。图层状态仅表示 DirectComposition 是否接受了解除操作。

`ui_tests --native-win32-layered cpu` 和 `ui_tests --native-win32-layered gpu` 检查普通窗口、工具窗、模态框与下拉窗的原生扩展样式、键盘激活策略和父窗口输入恢复。首帧测试在组件挂载前强制重绘，再在首次绘制回调内检查桌面合成状态及独立阴影窗口的可见性。

DX12 窗口最小化后保留交换链约 1 秒。快速还原沿用现有缓冲，持续最小化则解除合成图层并释放交换链，保留设备和 Skia 上下文。还原时按照实际客户区重新建立缓冲并等待首帧渲染完成。`ui_tests --native-win32-window` 和 `ui_tests --native-win32-layered gpu` 覆盖最大化窗口的两种还原路径、过期定时消息和最小化期间的提交次数。显存读数只作观察，判定依据是缓冲释放、还原后的提交尺寸和渲染模式。`win32-resize-pixels.py` 另行检查普通尺寸窗口立即还原及最小化 1.4 秒后还原的第一次 DWM 刷新。

Windows DX12 长测通过当前渲染设备对应的 DXGI 适配器读取进程的本地显存用量。原始记录中的 `gpu_local_bytes` 取自节点 0 的本地内存段，无法查询时记为 -1。发布报告保留首个有效值、采样峰值、停止动画后的空闲值及相对首个值的变化量。该指标覆盖同一进程在该适配器上的其他分配，不能与 Skia 缓存或图块字节数相加。连续三次采样或最终空闲值超过预热基线与 `--max-growth-mib` 之和时测试失败。采样在诊断阶段执行，普通绘制不查询显存。

Windows 额外检查私有提交量、内核句柄、GDI 对象和 USER 对象数，macOS 检查物理占用和文件描述符数，Linux 检查文件描述符数。内存使用 `--max-growth-mib` 限制，每类句柄或描述符允许相对预热基线增加 64 个。连续三个样本超限或退出前仍超限会失败。报告中的 `open_resources`、`gdi_objects` 和 `user_objects` 分开记录基线、采样峰值和空闲变化量。应用内连续 5 秒没有显示时钟帧会失败，窗口缩放提交不重置计时。若 UI 线程阻塞，发布检查进程在 90 秒没有有效采样后终止该测试，保留已写入的日志。

高刷验收在对应显示器上分别追加 `--target-hz 120` 和 `--target-hz 144`，配合 `--native --verify-performance`。稳定性测试要求整个测量期间系统报告的刷新率与目标相差不超过 1 Hz，每秒由显示时钟驱动的提交数达到目标的 95%，并同时满足原有长帧和绘制耗时限制。额外的缩放重绘不计入提交速率。该指标仅测量应用提交，实际屏幕呈现仍需合成器或硬件采样。

## 通知和导航回归

构建并运行默认交互检查，再逐个验证指定预览先在原生窗口提交，随后工作台切回 Controls 执行菜单与尺寸测试。检查日志里的示例名和实际渲染器。Notification 示例仅展示入口，自动测试不发送系统通知。

```sh
xmake build ui_tests ui_gallery
xmake run ui_tests
xmake run ui_gallery --locale en --check
xmake run ui_gallery --locale zh-CN --check
for sample in Tooltip Toast Notification SegmentedControl Breadcrumb
do
  xmake run ui_gallery --smoke --component "$sample" --light --locale zh-CN
  xmake run ui_gallery --smoke --component "$sample" --cpu --dark --locale zh-CN
done
```

在已配置应用标识的桌面测试程序里分别验证前台、后台、未授权、拒绝和允许状态。逐项记录系统是否受理、用户是否看到提示、回退后能否操作。Linux 额外测试通知服务不可用和不带 GIO 的构建。通知自动消失时检查是否影响正在输入的内容。用 Tab 聚焦卡片按钮，按 Esc 验证原焦点恢复，悬停时检查倒计时暂停，随后移开验证剩余时间。

## 共享模型与拖放

```sh
xmake run ui_update_tests --benchmark
xmake run ui_gallery --smoke --component Models --locale zh-CN --light
xmake run ui_gallery --smoke --component Models --locale zh-CN --cpu --dark
```

检查百万行首次读取次数、视口外刷新、排序与删除后的 ID、历史失效、编辑器快捷键、菜单动态禁用及异步响应乱序。`model-move-100k` 测打乱顺序的十万行里移动单行，`model-select-shuffled-100k` 测重复全选。保留输出、配置与机器信息。时间用于相同环境下的对照。

示例在有桌面坐标的后端按无障碍行边界向窗口宿主回放拖放和快捷键，并等待更新帧。需要真实按下序列的合成器使用等价移动命令。跨窗口自动用例采用内存窗口和模拟合成器回调。人工验收时在两个真实窗口中绑定同一模型与拖放组，覆盖不同缩放、重叠窗口、移出后松手、Esc、关闭目标、滚动边缘和拖放中收到新数据。检查预览能清除，提交只发生一次，撤销、重做及读屏位置与 ID 一致。

## 虚拟表格

```sh
xmake run ui_update_tests --benchmark
xmake run ui_update_tests --parity
xmake run ui_gallery --smoke --component TableView --locale zh-CN --light
xmake run ui_gallery --smoke --component TableView --locale zh-CN --cpu --dark
xmake run ui_gallery --smoke --component TableView --locale en --dark
xmake run ui_gallery --smoke --component TableView --locale en --cpu --light
```

- 百万行、4096 列，列宽 100，行高 24，表头高 32，冻结首列。320 × 240 视口首帧取 36 格，重复绘制 0 次取数，向下滚 1 行新增 4 次，远距离跳转最多保留 40 格。检查部分行列裁切、最末行列、反向文字布局和缩窗时的冻结列降级。
- 运行编辑、取消、输入错误、剪贴板延迟、带引号的批量粘贴、缩窗草稿保留和辅助行 ID 失效测试。真实桌面提交后，再经宿主触发排序、范围选择、编辑、筛选并检查更新帧。另用系统输入法、桌面剪贴板和读屏软件人工复核。
- 单独记录 `table-redraw-1m`、`table-step-1m`、`table-jump-1m`。三项使用 320 × 180 离屏 CPU 表格和短数字，统计滚动加绘制及测试线程的普通 C++ 分配，不含系统合成或真实高刷节拍。渲染差异测试的 `table` 与 `table-scaled` 在单独测试表面主动读取像素，与原生正常绘制时的无回读检查分开记录。

## 虚拟树表

```sh
xmake run ui_tests
xmake run ui_update_tests --benchmark
xmake run ui_update_tests --parity
xmake run ui_gallery --smoke --component TreeTableView --locale zh-CN --light
xmake run ui_gallery --smoke --component TreeTableView --locale zh-CN --cpu --dark
xmake run ui_gallery --smoke --component TreeTableView --locale en --dark
xmake run ui_gallery --smoke --component TreeTableView --locale en --cpu --light
```

- 检查[树表用例](../../benchmark/ui/tests/tree-table-tests.cc)的 100 万节点 × 4096 列视口、跳转、折叠和选区。固定种子逐步比较 1,200 次操作前后的行 ID、选中数量和旧行顺序。旧请求、无效层级、只读列与禁用行应拒绝操作，编辑校验失败时保留输入。
- `tree-table-fold-1m` 切换含 999,999 个直接子项的根，`tree-table-gaps-1m` 切换 50 万个折叠目录中的一个。两者均不包含绘制，检查无文本读取。分别记录 `tree-table-redraw-1m` 和 `tree-table-jump-1m` 的 CPU 绘制和分配。短数字基准不代表复杂文本的成本。
- 检查五档缩放与 BGRA、RGBA 两种格式下的树形引导线、图标、冻结列和选区。原生窗口需提交首帧以及折叠、键盘导航、重命名、排序后的更新帧。macOS 另跑 `xmake run ui_tests --native-appkit-accessibility`，检查原生层级、分支动作和旧行句柄。读屏软件的实际操作和每个平台的系统差异独立记录。

## 运行中显示缩放

组件调用方只设置逻辑值。以同一个窗口连续完成以下步骤，分别记录 CPU 和 GPU 结果。测试程序不得替用户修改系统缩放设置。

1. 运行 `xmake run ui_tests`、`xmake run ui_motion_tests` 及 `xmake run ui_update_tests --benchmark`。离屏用例检查缩放通知与原生查询不同步、同物理尺寸换比例、相同逻辑尺寸换缓冲、分数缩放、表面申请中途变更、最小化后恢复、浏览器裁切、输入选区和无障碍通知。模拟通过只计入通用层。
2. Windows 使用支持每显示器 DPI 的桌面。运行 `xmake run ui_tests --native-win32-window` 和 `xmake run ui_tests --native-win32-accessibility`，核对提交尺寸和实际窗口 DPI。用真实窗口在系统设置中依次调整 100%、125%、150%、175%、200% 并返回初始值。再跨不同 DPI 的显示器双向移动，覆盖贴靠、最大化、恢复、最小化、全屏、系统标题栏、自定义边框和玻璃窗。按 [WM_DPICHANGED 文档](https://learn.microsoft.com/en-us/windows/win32/hidpi/wm-dpichanged) 检查建议矩形、消息内重入和实际客户区。
3. macOS 运行 `ui_tests` 的 `--native-appkit-resize`、`--native-appkit-maximize`、`--native-appkit-ime-sessions`、`--native-appkit-popup`、`--native-appkit-web-view` 和 `--native-appkit-scroll-routing`。另在不同 backing scale 的显示器间移动。X11 在隔离显示服务器上更新 `Xft.dpi`。Wayland 分别覆盖合成器仅更新每表面的分数比例和整数比例回退。
4. 比对每次提交的像素宽高、逻辑宽高、实际横纵比例、当前输出与原生客户区，结合桌面逐帧录像检查旧图放大、露底和闪白。输入中切换倍率，检查光标、候选框、选区、弹层、WebView 页面缩放、指针命中及辅助技术屏幕坐标。最后保持静止，确认没有持续重绘。

## 虚拟网格

```sh
xmake run ui_update_tests --benchmark
xmake run ui_update_tests --parity
xmake run ui_gallery --component GridView --smoke --locale zh-CN --light
xmake run ui_gallery --component GridView --smoke --locale zh-CN --cpu --dark
xmake run ui_gallery --component GridView --smoke --locale en --dark
xmake run ui_gallery --component GridView --smoke --locale en --cpu --light
```

- [网格回归](../../benchmark/ui/tests/grid-tests.cc)覆盖一百万项、首尾与空白、连续换列、缩放回切、半像素滚动、RTL、插删、拖放与撤销、选区、键盘和辅助功能。逐像素比较同一具名模板的 C++ 与 XML 输出。
- `grid-redraw-1m` 验证重复绘制不取数，`grid-step-1m`、`grid-jump-1m` 和 `grid-resize-1m` 分别测单行滚动、跳转和换列。记录纯复用与带文字、圆角绘制两种工作量。像素对照用 1、1.125、1.25、1.5、2 倍和 BGRA、RGBA 两种格式，诊断读回仅用于测试。

## 组件像素回归

先用待审核版本导出独立目录。固定语言为英语，保持相同的系统、字体和 Skia 配置，每个平台分别保存经人工审核的参考图。

```sh
ui_gallery --locale en --state-dir review/light
ui_gallery --locale en --dark --state-dir review/dark
```

73 个示例分别导出普通、悬停、按下、禁用和焦点预览，对应文件名尾部的 1 到 5。每套主题有 365 张图。Control states 的五列各自展示指定状态。分段控件、标签页、菜单栏和工具栏只突出一个操作项。静态内容可以在多种状态下保持相同。画布为 660 × 480 逻辑像素，导出倍率为 1.5。这里只检查 Skia 离屏预览，原生窗口、浏览器内容和真实输入仍需独立验收。

实际交互复核覆盖以下场景。

- 鼠标按住工具栏按钮并移出，再松开。按钮应恢复，命令不执行，布局不移动。
- 用 Tab 进入分段控件和标签页，检查左右键、Home、End 以及从右向左布局。选中项被禁用后，Tab 应能进入其余可用项，进入时不改变当前值。
- 用方向键切换同组单选按钮，其他组保持原值。用键盘打开折叠的路径菜单，回车应能直接选择首项。
- 在表格选中多个单元格后切换窗口。失焦时保留选区并收起当前单元格轮廓，返回后恢复。虚拟列表获得焦点时不增加实例化行数。

在 `release-check.py` 命令中追加 `--visual-reference approved --visual-output run-001`。参考目录需含 `light` 和 `dark` 两个子目录，输出使用新目录。若未提供参考，报告将标记跳过像素检查。也可单独执行下列命令复查一个主题。

```sh
ui_gallery --locale en --state-dir run-002/light --state-reference approved/light
```

按预乘 sRGB 逐通道精确比较。成功返回 0，像素变化返回 2，缺失、多余或无法读取的参考图等错误返回 1。仅保留发生变化的实际图和以 `diff-` 开头的差异图，日志包含差异像素数量和边界。重复渲染一致只能验证可复现性，不能代替视觉审核。

## 发布前许可材料

安装器检查 Yoga、fmt 和 nlohmann/json 随包声明，并可从匹配的源码目录收集 [Skia](https://raw.githubusercontent.com/google/skia/main/LICENSE)、[Abseil](https://raw.githubusercontent.com/abseil/abseil-cpp/master/LICENSE) 和 [Expat](https://raw.githubusercontent.com/libexpat/libexpat/master/expat/COPYING) 的许可文本。实际出货需针对使用的版本核对传递依赖、编解码库、字体、素材、浏览器和平台运行库的授权及再分发义务，明确产品许可条款并留存审查结果。文件存在只代表收集到了材料。
