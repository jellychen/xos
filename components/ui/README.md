# 桌面 UI

`XOS::UI` 提供原生桌面窗口和一套独立的 Skia 组件。XML 和 C++ 创建的组件使用同一个 View 树。Yoga 执行布局，Skia 绘制控件、文字、SVG 和 Lottie。

各组件可配置的属性、专属事件、C++ 操作及 XML 绑定示例见[组件开发接口对照表](component-api.md)。安装 SDK、使用检查器和执行性能门槛测试见[候选版本验收](commercial-checks.md)。

产品方向、六阶段开发顺序、跨平台验证范围及当前进度见[桌面 UI 商用目标](product-goals.md)。

第一次使用可从 [应用模板、组件扩展和 Studio](developer-tools.md) 开始。查看[虚拟表格](component-api.md#虚拟表格)可直接运行百万行 C++ 示例和等价的 XML 声明。需要展示目录和多列数据时，参见[虚拟树表](component-api.md#虚拟树表)。

- `backend` 提供窗口、输入和显示等跨平台接口。`backend/platform` 保存 AppKit、Win32、X11 和 Wayland 的系统实现。
- `view/views.h` 汇总组件。`view/base` 保存 `Element`、`ElementGroup`、`ElementHost` 及事件、绘制和 tile 接入。容器位于 `view/controller/container`。对话框、弹出层、菜单、消息框、文件选择器和颜色选择器位于 `view/x`。基础控件位于 `view/controller/basic`，富文本、编辑器和其他复合控件位于 `view/controller/ext`。
- `ui` 通过公开构建依赖获取 Yoga 的头文件和静态库。 [css-flexbox](../css-flexbox/README.md)
- `view/animation` 提供元素缓动、动画时钟绑定和 Lottie 播放实现。`view/attr` 提供属性解析和主题。
- `renderer` 负责 Skia 绘制、排版和 `renderer/tile` 光栅缓存。
- `builder` 负责 C++ 和 XML 声明式构建、主题合并、组件注册和事件绑定，通用解析器位于 `builder/xml`。
- [scripter](scripter/README.md) 提供可选的 QuickJS 和 V8 原生绑定。用 C++ 的 `Builder::FromXml` 或 JS 的 `UI.FromXml` 可以在创建窗口前先构建组件树。
- [assets](assets/assets.h) 统一读取本地目录和 ROF 归档中的界面资源。
- `intl` 管理启动语言和本地化文本模板。

## 用 C++ 或 XML 创建同一个界面

`ui.h` 只汇总公开头文件。按需引用时，[控件工厂和组合模板](builder/controls.h)、[窗口构建器](builder/window-builder.h)和[组件树操作](builder/document.h)可以分别引入。应用需要链接同一版本的 `ui` 库，普通工厂函数和窗口方法由库提供。

引入 `<ui/ui.h>`，用 `Window::Content` 传入 C++ 声明，或用 `Window::Xml`、`Window::File` 加载 XML。两者经过同一套组件注册、属性校验、布局、主题和事件绑定。查看[两种写法与模板复用](component-api.md#用-c-或-xml-声明界面)和可运行的名片示例（[入口](../../benchmark/ui/samples/quick-start/main.cc)、[C++](../../benchmark/ui/samples/quick-start/profile.h)、[XML](../../benchmark/ui/samples/quick-start/profile.xml)）。

完成下方构建配置后，可用同一程序切换实现。去掉 `--cpu` 就会使用窗口的默认渲染策略。

```sh
xmake build ui_quick_start
xmake build ui_layout_tests
xmake run ui_quick_start
xmake run ui_quick_start --xml --cpu
xmake run ui_layout_tests
xmake run ui_layout_tests --native cpu
xmake run ui_layout_tests --native gpu
```

原生测试需要图形桌面，测试会检查实际提交帧的渲染模式。Linux 可在末尾追加 `--x11` 或 `--wayland` 指定后端。

### C++ 源码迁移

使用旧版头文件的应用需要同步更新以下名称并重新编译。XML 属性名保持不变。

| 原名称 | 现名称 |
| --- | --- |
| `CaptionButton::Glyph::Minimize`、`Zoom`、`Close` | `CaptionButton::Glyph::MINIMIZE`、`ZOOM`、`CLOSE` |
| `ListView::kScrollbarGutterWidth` | `ListView::scrollbar_gutter_width_` |
| `DataModel::MaxRows` | `DataModel::max_rows_` |
| `ColorPickerWindow::kDefaultColor` | `ColorPickerWindow::default_color_` |

在仓库根目录运行 `python3 benchmark/ui/check-style.py` 可检查文件头、头文件保护、类型数量、入口头和排版。可用 `--clang-format` 指定工具路径。字段含义、回调所有权和线程约束还需要人工审查。

## 挂载界面资源

在创建组件树之前挂载目录或 ROF 包。省略名称时注册默认挂载，`assets://a/b2.txt` 从这里读取。指定名称后使用 `assets://abc:/a/b2.txt`。名称区分大小写。默认挂载和多个命名挂载可以同时存在，查找失败时不会改读其他挂载或当前工作目录。

```cpp
#include <ui/ui.h>

namespace Assets = XOS::UI::Assets;

bool ConfigureResources(bool release) {
    auto main = release ? Assets::MountArchive("res.rof") : Assets::MountDirectory("res");
    if (!main) {
        return false;
    }
    auto extra = Assets::MountDirectory("abc", "extra");
    if (!extra) {
        static_cast<void>(Assets::Unmount());
        return false;
    }
    return true;
}
```

用 `xmake run rof-pack pack ./res ./res.rof --compress` 打包。将命名目录换成包时调用 `Assets::MountArchive("abc", "extra.rof")`。同名挂载返回 `file_exists`。运行中切换前先用 `Assets::Unmount("abc")` 或 `Assets::Unmount()` 卸载。后台正在读取的内容仍有效。已加载的组件保持原有内容，重新加载时读取新挂载。构建关闭 zlib 后仍支持目录，挂载归档会返回 `operation_not_supported`。

```cpp
std::string error;
auto root = XOS::UI::BuildLayoutFile("assets://views/main.xml", {}, error);
auto text = Assets::ReadText("assets://abc:/a/b2.txt", 64 * 1024);
```

```xml
<Flex>
    <ImageView src="../images/logo.png" />
    <Button text="保存" svg-icon-src="assets://abc:/icons/save.svg" />
</Flex>
```

这里的图片相对于布局所在目录，解析为 `assets://images/logo.png`。路径使用 UTF-8 和正斜杠，不能用 `..` 越过挂载根目录。普通本地路径和 HTTP(S) 地址沿用原有规则。脚本创建的组件使用同一套属性加载逻辑。WebView 可将挂载的 HTML 文件读入内联页面，浏览器内部发起的网络请求不经过 UI 资源模块。视频视图将挂载的视频读入内存后交给播放器。

## 构建

需要 C++20、xmake 3.0 或更新版本，以及同一版本的 Skia 头文件和库。SDK 需包含 SVG、Skottie、SkParagraph、SkShaper、SkUnicode ICU 和目标系统的字体后端。可使用 `--ui_skia_libs` 与 `--skia_libs` 按链接顺序配置 SDK 拆出的静态库。UI 使用 Common 随附的 {fmt}。[fmt 文档](https://fmt.dev/latest/api/)

```sh
xmake f --ui_only=y --skia_root=/path/to/skia --skia_libdir=/path/to/skia/out/Release
xmake build ui_demo
xmake run ui_demo
xmake run ui_tests
xmake run ui_tests --native
```

UI 链接的 Common JSON 模块需要 `nlohmann/json.hpp`。可安装 nlohmann/json 开发头文件，或在 `common/json/nlohmann/` 提供单头文件版本。

手动发布静态库时，将 `ui` 和 `flexbox-layouter` 安装到同一个 SDK 目录。手动链接时将布局库放在 `ui` 后面。使用 xmake 的 `add_deps("ui")` 会自动传递这个依赖。

### 按需重绘和显示时钟

所有 UI 元素都支持在 UI 线程调用 `element->Invalidate()`。调用返回时只标记内容变化并请求窗口帧。同一窗口在 paint 前收到的多次请求会合并。系统要求恢复被遮挡的区域时，可以直接合成已有内容。

连续动画在元素上安装 `SetAnimationLoop()`。回调参数是从第一次显示 tick 开始经过的秒数，窗口在当前帧绘制前统一更新。下面的动画停在最后一次提交的位置。

```cpp
// badge 是已经加入布局的 UI 元素。回调只保留弱引用，便于随时移除控件。
std::weak_ptr<XOS::UI::Element> weak = badge;
badge->SetAnimationLoop([weak](double seconds) {
    if (const auto element = weak.lock()) {
        element->SetOpacity(static_cast<float>(0.65 + 0.35 * std::cos(seconds * 3.0)));
    }
});
// 动画结束时调用。
badge->SetAnimationLoop({});
```

窗口默认启用 VSync。macOS 跟随窗口所在屏幕的 display link，Windows 普通窗口和分层窗口跟随所在显示器的 DXGI 垂直刷新。X11 使用窗口的 Present MSC，Wayland 使用窗口 surface 的 compositor frame callback。动画按实际送达的 tick 取样。没有可用显示时钟时，单次 `Invalidate()` 仍可请求绘制。应用可以通过 `window->GetMetrics().refresh_hz_` 查看系统报告的刷新率，`SetFrameSubmissionCallback()` 可测量实际提交间隔。

### 动画重排与像素对齐

窗口使用当前帧缓冲区的实际宽高分别计算横纵倍率。Yoga 保留逻辑坐标的小数部分，布局完成后再把相邻边缘对齐到同一物理像素。父元素的取整误差会传给子元素，避免嵌套布局累计偏移。窗口移到倍率不同的屏幕时，即使逻辑尺寸没变也会重新对齐。独立调用未挂载元素的 `Layout()` 时使用 1×。

`SlidingPane` 在 2× 屏幕上可以按半个逻辑点移动。用 `SetOnExtentChanged()` 回传的宽度同步工具栏内边距，保留小数。标签、按钮文字和富文本根据对齐前的内容框排版，父容器平移时不会因边缘取整改变换行位置。

`xmake run ui_motion_tests` 检查五种倍率下的边缘、接缝、固定标记和跨屏切换。启用 Label 时还会检查换行临界点。实窗测试在绘制完成后读取一行像素，检查收展和中途反向的每次提交。像素回读只用于正确性验证，性能测试单独运行。

```sh
xmake run ui_motion_tests --native cpu
xmake run ui_motion_tests --native gpu
```

### NerionView

在已有 UI 布局中，把 `NerionView` 作为普通子元素添加。可以从 `views.h` 使用它，也可以直接包含扩展控件的头文件。[NerionView 接口](view/controller/ext/nerion-view.h)

宿主自行管理帧循环时，可以提供 GPU 纹理或原生窗口。希望由 Nerion 创建透明窗口并负责显示时钟时，使用 `DesktopWindow`。[宿主接入接口](../nerion/isolated.h) · [自有窗口用法](../../README.md#自有透明窗口)

完整构建同时启用 UI 和 Nerion 时会注册 `NerionView`。单独构建 UI 时传入 `--ui_only=y --ui_nerion=y`，使用 `--ui_nerion=n` 可以关闭接入。Windows 使用 ANGLE 时配置 `--angle_headers`，Linux 也可直接使用系统 EGL/GLES 开发头文件，Vulkan 路径需启用 `--ui_vulkan=y --vulkan=y` 并提供对应 SDK。Skia SDK 需支持所选 Ganesh 后端。

```cpp
auto viewport = std::make_shared<XOS::UI::NerionView>();
viewport->SetScene(scene, camera);  // View 持有这两个共享对象。
viewport->SetSize({480, 320});
root->AddChild(viewport);

mesh->position_.x_ = 1;
viewport->Invalidate();            // 下一次窗口绘制时更新 3D 内容。

// 也可让窗口驱动动画。回调结束后自动标脏。
viewport->SetAnimationLoop([mesh](double seconds) {
    mesh->position_.x_ = static_cast<float>(std::sin(seconds));
});
```

`ConfigureRenderer()` 可以在添加组件前调用。窗口在下次需要绘制这个 View 时，将它的 `XOS::Nerion::Isolated&` 传给回调。更换 GPU 宿主会重放配置。再次调用会替换整份配置，传入 `{}` 恢复默认值。回调使用的长期数据应按值捕获。

```cpp
#include <nerion/isolated.h>

viewport->ConfigureRenderer([](XOS::Nerion::Isolated& renderer) {
    renderer.SetOutputTransform({
        .tone_mapping_ = XOS::Nerion::ToneMapping::ACES_FILMIC,
        .exposure_ = 1.2f,
        .srgb_ = true,
    });
});

// 首次 GPU 绘制后，在 UI 线程临时调整当前实例。
if (auto* renderer = viewport->GetRenderer()) {
    renderer->SetPostEffectsEnabled(false);
    viewport->Invalidate();
}
```

`GetRenderer()` 在首次 GPU 绘制前或宿主销毁后返回 `nullptr`。指针仅供当前 UI 线程临时借用。清空内容、重新配置或切换窗口后应重新获取。调整清屏色时，先用 `SetTransparentBackground(false)` 开启不透明背景。窗口负责提交和呈现。用 `SetScene()` 或 `SetContent()` 指定内容时，组件绘制该场景或树。也可以直接在空组件的配置回调里调用 `renderer.CreateSceneView(scene, camera)`，这时组件绘制 `renderer.Root()`。

XML 可用 `<NerionView id="scene" width="100%" height="320"/>`。使用 `SetContent(viewTree)` 可嵌入包含多个 SceneView、SkiaView 的 Nerion 树，`SetContent({})` 可清空。首次显示、尺寸或像素密度变化、窗口设备更换会自动更新。其他控件变化只需重新合成已有纹理。

嵌入场景、直接挂接原生窗口和自有窗口默认在合成后把线性 RGB 转为显示用 sRGB，Alpha 保持线性。设备支持时，合成前的颜色使用半精度浮点，保留人物肤色等暗部的层次。使用 `renderer.GetOutputTransform()` 查看当前设置。若先前用 `SetOutputTransform({})` 强制了线性输出，用 `renderer.UseAutomaticOutput()` 恢复当前窗口的默认设置。通过 `GetRenderer()` 修改后调用 `Invalidate()`，让下一次绘制使用新设置。

macOS 上若同时使用桌面 OpenGL 和 ANGLE，构建 Skia 时设置 `skia_use_gl=true` 和 `skia_gl_standard=""`，使 Ganesh 能使用窗口提供的 GLES 接口。

Metal、ANGLE/GLES 3、Vulkan 及启用了 Nerion D3D12 的 Windows Ganesh Direct3D 宿主，将结果写入离屏颜色纹理供 UI 直接采样。D3D12 使用窗口的直接队列，并在提交后恢复 Ganesh 的资源状态。同一窗口的组件共享 GPU 设备、管线缓存和命令队列。每个组件独立保存清屏色、色调映射、后处理堆栈和历史。尚被 UI 或 GPU 使用的纹理由持有者保活，控件缓存至多三个可复用目标。纯 CPU 或未注册的宿主无法共享这些纹理，控件保持透明并返回诊断。嵌入模式全程使用 GPU 纹理。初始化或绘制出错时可查看 `GetLastError()`，条件恢复后调用 `Invalidate()` 重试。

GPU 画布先于宿主就绪时，控件在宿主注册后的下一次绘制自动重试。等待期间不会自行请求重绘。实际提交失败时，控件会停止自己的动画循环。修复错误后可调用 `SetAnimationLoop()` 重新启动。集成回归目标为 `ui_nerion_tests`。参数 `metal`、`vulkan` 或 `gles /path/to/angle` 验证纹理像素和延后回放，`window` 和 `layered` 测量普通及透明 GPU 窗口中 3D 与 UI 动画的提交节奏。

运行普通 UI 窗口里的桑巴舞示例，可以在人物前方点击播放按钮、拖动进度条，或切换人物背后的 UI 底色。传入 Three.js 示例仓库里的原始模型路径。人物使用内置摄影棚 IBL，暂停时仍可操作控件。共享 Vulkan 设备使用 Ganesh 的默认内存分配器时，Skia SDK 需启用 `skia_use_vma=true`。

```sh
xmake build ui_samba_demo
xmake run ui_samba_demo /path/to/three.js/examples/models/gltf/Michelle.glb
```

固定舞姿比对使用同一份 GLB、相机和摄影棚光照。`benchmark/tests/three-samba-viewport.mjs` 接收 Three.js r187 目录、模型路径和输出目录，用 Playwright 在 Chromium 中生成 0.25 秒、1.25 秒的 WebGL 参考帧。运行 `ui_nerion_tests` 时设置 `NXR_SAMBA_CAPTURE_DIR` 并传入 `--samba=模型路径`，可导出 UI 合成后的两帧和一张 0.25 秒、仅关闭 IBL 的对照图。在 Retina 2× 的 480 × 400 自有窗口，用 `nerion_desktop_tests 后端 --samba=模型路径 --stills --captures=输出目录` 生成相同尺寸的导出图，并停留在每个舞姿供系统截图。使用 `python3 benchmark/tests/compare-samba-viewport.py 参考.png 实际.png` 检查轮廓、透明度、颜色和暗部。脚本使用 Pillow，并按截图内嵌的显示器 ICC 配置转换到 sRGB。完整运行命令见[三种接入方式的同帧对照](../../benchmark/samples/surface/README.md#三种接入方式的同帧对照)。

### VideoView

先包含 `<ui/system-support.h>`，通过 `XOS::UI::IsVideoViewSupported()` 判断当前构建是否提供视频控件。禁用控件、缺少 AV 后端或当前系统没有原生 UI 时返回 `XOS::SystemSupport::UNSUPPORTED`。非桌面 `--ui_only=y` 构建只提供支持查询，可独立使用 [AV 模块](../av/README.md#平台与启动检查)。桌面开启控件并设置 `--av_stub=y` 时，`Open*` 会直接将状态置为 `FAILED` 并报告 `AV::Error::Code::UNSUPPORTED`。

`--ui_video=y` 启用 `VideoView` 并让 UI 链接原生 AV。默认关闭，`--ui_only=y --ui_video=n` 可以独立构建 UI。启用时可用 `--audio_ffmpeg_root` 指定目标平台的 FFmpeg SDK。 控件随 UI 支持 macOS AppKit、Windows Win32、Linux X11 和 Wayland。各平台都可以独立选择 CPU 窗口、GPU 窗口和解码策略。

```xml
<VideoView id="player" width="100%" height="360" src="clip.mp4"
           autoplay="false" loop="false" muted="false" object-fit="contain"
           hardware-acceleration="auto" presentation="auto" />
```

`hardware-acceleration="auto"` 或 `"true"` 默认优先硬解，初始化失败时用软解。当控件已挂到明确选择 `RenderMode::CPU` 的窗口，且使用默认的解码设备和 `presentation="auto"` 时，直接在 CPU 解码和绘制，省去每帧从显存回读的开销。单次离屏截图不会切换解码器。`"false"` 或 `"software"` 强制软件解码。`"required"` 要求硬件解码，不可用时通过 `Status().error_` 返回 `UNSUPPORTED`。XML 属性顺序任意。运行中修改此属性时，下一次加载媒体采用新设置。`Status().hardware_device_` 可查看实际使用的解码设备。

C++ 可以调用 `OpenFile(path)`、`OpenMemory(std::move(bytes))` 或 `OpenUrl("https://example.com/clip.mp4")`。网络入口接受可通过 HTTP(S) 读取的单文件媒体。借用内存可用 `OpenMemory(span)`，由控件复制一次以保证异步读取期间有效。已有不可变共享缓冲区可用 `OpenMemory(sharedBytes)`，音频和视频共用原始存储。 `OpenUrl(url, std::chrono::seconds(5))` 可设置单次网络请求超时。

```cpp
auto player = std::make_shared<XOS::UI::VideoView>();
player->SetHardwareAcceleration(XOS::AV::Acceleration::AUTO);
player->SetOnEvent([](XOS::UI::VideoView::Event event, const auto& status) {
    using Event = XOS::UI::VideoView::Event;
    if (event == Event::ERROR) {
        std::cerr << status.error_->message_ << '\n';
    } else if (event == Event::SEEKED) {
        std::cout << std::chrono::duration<double>(status.position_).count() << " s\n";
    }
});
player->OpenFile("clip.mp4");
player->Play();  // Can be requested while loading.
player->Seek(std::chrono::seconds(8));
player->SetVolume(0.65f);
```

`Pause()`、`Stop()`、`Replay()`、`SetMuted()` 和 `SetLooping()` 可连接到宿主现有按钮。通过 `Status()` 读取加载、缓冲、播放位置、时长和错误。订阅 `playback-changed` 可同步进度条，其事件值为当前秒数。把 `Slider` 的 `drag-started`、值变化和 `drag-ended` 对应到 `BeginScrub()`、`ScrubTo()` 和 `EndScrub()`。拖动中持续显示已解码的画面，待解码队列只保留最新位置。

`SetOnEvent()` 在 UI 线程交付一次状态快照，可在回调内关闭或替换来源。监听跨来源保留，传入 `{}` 解除。也可以按事件名用 `AddEventListener` 订阅，或在 XML 中写 `on-buffering="showSpinner"`、`on-buffered="hideSpinner"` 和 `on-buffer-failed="showRetry"`，由 `LayoutOptions::on_event_` 处理。事件值为当前秒数。

| 操作 | UI 事件名 | 对应状态 |
| --- | --- | --- |
| 打开与关闭 | `loading`、`ready`、`closed` | `duration_` 是可选时长，`hardware_device_` 表示实际解码器。 |
| 播控 | `playing`、`paused`、`stopped`、`replayed`、`looped`、`ended` | `loop_count_` 只计自动循环。 |
| 拖动与定位 | `scrub-started`、`seeking`、`scrubbed`、`seeked` | `requested_position_` 是待处理的目标，`position_` 是当前时间。取消的预览不会发出定位完成。 |
| 画面 | `position`、`frame`、`presentation-changed`、`decoder-changed` | `frame_time_` 是当前帧时间戳。路径变更在绘制后通知，解码器切换可检查 `hardware_device_`。 |
| 声音与循环 | `settings-changed` | `volume_`、`muted_`、`looping_` 保留最新设置。 |
| 等待与恢复 | `buffering`、`buffered` | `buffering_` 也适用于打开、暂停定位和拖动。单次操作的网络等待累计达到 120 毫秒后提示，也会报告音频缓冲。 |
| 失败 | `buffer-failed`、`playback-error` | 网络最终失败时依次发出两者，快速失败可直接报错。文件或解析错误只发出后者，通过 `error_->code_` 区分。 |

主动关闭会取消请求，不会触发缓冲失败。拖动中允许打断距离较远的旧请求，松手后优先绘制精确位置。离屏或被遮挡时最多等待 34 毫秒后继续推进播放时钟。

文件与 HTTP I/O、预读和解码在后台执行。离屏宿主可以调用 `PollPlayback()` 推进状态。`SetHardwareAcceleration()` 和 XML 配置选择解码器，`HardwareAcceleration()` 读取下次打开的策略。显式调用 `Open(source, options)` 时传入的选项优先。窗口选择渲染设备，控件按实际目标画布协商输出，支持瓦片录制、裁剪、叠加和混合。

用 `Status().presentation_` 检查当前画面的实际绘制路径。尚未绘制时为 `NONE`。可以同时查看 `Status().hardware_device_` 判断是否使用硬解。

| 实际路径 | 适用条件 |
| --- | --- |
| `SHARED_TEXTURE` | 在当前窗口设备上直接采样兼容的解码表面。 |
| `GPU_COPY` | 在 GPU 上复制或转换到跨设备共享纹理，跳过 CPU 像素回读和上传。 |
| `YUV_UPLOAD` | 软解的 YUV 平面由 Skia 上传。硬解仅在显式选择 `compatible` 时允许回读后上传。 |
| `RGBA` | CPU 窗口、格式不兼容或上传失败时复用 RGBA 缓冲。GPU 窗口绘制这种图像时仍需上传。 |

控件沿用窗口实际选中的渲染后端。`hardware-acceleration="required"` 只要求硬件解码。通过 XML 的 `presentation` 或 C++ 的 `SetPresentationPolicy()` 选择下一次打开时允许的绘制路径。

| XML | `XOS::UI::VideoPresentationPolicy` | 允许的行为 |
| --- | --- | --- |
| `auto`（默认） | `AUTO` | GPU 窗口上的硬解帧只走共享纹理或 GPU 内复制。自动选择的解码器无法共享时，在后台改用软解并恢复播放位置。显式要求硬解时报告 `UNSUPPORTED`。 |
| `compatible` | `COMPATIBLE` | 在 GPU 无法导入时也允许硬解画面经 CPU 回读后重新上传。 |
| `gpu` | `GPU` | 要求硬解，允许共享或 GPU 内复制和转换，禁止 CPU 像素中转。 |
| `direct` | `DIRECT` | 要求硬解并直接采样原始解码表面，只接受 `SHARED_TEXTURE`。 |

例如 `<VideoView src="clip.mp4" presentation="direct"/>`。两种严格模式都要求硬解，与显式软解互斥。无法满足条件时通过 `Status().error_` 和 `playback-changed` 报告 `UNSUPPORTED`。窗口能力在实际绘制时确认，CPU 截图画布也受限制。严格模式下 AV 事件只提供表面，应用主动调用 `ReadRgba()` 仍会读取像素。没有桌面窗口后端的系统通过 `IsVideoViewSupported()` 返回 `UNSUPPORTED`，独立的 AV 设备能力另行查询。

| 窗口后端 | 可共享的硬解画面 |
| --- | --- |
| macOS Metal | VideoToolbox 的双平面 NV12、P010，经 Core Video 纹理缓存直接采样。 |
| Windows ANGLE D3D11 | D3D11VA 在 GPU 上将 NV12 或 P010 数组切片复制到共享纹理，ANGLE 通过 EGL 导入两平面。P010 需要驱动支持 16 位归一化纹理。 |
| Windows 原生 D3D12 | D3D11VA 生成共享 RGBA8，窗口在自身 D3D12 设备上打开 NT 句柄。需启用 `--ui_windows_d3d=y`。 |
| Windows 原生 Vulkan | 通过 Win32 外部内存扩展导入共享 RGBA8。需启用 `--ui_vulkan=y`。 |
| Windows ANGLE Vulkan | ANGLE 提供 `GL_EXT_memory_object_win32` 和所需同步能力时导入共享 RGBA8。 |
| Linux X11 或 Wayland，原生 Vulkan | 通过外部内存、DRM 格式修饰符及外部队列所有权扩展导入 NV12 或 P010 DMA-BUF。需启用 `--ui_vulkan=y`。 |
| Linux X11 或 Wayland，ANGLE Vulkan 或系统 EGL | 通过 `EGL_EXT_image_dma_buf_import` 和相应的格式修饰符扩展导入 NV12 或 P010 两平面。GLES 的 P010 需要 `GL_EXT_texture_norm16`。 |

Windows 的共享 RGBA8 路径处理逐行扫描的偶数尺寸 NV12 和 P010 SDR。旋转视频需要 D3D11 视频处理器支持旋转。P010 转到 RGBA8 时只保留 8 位输出，PQ、HLG 输入不走此转换。现有 Windows 桥接路径有 GPU 复制或转换，选用 `gpu` 可禁止 CPU 中转，`direct` 会返回 `UNSUPPORTED`。显式指定不兼容的解码设备时，默认模式会报告 `UNSUPPORTED`。原生 Vulkan 和 D3D12 需要 Skia 包含对应的 Ganesh 后端。

同帧重复绘制复用已导入的图像。更换 GPU 后，后台可以从保留的硬解帧重新导出纹理，暂停时也能恢复共享。纹理池或同步锁暂时繁忙时，控件保留同一设备上的上一张纹理，最多重试 3 次。等待中的新画面标记为 `NONE`。重试耗尽后遵循选定策略。CPU 窗口可在首次绘制时回读一次，后续帧改由后台准备。

`VideoView` 始终根据画布协商帧格式。监听 UI 状态无需读取像素。使用 `VideoPlayerOptions::on_event_` 时，回调在工作线程执行，`frame_` 可能仅提供 `surface_`，不能假设 `pixels_` 内有 RGBA 数据。关闭或替换源后会丢弃旧会话的后续事件，已进入的回调可以继续执行。详见 [共享视频帧](../av/README.md#共享视频帧)。

### VideoView 播放器示例

在已有桌面 UI 构建中启用 `--ui_video=y` 并配置 FFmpeg。裁剪控件时可用 `--ui_views=video_view,slider,button,file_picker`。只部署 D3D12 和 CPU 时可配合 `--ui_d3d12_only=y --ui_windows_d3d=y --ui_vulkan=n`。

不传参数时，播放器静音循环播放随示例安装的 [afterglow.mp4](../../benchmark/ui/samples/video/afterglow.mp4)。可拖入本地视频、用“打开视频”选择文件，或传入支持 Range 的 HTTP(S) 地址。空格切换播放和暂停，M 切换静音，Ctrl+O 打开文件选择器。裁掉 `file_picker` 后仍可拖入视频。窗口标题显示实际渲染模式、解码设备和视频帧的传输路径。

```sh
xmake build ui_video_demo
xmake run ui_video_demo
xmake run ui_video_demo --cpu
xmake run ui_video_demo /path/to/clip.mp4
```

Windows 示例在编入 D3D12 时默认选择它。也可用 `--dx12`、`--vulkan`、`--angle`（D3D11）或 `--angle-vulkan` 指定后端。对应的 C++ 接口是 `WindowOptions::win32_gpu_`。不设置该字段时，框架按原有顺序尝试可用后端。指定后端失败时窗口可以退到 CPU，`--check` 会报告失败。ANGLE 需要配套的 `libEGL.dll` 和 `libGLESv2.dll`，部分发行版还需同目录的 `vulkan-1.dll`。ANGLE Vulkan 硬解导入还要求 `GL_EXT_memory_object_win32`。

默认请求 GPU 窗口。`--software` 强制软解。`--hardware` 在 GPU 窗口强制硬解和 GPU 内传输，无法共享时报告错误。`--cpu` 默认在 CPU 解码和绘制。只有显式组合 `--cpu --hardware` 才要求 CPU 窗口回读硬解帧。`--memory` 把本地文件读入内存后交给控件。

```sh
xmake run ui_video_demo --dx12 --hardware
xmake run ui_video_demo --vulkan --require-shared
xmake run ui_video_demo --angle --require-shared
xmake run ui_video_demo --cpu --software --snapshot player.png
```

`--check` 验证实际解码和渲染后端，并测量远距离定位、反向微调和连续拖动松手后提交画面的延迟，分别统计四种绘制路径。截图使用 CPU 画布，不能和严格 GPU 传输检查一起使用。在具有 VideoToolbox 和 Metal 的 Mac 上可运行 `xmake run ui_video_tests --metal` 检查画面颜色及设备切换。Linux 可加 `--x11` 或 `--wayland` 验证指定后端。仅有 CPU 版 Skia SDK 的 macOS 构建可配置 `--ui_macos_metal=n`。

使用 `xmake run ui_video_demo --require-shared /path/to/clip.mp4` 强制验证硬解和 GPU 窗口。使用常规帧率的动态视频，检查开始播放后的 24 次画面位置更新、8 个拖动位置和恢复播放后的 12 次更新。期间任何一次提交走 `RGBA` 或 `YUV_UPLOAD` 都会导致检查失败。使用 `--require-direct` 还会拒绝 `GPU_COPY`。这个检查统计应用选择的路径，无法测量驱动内部的拷贝。

在 macOS、Windows 和 Linux 的实际窗口会话中，用同一段本机支持硬件解码的测试视频分别验证独立组合。Linux 的 X11 和 Wayland 会话分别执行。

```sh
xmake test 'ui_video_tests/*'
xmake run ui_video_demo --check --software --cpu clip.mp4
xmake run ui_video_demo --check --software clip.mp4
xmake run ui_video_demo --check --hardware --cpu clip.mp4
xmake run ui_video_demo --check --hardware clip.mp4
```

脚本覆盖四种软硬件组合、CPU 与 GPU 窗口的默认解码策略和强制显存共享。Windows 默认允许 GPU 内复制，可用 `--win32 dx12`、`--win32 vulkan`、`--win32 angle` 或 `--win32 angle-vulkan` 指定测试的 GPU 后端。其他平台默认要求直接共享。可用 `--require-direct` 或 `--allow-gpu-copy` 显式选择。`--all-sources` 会对文件、内存和本机 HTTP 服务执行同一组测试。Linux 可指定 `--x11` 或 `--wayland`。提供可选的 `--av-tests` 路径后，还会将拖动位置与顺序解码的帧时间戳逐个对比。任一组合超时、使用了不允许的路径或未绘制目标帧，脚本都会以非零状态退出。

```sh
python3 benchmark/ui/tests/video-view-gpu-test.py ./ui_video_demo h264.mp4 hevc10.mp4 --av-tests ./av_tests --all-sources
```

`VideoView` 和普通元素共用 Skia 视图树，参与布局、裁剪、透明度和层叠。网络读取等待时保留最后一帧并报告缓冲，加载或播放失败可通过 `Status().error_` 判断原因。

用本机 HTTP 服务验证首屏缓冲、超时、错误区间、短响应和自动重试。可选的 `--seek-clip` 需要一段带索引的 MP4，建议至少 2 MiB，确保跳到四分之三处时需要读取新的字节范围。该项还会测试拖动时缓冲恢复、失败保留画面和取消阻塞读取。

```sh
python3 benchmark/ui/tests/video-view-http-test.py ./ui_video_tests --weak --sound --seek-clip h264.mp4
```

Linux 链接 Xlib、Xlib-xcb、XInput（libXi）、XCB、XCB RandR、XCB Present、XCB Sync、XCB Render、EGL、GLESv2、Wayland client、Wayland cursor、Wayland EGL、xkbcommon、Fontconfig、FreeType 和 Expat。Ubuntu 的 UI 构建需要 `libxi-dev` 和 `libxcb-sync-dev`，Linux 的 `ui_tests` 还需要 `libxtst-dev`。通过 `ui_demo --x11` 或 `ui_demo --wayland` 可强制使用指定后端。Windows 可通过 `--ui_expat_root` 使用已有的 Expat SDK。将 `--ui_only=y` 换成 `--ui=y` 可在完整项目内构建 `ui`。

Linux 构建检测到目标的 `glib-2.0` 时，会把默认 GLib 主上下文的描述符和超时纳入 X11、Wayland 原生等待。Wayland 先完成或取消当前读取，再派发 GLib 回调。未提供 GLib 的构建继续使用原生 `poll`。用 `xmake run ui_tests --linux-event-poll` 验证描述符唤醒、超时和回调顺序。

每个窗口在创建时通过 `WindowOptions::render_mode_` 单独选择渲染后端。默认请求 `RenderMode::GPU`，需要 CPU 时设置为 `RenderMode::CPU`。原生提交回调的 `FrameSubmission::render_mode_` 报告实际后端。

聊天示例接受 `--renderer cpu` 和 `--renderer gpu`，可追加 `--layered` 体验逐像素透明窗口。

Win32 GPU 透明窗口使用 `WS_EX_NOREDIRECTIONBITMAP`，只选择支持预乘 Alpha 的呈现路径。ANGLE 需要提供 DirectComposition EGL 窗口表面，原生 Vulkan 需要驱动支持预乘 Alpha 的交换链，原生 D3D12 直接使用预乘 Alpha 的 DXGI 合成交换链。CPU 模式使用 `WS_EX_LAYERED` 与 `UpdateLayeredWindowIndirect`。GPU 透明窗口按窗口区域命中鼠标。 [DXGI 合成交换链](https://learn.microsoft.com/en-us/windows/desktop/api/dxgi1_2/nf-dxgi1_2-idxgifactory2-createswapchainforcomposition) [Win32 高性能透明窗口](https://learn.microsoft.com/en-us/archive/msdn-magazine/2014/june/windows-with-c-high-performance-window-layering-using-the-windows-composition-engine)

普通 D3D12 窗口使用宿主 HWND 的 DirectComposition 底层目标。Skia、DXGI 交换链与嵌入的 `NerionView` 共享同一条 GPU 队列。尺寸改变时按客户区物理像素创建新交换链。不透明窗口任一方向扩大时，先等待覆盖新增区域的画面就绪。旧画面足以覆盖缩小后的窗口时，绘制可以异步提交。旧内容保留到下一次同尺寸提交，或在停止缩放约 120 毫秒后解除。透明窗口只显示当前内容，避免透出上一帧。性能和屏幕边缘检查见[候选版本验收](commercial-checks.md)。

使用 Ganesh Direct3D SDK 和 `--nerion_backends=d3d12 --ui_windows_d3d=y` 构建。`xmake run ui_nerion_tests d3d12-window` 和 `xmake run ui_nerion_tests d3d12-layered` 分别验证普通和透明窗口的帧节奏、后端选择与调整尺寸后的高质量渲染。

Windows 上，CPU 和 DirectComposition 窗口在系统计算新客户区时先按目标尺寸绘制，保留桌面上当前的完整画面。系统应用新位置后，框架核对尺寸和 DPI 再提交。自绘控件应使用绘制回调提供的边界，预绘期间原生 `GetClientRect` 仍可能是旧尺寸。子窗口交换链需要实际客户区尺寸，继续在尺寸生效后绘制。

## 组件调试台

`ui_gallery` 在一个原生窗口里展示当前公开的组件。左侧按组件名、类别或 XML 别名搜索，中间直接操作控件。顶部可选择跟随系统、浅色或深色。右侧可输入逻辑像素、百分比或 `auto` 调整当前组件宽高，查看布局后的实际尺寸与事件值。原生弹窗、SVG、Lottie 和 5 万行虚拟列表可在各自的样例中试用。

```sh
xmake build ui_gallery
xmake run ui_gallery
xmake run ui_gallery --check
```

默认请求 GPU 渲染，窗口顶栏显示实际使用的后端。`--cpu` 强制使用 CPU，Linux 可用 `--x11` 或 `--wayland` 选择桌面后端。用 `--component TextField` 启动时可直接打开输入框样例。样例的 XML、主题和控件定义位于 [benchmark/ui/samples/gallery](../../benchmark/ui/samples/gallery)。

## 设计稿的颜色、描边与图层

单色背景直接使用 `SetBackground`。需要多个画笔时，`SetBackgroundFills` 按从底到顶的顺序替换填充。渐变坐标相对当前组件宽高归一化，允许超出边界。第三个点 `axis_` 控制第二根轴。连续相同的位置可以产生硬切，单个色标按纯色绘制。色标位置须在 0 到 1 之间且不可递减。校验失败保留原有画笔。空列表恢复原有纯色。仅在样式变更时设置画笔，缩放后复用已经编译的渐变。

```cpp
using namespace XOS::UI;
card->SetBackgroundFills({
    {.color_ = 0xff111827},
    {.kind_ = BackgroundFill::Kind::RADIAL,
     .from_ = {0.18f, 0.12f}, .to_ = {0.94f, 0.12f}, .axis_ = SkPoint{0.18f, 1},
     .stops_ = {{0, 0xff3469bc}, {0.45f, 0x66246bd3}, {1, 0x00246bd3}}}
});
card->SetOutlineStrokes({
    {.width_ = 1, .paint_ = {.color_ = 0x55ffffff}, .align_ = OutlineStroke::Align::INSIDE}
});
```

| 效果 | 接口 | 使用范围 |
| --- | --- | --- |
| 复杂填充 | `BackgroundFill::Kind` | SOLID、LINEAR、RADIAL、ANGULAR、DIAMOND，画笔透明度和混合模式 |
| 多重描边 | `SetOutlineStrokes` | 内、居中、外描边。虚线接受成对的正数长度与相位。不会扩大布局或点击范围，祖先仍可裁剪 |
| 几何裁剪 | `SetClipPath`、`ClearClipPath` | 使用本地逻辑坐标的 SkPath，同时影响子树绘制和命中。尺寸变化时根据需要更新路径 |
| 透明度蒙版 | `SetAlphaMask` | 使用局部 SkShader 的 Alpha，传空指针移除。只影响绘制 |
| 图层合成 | `SetLayerBlendMode`、`SetLayerBlur` | 模糊本组内容，限制在绘制范围内。XML 使用 `layer-blur`，取值 0 至 64 或 none。`SetBackdropBlur` 采样先前绘制的背景 |
| 排版 | `letter-spacing`、`line-height` | Label、TextField 和 RichText 支持逻辑像素与 normal。行高还接受相对字号的百分比 |
| 图片 | `ImageView::SetFit`、`SetObjectPosition`、`SetColorFilter` | object-fit 支持 contain、cover、fill、tile。位置取 0 到 1，默认居中 |

复杂合成可能引入离屏图层。仅在需要时设置模糊、遮罩或非默认的混合模式。图层效果作用于 Skia 绘制树，操作系统独立合成的 WebView 需要在相应平台单独验证。

### CPU 和 GPU 的一致性回归

颜色、渐变、描边、蒙版、滤镜、文本和图像共用组件接口。窄过渡或重合色标在 32 个色标以内优先走共用浮点插值，其他渐变沿用 Skia。着色器绑定在样式上，尺寸变化只调整局部矩阵。图层或描边使用目标颜色时，上层分块缓存会绕过隔离绘制，避免在透明底上做混合。

```sh
xmake build ui_update_tests
xmake build ui_motion_tests
xmake build ui_tests
xmake run ui_update_tests
xmake run ui_update_tests --parity
xmake run ui_motion_tests --native cpu
xmake run ui_motion_tests --native gpu
xmake run ui_tests --native-web-view --cpu
xmake run ui_tests --native-web-view
```

`--parity` 需要图形桌面。它先检查真实的 Ganesh 上下文和提交模式，检测到软件回退就失败。默认比较同一棵组件树在 BGRA、RGBA 软件表面和 GPU 离屏表面的像素，启用 Image 与 Label 时覆盖 34 个场景。每个场景按 CPU、GPU、GPU、CPU 顺序绘制，同一后端的两次结果要求逐字节相同。操作系统单独合成的 WebView 另用上面的实窗测试。可选的 NerionView 依赖共享 GPU 宿主。

`scene` 每行记录 CPU 像素格式、场景、有效像素数、峰值、平均误差、超过 3 的像素数和超过场景门限的像素数。比较预乘通道，取每像素最大差。普通填充上限 3，滤镜和图像上限 8。几何抗锯齿、阴影或字形的边缘允许更大差值，超过 8 的部分不得超过 CPU 参考像素与 3 × 3 邻域的最大通道差，峰值上限 96。有效区域平均误差不得超过 3。这些是回归标准，保留原始偏差供人工复核。测试回读不会进入正常渲染循环。

可选的样本包解压后，`ui_update_tests --parity probes.txt points.txt` 追加全部 64 × 48 渐变和 PNG 内部点对照。渐变全像素和参考点的 CPU 与 GPU 误差上限均为 3，参考点还要求两端对 PNG 的判定一致。PNG 本身的超差单独报告。`--figma probes.txt` 和 `--reference points.txt` 可在没有桌面时仅执行 CPU 检查。

在 Linux 上分别指定 `ui_update_tests --parity --x11` 和 `ui_update_tests --parity --wayland`。可在参数后追加两个样本路径。`ui_motion_tests --native cpu` 与 `ui_motion_tests --native gpu` 也接受这两个后端选项。WebView 使用 `ui_tests --native-web-view x11` 或 `ui_tests --native-web-view wayland`，追加 `--cpu` 验证软件渲染。

## 设计稿预览与像素对照

[五张原生画板](../../benchmark/ui/samples/figma/README.md)可用 `xmake run ui_figma --blender` 打开。预览标题显示当前提交帧的实际渲染方式。`--resize` 在 CPU 和 GPU 上使用同一组尺寸，macOS 还可以用 `--fullscreen` 校验原生全屏切换。参见[动画与生命周期](component-api.md#动画与生命周期)和[自动绘制优化](component-api.md#自动绘制优化)。

`ui_design_preview` 自带原创的 Proof Desk 桌面样例，包含 SVG、主题、渐变、文件名输入和像素倍率下拉选择。默认在原生窗口中打开，可以调整窗口大小和复制规格。通过 `--layout` 和 `--theme` 可以预览自己的 XML。如果布局使用相对资源路径，以布局文件所在目录为准。

```sh
xmake build ui_design_preview
xmake run ui_design_preview
xmake run ui_design_preview --layout layout.xml --theme theme.xml --size 1040 620
xmake run ui_design_preview --layout layout.xml --theme theme.xml --size 1040 620 \
  --scale 2 --png actual.png --compare figma-export.png diff.png --tolerance 4
```

在 Figma 中导出同一状态、同一逻辑尺寸和倍率的 sRGB Frame PNG。预览工具将逻辑尺寸交给 Yoga，用 Skia 绘制对应倍率的客户区截图。对照输出会报告发生差异的物理像素数、每通道最大偏差和差异包围盒，并在 `diff.png` 中用洋红色标出超差像素。默认逐通道精确比较。`--tolerance` 可容许小量色差，范围为 0–255。参考和实际分别转换为 8 位预乘 sRGB，尺寸必须一致。返回码 `0` 表示导出成功或对照通过，`1` 表示输入及执行错误，`2` 表示对照存在超差像素。真实交互和原生 GPU 输出通过窗口模式验证。 [Figma 导出设置](https://help.figma.com/hc/en-us/articles/13402894554519-Export-formats-and-settings-for-static-designs)

`xmake run ui_design_preview --dashboard` 打开用同一引擎实现的 Themesberg Overview 样例，包含可搜索的三组数据、可折叠的销售菜单和客户区滚动。用 `--dashboard --smoke` 验证原生提交、搜索撤销和导航。画板来源和像素对照命令见 [设计稿验收记录](../../benchmark/ui/samples/design/dashboard/design-qa.md)。

## 桌面聊天示例

```sh
xmake build ui_chat_demo
xmake run ui_chat_demo
xmake run ui_chat_demo --preview /tmp/tide.png
xmake run ui_chat_demo --check
xmake run ui_chat_demo --stress
xmake run ui_chat_demo --benchmark
xmake run ui_chat_demo --benchmark-native
xmake run ui_tests --benchmark-dense
xmake run ui_chat_demo --locale en-GB --frameless
```

「潮汐」使用本地示例数据，支持会话搜索、未读筛选、滚动消息、保留各会话草稿和发送。布局、主题和生成的虚构头像位于 `benchmark/ui/samples/chat/assets`。`xmake run ui_chat_demo --stress 50000` 打开会话和当前聊天记录各 5 万条的交互窗口。省略数量时装入各 20 万条。预览命令用 Skia 绘制原生窗口使用的同一棵组件树。

窗口默认请求 GPU 栅格化。设置 `WindowOptions::render_mode_ = RenderMode::CPU` 时，窗口直接创建 Skia 光栅表面，不初始化 GPU 渲染后端。聊天样例接受 `--renderer cpu` 或 `--renderer gpu`。GPU 模式按平台选择直接呈现路径。

- Windows 依次尝试 ANGLE Vulkan、ANGLE D3D11、原生 Vulkan 和原生 D3D12。将同一架构、同时支持 Vulkan 和 D3D11 的 `libEGL.dll`、`libGLESv2.dll` 放在可执行文件旁。启用原生 Vulkan 需要带 Ganesh Vulkan 的 Skia 和 `--ui_vulkan=y`。启用原生 D3D12 需要带 Ganesh Direct3D 的 Skia 和 `--ui_windows_d3d=y`。启用 NerionView 且选择 `--nerion_backends=d3d12` 时，GPU 窗口直接选择 D3D12，使宿主和嵌入渲染器可以共享队列。
- Linux X11 和 Wayland 首先尝试原生 Vulkan，其次是 ANGLE Vulkan。将支持相应显示协议的 ANGLE `libEGL.so` 和 `libGLESv2.so` 放在可执行文件旁的 `angle/` 目录。原生 Vulkan 同样使用 `--ui_vulkan=y`。两者不可用时保留系统 EGL，再回退到 CPU。X11 用 Present MSC 驱动帧回调，Wayland 由 `wl_surface.frame` 驱动。
- macOS 直接用 Skia Metal 提交纹理。Metal 不可用时使用 CPU。

GPU 窗口直接提交原生缓冲，瓦片保留在当前 GPU 上下文内。原生基准检查实际渲染模式和零窗口像素回读。

## 窗口样式与交互

```cpp
auto main = app->OpenWindow({
    .title_ = "撰写",
    .width_ = 900,
    .height_ = 620,
    .borderless_ = true,
    .min_width_ = 560,
    .min_height_ = 360,
});

WindowOptions palette{
    .title_ = "工具",
    .width_ = 280,
    .height_ = 420,
    .resizable_ = false,
    .draggable_ = false,
    .owner_ = main,
};
palette.SetRole(WindowRole::TOOL);
auto tool = app->OpenWindow(palette);
if (tool && tool->GetRole() == WindowRole::TOOL) {
    static_cast<void>(tool->BringToTop());
}
```

在创建窗口前选择角色。默认的 `WindowRole::NORMAL` 使用系统的普通窗口行为。`WindowRole::TOOL` 用于工具面板。声明式写法为 `Builder::Window("工具").Role(WindowRole::TOOL)`。原来的 `.tool_window_ = true` 仍然可用。模态对话框、Alert 和原生下拉窗口自动获得工具角色。工具角色与置顶、键盘焦点是独立选项。

| 平台 | 工具窗口的处理 |
| --- | --- |
| Windows | 创建时使用 `WS_EX_TOOLWINDOW`，不设置 `WS_EX_APPWINDOW`，避免单独显示任务栏按钮和 Alt+Tab 项。 |
| macOS | 使用 `NSPanel`，从窗口菜单和普通窗口循环中排除，保留应用本身的 Dock 图标。 |
| X11 | 区分工具、对话框和下拉菜单，向窗口管理器请求跳过任务栏和工作区分页器。 |
| Wayland | 下拉菜单使用 `xdg_popup`，有父窗口的对话框声明所属关系。独立工具窗没有通用的任务栏隐藏协议时沿用桌面默认行为。 |

`WindowOptions` 支持初始客户区尺寸、无边框、工具窗、移动、调整尺寸、关闭策略和所属窗口。尺寸使用逻辑像素。最大或最小值为零时交给平台决定。初始尺寸会夹在有效的上下限之间。所属窗口关闭时会销毁其工具窗。用 `SetCloseHandler` 可以在有未保存内容时拒绝用户关闭，应用仍可通过 `Close()` 结束窗口。

`WindowOptions::layered_ = true` 启用无边框逐像素透明窗口，支持 Skia 绘制的圆角、半透明区域和自定义外形。AppKit 通过系统合成透明的 CPU 帧或 Metal 纹理。Windows CPU 位图的完全透明像素可让鼠标命中下方的窗口，因此拖动或缩放区域应保留可命中的像素。Windows GPU 合成后端按窗口区域命中。通过 `xmake run ui_chat_demo --layered` 体验，或追加 `--preview FILE` 导出带 Alpha 的预览。 [AppKit 窗口透明度](https://developer.apple.com/documentation/appkit/nswindow/isopaque) [Microsoft Win32 分层窗口](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#layered-windows)

### 系统窗体材质

在窗口创建前调用 `.Glass()` 就会请求普通窗体材质。`.Glass(UI::WindowBackdrop::SIDEBAR)` 指定侧边栏材质。保留根布局的透明或半透明区域才能看到系统背景。CPU 和 GPU 使用同一套配置，应用无需判断操作系统。

```cpp
#include <ui/ui.h>
namespace UI = XOS::UI::Builder;

int main() {
    return UI::Window("工具", 900, 600)
        .Glass(UI::WindowBackdrop::SIDEBAR)
        .Content(UI::Column().Background("#40ffffff").Padding(20)
                     .Children(UI::Text("工具")))
        .Show();
}
```

同样的内容可用 `Window::Xml` 或 `Window::File` 加载。

```xml
<Column window-backdrop="sidebar" background="#40ffffff" padding="20">
  <Text text="工具"/>
</Column>
```

| 角色 | XML | 用途 |
| --- | --- | --- |
| `NONE` | `none` | 关闭系统材质 |
| `WINDOW` | `window` | 普通窗口，调用 `.Glass()` 时的默认值 |
| `SIDEBAR` | `sidebar` | 侧边栏 |
| `TRANSIENT` | `transient` | 临时面板 |
| `TABBED` | `tabbed` | 多标签窗口 |
| `GLASS` | `glass` | 窗后实时磨砂玻璃，支持时使用原生材质 |

在创建窗口前调用 `.FrostedGlass()`，或设置 `WindowOptions::backdrop_ = WindowBackdrop::GLASS`。XML 根节点可写 `window-backdrop="glass"`。调用 `.FrostedGlass(false)` 可覆盖 XML 请求。运行 `ui_gallery --backdrop glass` 查看标题栏和侧栏，增加 `--cpu` 切换到 CPU。需让目标区域保留透明度。

Windows 优先请求 DWM Desktop Acrylic。兼容路径动态查询 User32 的未公开模糊策略，接受请求时返回 `WIN32_ACCENT`。实际显示受系统版本、合成和透明度设置影响。使用 macOS 26 SDK 编译并在 macOS 26 以上运行时使用 `NSGlassEffectView`，其余使用 `NSVisualEffectView`。Wayland 优先请求 ext-background-effect-v1，其次 KDE blur，X11 检测 KDE 模糊属性。通过 `GetBackdropState().provider_` 查询安装结果，`IsFallback()` 为真时应绘制不透明背景。

未指定时默认关闭。XML 属性只接受未挂载的根节点。`.Glass(...)` 显式覆盖布局声明，包括 `.Glass(UI::WindowBackdrop::NONE)`。也可直接传 `WindowOptions::backdrop_`，非空角色优先于布局。`ElementHost::OpenWindow` 在创建原生窗口前读取该声明。`ElementHost::Attach` 接入已有的原生窗口，保留创建时的材质。修改已挂载节点的材质会返回失败。

`window->GetBackdropState()` 同时返回请求角色 `requested_`、后端安装的角色 `effective_`、提供者 `provider_` 和客户区透明标志 `transparent_`。`IsFallback()` 表示请求过材质但未能安装。已有的 `GetBackdrop()` 等于 `effective_`。用户的辅助功能、系统节能设置及桌面合成器仍可将材质显示为实色。调用方可在回退时选用不透明的主题色。

| 平台 | 提供者与行为 |
| --- | --- |
| macOS | `APPKIT` 使用 [NSVisualEffectView](https://developer.apple.com/documentation/appkit/nsvisualeffectview) 的窗口、侧边栏和弹出面板材质。保留系统按钮和原生缩放。 |
| Windows | `DWM` 在支持的系统上选择 [Mica、Desktop Acrylic 或 Mica Alt](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwm_systembackdrop_type)。显式 `layered_` 优先，保留逐像素透明。 |
| X11 | `X11_KDE` 要求合成器公布 [KWin 模糊属性](https://github.com/KDE/kde-workspace/blob/master/kwin/effects/blur/blur.cpp)，且有 ARGB visual。创建时请求整窗模糊，玻璃本身不移除标题栏。 |
| Wayland | 有模糊能力时优先用 [ext-background-effect-v1](https://wayland.app/protocols/ext-background-effect-v1)（`WAYLAND_EXT`），其次使用 [KDE blur](https://wayland.app/protocols/kde-blur)（`WAYLAND_KDE`）。协议或能力发生变化时刷新已打开的窗口。 |

Linux 将各角色映射到合成器的整窗模糊。不支持材质时保留普通背景或显式指定的透明模式。玻璃与自定义标题栏分别配置。应用绘制的局部背景滤镜与系统桌面材质彼此独立。

运行 `xmake run ui_gallery --backdrop sidebar` 可在组件调试台查看效果。追加 `--cpu` 可验证 CPU 绘制。macOS 可用 `xmake run ui_tests --native-appkit-visual-effects` 检查材质层、原生窗口按钮、外观切换和调整大小。Windows 用 `xmake run ui_tests --native-win32-window` 检查 DWM 材质和最大化后的原生提交。

X11 使用 ARGB32 visual，需要由桌面合成器混合透明区域。Wayland 使用预乘 ARGB8888 共享缓冲，或直接交换带八位 Alpha 的 EGL 缓冲。GPU 直呈不可用时，CPU 后端仍提交带 Alpha 的帧。Linux 原生套件检查 X11 缩放前后的透明像素、Wayland CPU 共享缓冲的 Alpha，以及 Weston 下 CPU 和 GPU 窗口的帧提交。 [X11 合成管理器规范](https://specifications.freedesktop.org/wm/latest/ar01s08.html) [Wayland 共享缓冲协议](https://wayland.freedesktop.org/docs/html/apa.html)

`xmake run ui_tests --native-appkit-layered` 验证单窗口显式选择 CPU、其他窗口默认使用 GPU，以及透明窗口在缩放前后的原生提交。

CPU 和 GPU 使用相同的窗口尺寸检查。拿到绘制表面后先核对物理宽高，提交前再核对物理尺寸、逻辑视口和缩放比例。过期帧会被丢弃，等待正确尺寸重绘。拖动时尺寸变更可以立即绘制，已经申请的动画节拍继续生效。后台窗口、最小化窗口或合成器阻塞时，提交时间仍受平台调度影响。

X11 在每批事件结束后按最新尺寸绘制。支持 SYNC 扩展时，可调整尺寸的普通窗口会公布 `_NET_WM_SYNC_REQUEST_COUNTER`，收到窗口管理器的同步请求及对应的 `ConfigureNotify` 后，在匹配尺寸的画面提交成功时更新计数器。没有 SYNC 扩展时仍按事件批次重绘。可在独立 X 服务器上运行 `xvfb-run -a /path/to/ui_tests --native-x11-resize-burst` 检查连续变向和最终计数值。

Wayland 及时确认配置，按最新的逻辑尺寸和缩放比例准备缓冲区。共享缓冲区全部占用时，窗口等待释放再重绘。外部渲染器在取得显示回调后才更新视口，避免仅请求时钟的提交拉伸旧画面。

Win32 在 `WM_PAINT` 中布局、绘制和提交普通或分层窗口。只改变窗口位置时，普通静态场景可沿用已提交画面。含 WebView、浮层或焦点控件的场景仍会更新屏幕位置。在系统拖动循环中，尺寸变化会立即请求绘制，提交前再次核对实际客户区尺寸。松手时如果最后一帧还未提交，窗口会补绘。ANGLE 和 Vulkan 的 GPU 子窗口收到尺寸变化后随客户区调整，交换链在随后绘制时更新。子窗口有待绘制区域时，合并到主窗口下一次 `WM_PAINT`。空的内部绘制请求不会单独触发帧提交。GPU 上下文或绘制表面失效时，先释放该后端，再通过一轮新的 `WM_PAINT` 尝试优先级中的下一项。常规动画仍由 DXGI 的垂直空白信号驱动。应用定时器和帧调度接入 `common/thread/backend/windows/run-loop.h`，因此只分发 Win32 消息的宿主循环也能推进应用工作。绘制前检查逻辑视口、方向和 Yoga 的布局脏标记，纯绘制更新跳过布局。 [Win32 绘制消息](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-paint)

Windows 下可以用 `xmake run ui_tests --native-win32-window` 单独验证普通窗口、分层窗口、宿主消息循环和焦点切换。存在 ANGLE 或 Vulkan 绘制子窗口时，测试会在绘制前核对其尺寸，检查空的内部绘制和真实暴露分别触发零次和一次提交，再销毁子窗口并验证同一个主窗口能恢复提交。有 DXGI 输出时，测试会让一次垂直空白等待报告失败，只分发 Win32 消息，验证待重绘画面能通过 `WM_PAINT` 提交、失效回调及时释放，以及 `WM_DISPLAYCHANGE` 后能重新取得 DXGI 节拍。完整的 `xmake run ui_tests --native` 还会校验 DXGI 正常显示回调。`xmake run ui_tests --native-gpu` 另外验证在 GPU 绘制中关闭所有者并进入嵌套事件循环时，原生绘制资源会保留到当前帧退出，随后按子窗口、所有者的顺序释放。 [DXGI 垂直空白等待](https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgioutput-waitforvblank)

`--native-win32-window` 也会验证滚轮位置从屏幕坐标转换到逻辑坐标、取消捕获后丢弃对应的抬键，以及自定义拖动区域把原始按下坐标交给系统标题栏。滚轮测试读取当前系统设置。 [Win32 鼠标捕获状态](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-capturechanged)

普通主窗口设置 `WindowOptions::custom_title_bar_ = true` 可以统一启用自定义标题区。macOS 保留有框窗口、AppKit 系统按钮和原生缩放，使用 `GetTitleBarButtonsBounds()` 查询按钮占用的客户区逻辑矩形。Windows、X11 和 Wayland 请求客户端绘制标题栏，应用负责放置标题和按钮，保留原生拖动与边缘缩放。按 `GetAppearance().client_title_bar_required_` 及外观变化通知决定是否显示自绘按钮，Wayland 的最终装饰归属由合成器协商。Windows 允许分层窗口同时使用自绘标题栏。其他后端的分层窗口、工具窗、定位弹出窗或显式隐藏系统按钮时继续使用原有底层选项，与此快捷开关冲突会导致创建失败。默认窗口样式不变。

在 `WindowOptions` 中用 `closable_`、`minimizable_` 和 `maximizable_` 分别控制用户关闭、最小化和最大化，普通主窗口默认均允许。`resizable_ = false` 同时禁止最大化。只禁止最大化时保留 `resizable_ = true`。绑定 `window-action` 的控件自动遵守窗口权限。关闭限制适用于用户请求，应用仍可调用 `Window::Close()` 结束窗口。

四个桌面后端共用 `Window::AllowsFrameAction` 和 `Window::HasCaptionButtons`。将 `WindowControls::Attach(root)` 绑定到含有空横排容器 `frame-controls` 的布局，在初始显示和窗口状态变化时调用 `Sync(window, dark)`。可选的 `native-inset` 容器为 AppKit 左侧按钮预留空间。不可用的操作置灰，三项都不可用时隐藏整组。工具窗、模态对话框和定位弹窗不显示按钮组，应用可在内容中提供确认和取消按钮。

自绘窗口可以在挂载前或运行时调用 `WindowControls::SetLayout`。每个实例单独保存配置，修改尺寸会保留已有按钮和回调。也可以用 `AttachTo(slot)` 直接传入空的 `ElementGroup`，省去查找 ID 的步骤。

```cpp
XOS::UI::WindowControls controls;
controls.SetLayout({
    .width_ = 36, .height_ = 43, .gap_ = 0,
    .icon_size_ = 8.8f, .radius_ = 0, .icon_offset_y_ = 2.5f
});
controls.AttachTo(slot);
controls.Sync(window, dark);
```

以上尺寸均为逻辑像素。将容器贴紧右上角，高度与标题栏相同，间距和圆角取零，悬停背景就会一直铺到边缘。图标中心在距顶 24 的位置。左侧工具按钮宽 28、间距 8 时，最后一个工具按钮与系统按钮容器之间留 4，两组的图标中心距就是 36。用 `controls.GetLayout().StripWidth()` 获取整组宽度。若想让每个按钮独立显示圆角背景，可以设置宽高 28、间距 8、圆角 8，并让父容器垂直居中。

Win32 同步限制窗口样式、系统命令和标题栏双击。macOS 保留 AppKit 按钮的位置和原生缩放行为。X11 发送 Motif 装饰和操作提示，Wayland 协商客户端装饰。Linux 服务端标题栏的按钮和系统快捷键由窗口管理器或合成器决定。

自绘标题栏可在 XML 中加 `window-drag="true"`。子元素用 `window-drag="false"` 排除拖动区域，用 `window-drag="auto"` 恢复继承。内部控件优先处理点击，未消费的主键按下才会进入平台的窗口移动操作。自定义拖动代码也可在同一个按下事件中直接调用 `Window::BeginMove()`。`draggable_ = false` 关闭应用提供的拖动。Wayland 在同一次配置中应用尺寸、最大化状态和装饰模式。普通的可缩放客户端装饰窗口把边缘按下交给合成器，弹出层、最大化及全屏窗口不触发边缘缩放。Wayland 工具窗通过 xdg-shell 所属关系实现，未显式给出所属窗口时使用本应用最近打开的普通窗口。合成器仍决定服务端装饰、系统快捷动作及任务栏显示。

Windows 的框架自绘窗口使用抗锯齿圆角、顶部渐变高光和外阴影。普通自绘主窗口在 Windows 11 上优先请求 DWM 圆角，较早版本使用带透明通道的 Skia 表面。最大化时去掉圆角和阴影。Windows 下的下拉菜单、工具窗和模态弹窗统一使用透明合成，不显示系统标题栏和三枚窗口按钮。非激活下拉菜单仍由所属窗口处理键盘输入。模态弹窗可在内容中提供确认、取消等操作，并用 `window-drag="true"` 标注可拖动的区域。显式分层窗口保留内容透明度。窗口内浮层复用边缘和阴影绘制，范围受所属窗口裁剪。外部渲染器管理的窗口不参与这套绘制。

macOS 的有框窗口可以设置 `extend_content_into_titlebar_ = true`。内容可延伸到标题区，AppKit 继续绘制标准窗口按钮、圆角和阴影。自定义标题区需要为系统按钮预留空间。

X11 无边框窗口的边缘和四角预留 6 个逻辑像素用于调整尺寸。开启 `resizable_` 时，框架通过 EWMH 把拖动交给窗口管理器，尺寸上下限沿用窗口的 `WM_NORMAL_HINTS`。窗口管理器未声明该能力时，边缘按下仍按客户区事件处理。`--native-x11-window` 在 Openbox 下验证边缘缩放、尺寸上限和固定窗口的边缘点击。 [EWMH 移动和缩放协议](https://specifications.freedesktop.org/wm/latest-single/)

自绘标题栏按钮可在 XML 中设置 `window-action="close|minimize|maximize|toggle-maximize|restore|bring-to-top"`。`toggle-maximize` 由平台处理最大化与还原切换，macOS 沿用系统缩放动画。C++ 可直接调用 `RequestClose()`、`Minimize()`、`Maximize()`、`Restore()` 和 `BringToTop()`。DOM 点击事件可以取消默认操作，关闭请求仍经过窗口的关闭策略。

AppKit 无边框窗口关闭系统阴影和描边，包括开启 `resizable_` 的窗口。客户区保留组件通过 Skia 绘制的边框样式。

`BringToTop()` 请求一次提升。AppKit、Win32 和 X11 支持用 `SetAlwaysOnTop(bool)` 设置持续置顶，也可以在创建窗口时设置 `WindowOptions::always_on_top_`。Wayland 上的一次提升和从最小化恢复由可选的 xdg-activation 协议交给合成器决定，持续置顶会返回 `false`。 [Wayland xdg-activation 协议](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/xdg-activation/xdg-activation-v1.xml)

给窗口同时设置 `modal_ = true` 和 `owner_`，可以在它打开时暂停所属窗口及其其他从属窗口的组件输入。嵌套对话框以当前模态窗口为所属窗口。关闭对话框后恢复输入。AppKit 保留所属窗口在系统点击命中中的可见区域，由应用在分发前消费已命中该窗口的输入。Wayland 在合成器提供 `xdg_wm_dialog_v1` 时声明模态关系，客户区输入由框架拦截。

通过 `app.OpenWindow({.title_ = "Settings", .modal_ = true, .owner_ = parent})` 创建模态工具窗口。用 `IsModal()` 查看自身的模态属性，用 `IsInputBlocked()` 查看当前是否被其他模态窗口阻止交互。模态窗口继续使用应用的事件循环。

```sh
xmake run ui_demo --borderless
```

### 窗口间消息

用 `SetWindowMessageHandler` 给指定窗口注册接收函数。消息包含应用定义的 ID 和可选的 `std::any` 数据，通过 `std::any_cast` 读取。

```cpp
constexpr std::uint64_t kRefresh = 1;
window->SetWindowMessageHandler([&](const WindowMessage& message) {
    if (message.id_ != kRefresh) {
        return false;
    }
    if (const auto* section = std::any_cast<std::string>(&message.data_)) {
        RefreshSection(*section);
        return true;
    }
    return false;
});
const bool queued = window->PostWindowMessage({kRefresh, std::string("settings")});
```

`SendWindowMessage` 同步执行 `OnRecvMessage` 并返回处理结果。`PostWindowMessage` 把数据交给应用事件循环，返回是否入队，窗口关闭后跳过尚未投递的消息。两个接口均在同一进程的 UI 线程调用。原生投递可用 `xmake run ui_tests --native-window-messages` 验证。

### UI 线程任务

`Application::Create()` 在 UI 线程建立 Common 的 `EventLooper::Mode::HOST`，也可以复用调用方已经建立的 Host 循环。macOS 由 AppKit 驱动 Common 的 Core Foundation 任务源。Windows 使用 Common 的 Win32 消息泵。Linux 的 X11 和 Wayland 把 Common 任务描述符纳入原生等待。

在 UI 线程取得 `app->GetTaskRunner()` 后，可以把句柄交给工作线程，通过 `TryPost()`、延迟投递或 `Common::PostTaskAndReply()` 把结果交回 UI 线程。队列满时，`TryPost()` 返回 `false`，任务仍由提交方持有，可稍后重试。复用调用方的 Host 循环时，调用方应让循环活到 `Application` 销毁以后。

UI 与工作线程之间通过任务传递数据。工作线程处理独立的数据，窗口和组件只在 UI 任务中访问。回调引用可能先关闭的窗口或组件时，捕获其弱引用并在执行时检查。需要后台计算后接着更新 UI 时，用 `Common::PostTaskAndReply()` 把回复投递到原来的 UI 序列。

用 `xmake run ui_tests --native-task-loop` 验证启动、延迟唤醒、跨线程取消、任务回复和关闭。测试还会填满队列，核对四个工作线程重试后每条任务都按各自的投递顺序执行一次，并检查 UI 定时器和帧提交。Linux 下可追加 `x11` 或 `wayland`。

## 使用 XML 写界面

`OpenLayoutWindow()` 先读取主题并构建组件树，再打开原生窗口。返回的场景提供 `GetWindow()` 和按 ID 查找的 `Find<T>()`。窗口会保留场景到关闭为止。已有 C++ 组件树可以直接交给 `ElementHost::OpenWindow()`。布局、主题或资源读取失败时，诊断带上对应文件名。

```cpp
#include <ui/builder/layout-window.h>
#include <ui/backend/application.h>
#include <iostream>

int main() {
    auto app = XOS::UI::Application::Create();
    if (!app) {
        std::cerr << "Could not open the desktop session.\n";
        return 1;
    }
    std::string error;
    auto scene = XOS::UI::OpenLayoutWindow(*app, "layout.xml", {
        .layout_ = {.on_event_ = [](std::string_view action, XOS::UI::ViewEvent& event) {
            if (action == "close") {
                if (const auto host = event.GetCurrentTarget().GetElementHost()) {
                    host->GetWindow()->Close();
                }
            }
        }},
    }, error);
    if (!scene) {
        std::cerr << error << '\n';
        return 1;
    }
    app->Run();
}
```

`theme_file_` 可指定相对于布局文件的主题路径。这个入口沿用 `WindowOptions` 和 `LayoutOptions`，可以指定 CPU 渲染、模态所有者、自定义组件工厂及文本模板参数。

```xml
<Flex width="100%" height="100%" padding="16" gap="10">
  <Label text="桌面应用"/>
  <Button text="关闭" on-click="close"/>
</Flex>
```

### 标签省略与链接

单行 `Label` 宽度不足时默认显示省略号，`text-overflow="clip"` 可改为裁剪。文件列表可用 `text-overflow="filename"` 或 `SetTextOverflow(Label::TextOverflow::FILENAME)` 在省略号后保留最多八位的字母数字扩展名。需要多行时设置 `wrap="true"`。省略只影响绘制，`GetText()` 仍返回完整文本。

```xml
<Flex gap="8">
  <Label width="180" mode="url" text="https://example.com/documentation"/>
  <Label mode="email" text="联系支持" link-target="support@example.com"/>
</Flex>
```

`mode="url"` 将 HTTP(S) 地址交给默认浏览器，省略协议的域名按 HTTPS 打开。`mode="email"` 接受单个常规 ASCII 邮箱地址并打开默认邮件客户端的撰写界面。`link-target` 可以指定与显示文字不同的地址，`link-color` 可由主题设置。C++ 对应 `SetMode()`、`SetLinkTarget()` 和 `OpenLink()`。鼠标点击与键盘 Enter 共用 `link-activated` 事件，事件值是完整的目标 URI。调用 `PreventDefault()` 可接管打开行为，系统同步拒绝时会发出 `link-open-failed`。

### 语言文件和模板

每种语言可以使用单独的 UTF-8 文件。启动时调用 `LocalizationManager::GetInstance().LoadFiles(files, "en-GB", "zh-CN", error)`。XML 中的 `@string/id` 使用同一个单例。查找先匹配完整语言标签，再回退到更通用的语言，最后使用启动时配置的默认语言。语言文件可以声明 `direction="rtl"`，用于界面布局和文字排版。

```xml
<Strings>
  <Locale id="en" direction="ltr">
    <String id="send" value="Send"/>
    <String id="cart_summary" value="{count} items · USD {price:.2f}"/>
  </Locale>
</Strings>
```

```xml
<Button text="@string/send" cursor="pointer"/>
<Label text="@string/cart_summary"/>
```

构建时通过 `LayoutOptions::string_arguments_` 传入 `LocalizationManager::Arguments{{"count", std::int64_t{3}}, {"price", 19.9}}`，示例文案输出 `3 items · USD 19.90`。C++ 代码可以用 `element.SetLocalizedAttribute("text", "cart_summary", arguments)` 更新控件文案。需要自行组合文本时也可以调用 `LocalizationManager::GetInstance().Format(id, arguments)`。用户输入、聊天内容和显式传入的原始字符串按原文显示。模板采用 {fmt} 命名参数和数字精度。 [fmt 格式语法](https://fmt.dev/latest/syntax/)

`cursor` 使用与 CSS 相同的关键词和继承方式，也支持 `cursor="url('cursor.png') 4 4, pointer"`。图片路径相对于布局文件，数字表示从图片左上角计算的热点坐标，最后的关键词作为后备。输入区使用工字形，按钮、日历可选日期和可点击链接使用手形，分隔条按方向使用缩放指针，滚动条使用普通箭头。拖动期间保留对应的操作指针，释放后按当前位置恢复。 [CSS Cursor](https://www.w3.org/TR/css-ui-4/#cursor)

完整程序演示如何通过 `LayoutOptions::on_event_` 接收 XML 注册的事件、在回调中按 ID 查找组件，以及从同一份布局切换中英文。在仓库根目录运行 `xmake run ui_demo --locale zh-CN`。使用 `xmake run ui_demo --cpu --smoke` 可验证原生首帧、局部文本替换、事件路由和关闭后的场景释放。 [UI 样例源码](../../benchmark/ui/samples/main.cc)

### 富文本和行内图片

`RichText` 用一份可选择的文档混排文字和图片，按 Yoga 提供的宽度自动换行。文字可混用字体、字号、颜色、粗体、斜体、下划线和删除线。

```xml
<RichText width="100%" padding="12" text-color="@color/ink"
          text-align="start" on-selection-changed="selectionChanged">
  <Run text="@string/report_title" font-size="24" bold="true"/>
  <Break/>
  <Run text="图例 " font-family="Georgia" italic="true"/>
  <Image src="images/example.png" width="96" alt="[示例图]"/>
  <Run text=" · 更新记录" color="@color/accent" underline="true"/>
  <Run text=" · 旧版说明" strikethrough="true"/>
</RichText>
```

`Run` 的 `text` 和 `Image` 的 `alt` 支持 `@string/id`，颜色和尺寸可引用主题资源。行内图片使用本地栅格文件，相对路径从布局资源目录解析。仅指定宽或高时按原始比例推算另一边，两者都省略时使用原始尺寸。图片底边与所在行的文字基线对齐。

鼠标拖动可选中内容，支持 Ctrl/Cmd+A、Ctrl/Cmd+C 和右键复制。剪贴板输出纯文本，保留显式换行，并把选中的图片替换成 `alt`。C++ 使用 `SetRuns()` 更新内容，用 `SetSelection()` 和 `GetSelection()` 操作 UTF-16 范围，每张图片占一个位置。运行 `xmake run ui_gallery --component RichText` 查看样例。

长文档沿硬段落边界拆分布局，滚动时按视口定位绘制块，行内图片的坐标在需要绘制时解析。`SetRuns()` 会保留未改动段落的布局。单个没有段落边界的长段落保留完整的 Skia 排版，改变宽度时需要重新换行。运行 `xmake run ui_rich_text_benchmark 50000` 测量 5 万个片段，追加 `updates` 测试局部更新，追加 `unique` 测试不同内容的段落，追加 `continuous` 测试单个长段落，追加 `list` 测试回收式 RichText 列表。

### Markdown 阅读、编辑和实时预览

`MarkdownView` 是可选择和复制的 Skia 阅读组件，支持 CommonMark 标题、引用、列表、链接、代码、分隔线，以及 GFM 删除线、任务清单和表格。紧凑的等宽表格会按列对齐，复杂表格保留为可选择的内容行。订阅 `link-activated` 后由应用决定如何处理链接。配置 `SetImageResolver()` 可接入应用的图片资源，缺少图片时显示替代文本。

Markdown 组件使用 UI 模块自带的 C++ 解析器。解析器先识别块结构并收集引用定义，再处理行内定界符并生成 Skia 使用的富文本片段。支持标题、引用、列表、任务清单、对齐表格、代码、链接和图片。原始 HTML 按文本显示。文件和内存输入均接受 UTF-8 BOM，同样式的相邻文本合并为一个片段。用 `xmake run ui_tests --benchmark-markdown-parser` 测量包含 10 万个实体的解析。[CommonMark 语法](https://spec.commonmark.org/0.31.2/) · [GFM 扩展](https://github.github.com/gfm/)

表格最多识别 128 列。稀疏表格达到空单元格的补齐上限后，余下的行继续按普通 Markdown 解析。

编辑中尚未闭合的链接、HTML 标签和行内定界符会尽量按字面保留，后续合法语法继续解析。完整的行内 HTML 标签和注释按原样显示。未闭合的围栏代码块遵循 Markdown 语义，持续到当前容器末尾。

`MarkdownEditor` 直接编辑 UTF-8 源码，支持高亮、行号、搜索、原生输入法、撤销和重做。`WrapSelection()` 可以把加粗、斜体或链接格式作为一次编辑。`markdown-edited` 事件适合大文档，它只通知已发生编辑。需要完整源码时调用 `GetMarkdown()`。

纯展示界面可以直接使用 `MarkdownView`。`SetMarkdown()` 在源码或 Markdown 样式变化时更新内容，重复设置同一份源码会复用结果。视口尺寸变化只需按新宽度排版。独立的 `MarkdownEditor` 只负责编辑源码。

需要实时分栏时，用普通容器布置两个组件，并由应用在 UI 线程调用 `editor->SetLivePreview(preview)`。绑定后，提交编辑会触发后台解析和排版，结果通过 Common Task 返回 UI 线程。可以给两个组件分别设置样式，也可以通过容器调整分栏和可见性。

```xml
<Flex flex-direction="row" width="100%" height="440" gap="12">
  <MarkdownEditor id="editor" src="notes.md" flex-grow="1" flex-basis="0"
                  min-width="0" font-size="13" line-numbers="true" />
  <ScrollView flex-grow="1" flex-basis="0" min-width="0">
    <MarkdownView id="preview" src="notes.md" padding="16" font-size="14"
                  markdown-paragraph-gap="9" />
  </ScrollView>
</Flex>
```

用 `LoadThemeFile()` 载入主题 XML，将它交给 `LayoutOptions::theme_`，或者在 `OpenLayoutWindow()` 的选项中传入主题文件。独立组件可配置 `markdown-syntax-color`、`markdown-link-color`、`markdown-code-color` 和 `markdown-code-background` 等属性。可参考 [Markdown 主题样例](../../benchmark/ui/samples/gallery/markdown-theme.xml)。

#### 主题包

主题包是一个目录，`theme-package.xml` 声明包标识、名称、默认变体以及每个变体的 XML。变体文件使用现有 `<Theme>` 格式，可以复用资源引用和样式继承。`LoadThemePackage()` 接受包目录或清单文件，完整加载后才返回，变体文件保留在包目录内。

```xml
<ThemePackage version="1" id="desktop.markdown" name="Paper and Ink" default="paper">
  <Variant name="paper" file="paper.xml" />
  <Variant name="ink" file="ink.xml" />
</ThemePackage>
```

窗口通过 `LayoutWindowOptions::theme_package_` 和 `theme_variant_` 选择初始样式。变体可分别声明 `component="MarkdownEditor"` 和 `component="MarkdownView"`。通过 `ThemeSession::SetVariant()` 切换用资源引用的配色，保留组件、源码及选区。可参考 [Paper and Ink 示例包](../../benchmark/ui/samples/gallery/markdown-theme-pack/theme-package.xml)。

调试台用 `xmake run ui_gallery --component MarkdownView --theme-variant ink` 查看阅读组件的深色样式，也可选 `MarkdownEditor`。使用 `xmake run ui_tests --benchmark-markdown-edit` 测量 50 万字符的编辑和 CPU 绘制，使用 `xmake run ui_tests --native-markdown-preview` 验证两个独立组件绑定后的实时预览。

### 自定义主题与外观

配色、字号、字体、间距和绘制参数可以写成主题资源。主题按组件默认样式、命名样式、XML 显式属性的顺序应用。`style` 可以列出多个空格分隔的样式名，后面的样式覆盖前面的同名属性。相对资源路径以布局文件所在目录为准。

```xml
<Theme>
  <Resource name="color/accent" value="#285BC2"/>
  <Resource name="gradient/card" value="120 #FFFFFF #E7EEFF"/>
  <Resource name="shadow/card" value="0 4 8 #260B2046"/>
  <Resource name="radius/card" value="14"/>
  <Style name="Card">
    <Item name="background-gradient" value="@gradient/card"/>
    <Item name="corner-radius" value="@radius/card"/>
    <Item name="shadow" value="@shadow/card"/>
    <Item name="border-width" value="1"/>
    <Item name="border-color" value="#BFCFF0"/>
    <Item name="clip-to-outline" value="true"/>
  </Style>
  <Style name="Compact">
    <Item name="padding" value="8"/>
    <Item name="gap" value="6"/>
  </Style>
  <Style name="PrimaryButton" component="Button">
    <Item name="button-color" value="@color/accent"/>
    <Item name="pressed-color" value="#193E8C"/>
    <Item name="disabled-color" value="#7184A8"/>
    <Item name="focus-ring-color" value="#C4D6FF"/>
    <Item name="corner-radius" value="10"/>
    <Item name="font-weight" value="600"/>
  </Style>
</Theme>
```

```xml
<Flex style="Card Compact">
  <Label text="账户设置" font-size="22" font-weight="700"/>
  <Button text="保存" on-click="save"/>
</Flex>
```

用 `LoadThemeFile` 加载主题，再把主题传给 `LayoutOptions::theme_`。同一份布局可以用不同的主题文件构建。`background-gradient` 使用 `角度 起始色 结束色`，零度向右、九十度向下。`shadow` 使用 `水平偏移 垂直偏移 模糊标准差 颜色`，两个属性都可以设为 `none`。边框和阴影属于绘制属性，布局空间通过 `padding`、`gap`、尺寸等 Yoga 属性配置。

`backdrop-blur` 和 C++ 的 `SetBackdropBlur()` 接受 0 到 64 个逻辑像素的高斯标准差。`none` 或 `0` 关闭效果。滤镜采样当前 Skia 合成层里先画的内容，用组件圆角裁剪。配合带 Alpha 的 `background` 可以叠加主题底色，文字和图标保持清晰。GPU 窗口在 Skia 的 GPU 表面上完成过滤。包含模糊面的父级仍可复用其他子树的瓦片，并直接绘制依赖背景的分支。原生工具窗口独立合成，滤镜在各自窗口的 Skia 内容上工作。

```xml
<Flex backdrop-blur="12" background="#D8262626" corner-radius="9"
      clip-to-outline="true" border-width="0.75" border-color="#535353" padding="14">
  <Label text="Image caption" />
</Flex>
```

`ImageView` 的 `object-fit="cover"` 按原比例填满视口并居中裁切。配合 `clip-to-outline="true"`，图片会沿组件圆角裁切。默认的 `contain` 保留整张图片。

### 二维图表

用 `SetLine`、`SetArea`、`SetBars`、`SetScatter`、`SetPie` 或 `SetDonut` 一次赋值。前三个接口自动用数据下标生成横坐标，可同时提供分类标签。无分类标签时显示数值横轴。

```cpp
chart.SetTitle("月度销售");
if (const auto result = chart.SetLine({32, 48, 42}, "线上", {"一月", "二月", "三月"}); !result) {
    // result.error_、result.series_ 和 result.point_ 指明第一处输入错误。
}
```

混合图通过 `SetData` 一次提交系列和公共坐标。数据无效时保留当前图表和交互状态。

```cpp
chart.SetStackedBars(true);
const auto result = chart.SetData({
    ChartSeries::Bars({32, 48, 42}, "线上"),
    ChartSeries::Bars({12, 17, 15}, "门店"),
    ChartSeries::Line({45, 63, 60}, "目标"),
}, {"一月", "二月", "三月"});
```

- `SetRadar({"速度", "覆盖", "稳定"}, {90, 70, 85})` 接收相同顺序的维度和分数。多组对比用多个 `ChartSeries::Radar(...)`，通过 `SetData` 共享维度。
- `SetGauge(73, 0, 100, "利用率 %")` 接收读数和闭区间。饼图和环图接受名称和值，例如 `SetDonut({{"线上", 68}, {"门店", 32}})`。
- `SetTree`、`SetTreemap`、`SetGraph`、`SetChord` 和 `SetSankey` 共用节点列表和连线列表。例如 `SetSankey({{"搜索"}, {"试用"}, {"订阅"}}, {{0, 1, 36}, {1, 2, 18}})`。每条连线提供从零开始的源和目标索引，以及可选权重。树图和矩形树图要求每个子节点只有一个父节点。桑基图要求有向无环。关系图采用环形节点布局，矩形树图按叶子权重分配面积。

`SetOnItemActivated` 接收类型化的 `ChartItem`。可以用 `GetPoint(item)` 读取标签和数值，借用结果在下一次成功提交前有效。`Pick()` 按组件内的逻辑像素命中同样的数据。XML 事件继续可用，`on-item-activated` 的值为 `系列索引:数据索引`。`SetWheelZoomEnabled(true)` 开启直角坐标的滚轮缩放，`ResetZoom()` 恢复完整横轴。

```xml
<Charts id="sales" width="100%" height="300" title="销售量"
        stack-bars="true" wheel-zoom="true" on-item-activated="openRecord" />
```

可通过主题或 XML 设置 `chart-text-color`、`chart-grid-color`、`chart-tooltip-color` 和 `chart-palette`。色板用 `|` 分隔颜色。既有 `SetSeries` 和 `SetCategories` 仍可分别调用。直角坐标的折线、面积和柱状点要求横坐标严格递增，散点允许乱序和重复坐标。折线和面积用 `NaN` 表示缺口。

密集散点按屏幕位置分区拾取。密集图形的静态像素层根据 DPI 建立在当前 CPU 或 GPU 设备上，鼠标移动复用底图。数据、缩放和设备变化后重新准备。使用 `xmake run ui_tests --benchmark-charts` 测量 10 万个同横坐标的散点。

组件展台包含 13 种图表的独立示例和一个混合图。可运行 `xmake run ui_gallery --component "Charts Sankey"`，或在目录搜索 `Charts`。

原生验收分别执行 `xmake run ui_tests --native-charts cpu` 和 `xmake run ui_tests --native-charts gpu`。Linux 会话可在末尾加 `x11` 或 `wayland`。用例核对实际提交的渲染器、13 种图表的像素与拾取、密集底图的 1× 与 2× 切换，以及原生窗口中已显示图表的点击和悬浮重绘。GPU 入口遇到 CPU 回退会报失败。候选发布脚本为每个原生后端分别运行两种模式。

### GIF 播放

`GifView` 使用 Skia GIF 解码器，支持透明帧、局部帧和 GIF 的帧处置方式。C++ 可用 `LoadFile(path)` 读取本地文件，`LoadMemory(bytes)` 复制调用方的编码数据，或 `LoadData(data)` 共享不可变的 `SkData`。加载失败会保留当前图片。Windows、macOS 和 Linux 共用这一实现，所选 Skia SDK 需启用 GIF 解码。用 GN 构建 Skia 时开启 `skia_use_wuffs=true`。

```xml
<GifView id="preview" width="160" height="160" src="animation.gif"
         autoplay="true" loop="source" speed="1" object-fit="contain"
         on-finished="animationFinished" />
```

通过 `Play()`、`Pause()`、`Stop()` 和 `Seek(std::chrono::milliseconds)` 控制播放。`loop="source"` 使用文件内的循环次数，`true` 持续循环，`false` 播放一遍。组件按 GIF 帧时长安排系统重绘。播放结束会发出 `finished`，播放中解码失败会保留最后一帧并发出 `playback-error`。可通过 `xmake run ui_gallery --component GifView` 查看示例。

`corner-radii="5 10 10 10"` 从左上角开始按顺时针设置四个圆角。C++ 可调用 `SetCornerRadii()`。描边、背景模糊、阴影和键鼠拾取共用同一个轮廓，只有启用 `clip-to-outline` 时才裁切子元素并排除圆角之外的命中位置。

元素可用 `box-shadow` 或 C++ 的 `SetBoxShadows()` 设置多层阴影。每层支持水平和垂直偏移、模糊半径、带符号的扩散半径、颜色和 `inset`。尺寸使用逻辑像素，可附加 `px`。颜色支持项目现有的 `#RRGGBB`、`#AARRGGBB` 和 `rgb()`、`rgba()`。逗号分隔阴影层，第一层绘制在同类阴影的最上面。用 `box-shadow="none"` 清空。阴影跟随元素圆角和变换，布局与点击区域仍使用元素本身的几何范围。

使用 `border-width="1px"` 或 `border-width="hairline"` 绘制一个物理像素宽的内边框，颜色仍取 `border-color`。C++ 可调用 `SetPhysicalBorder(1, color)`。宽度由实际绘制变换计算，窗口换 DPI 和瓦片回放时仍使用物理像素。数字 `border-width="1"` 仍按逻辑单位缩放。

普通 `Button` 支持 `svg-icon-src`、内嵌 `svg-icon` 和位图 `icon-src`。使用 `icon-position="leading"` 或 `"trailing"` 选择图标位置，使用 `icon-size` 和 `icon-gap` 控制尺寸和间距。默认保留素材颜色，单色图标可用 `icon-color` 跟随主题，用 `original` 恢复原色。纯图标按钮可省略文字并设置 `accessibility-label`。

省略 `icon-size` 时，带文字的按钮会随字号调整图标。13 个逻辑像素的文字默认配 12 个逻辑像素的图标。纯图标按钮独立计算大小。显式数值优先，0 隐藏图标。用 `icon-size="auto"`、`Builder::Button().AutoIconSize()` 或 `button.SetIconSize(std::nullopt)` 恢复自动尺寸。错误值会保留原来的尺寸。

设置 `borderless="true"` 或调用 `button.SetBorderless()` 可隐藏常态背景、边框、浮雕和阴影，保留悬停、按下和键盘焦点反馈。调用 `button.SetBorderless(false)` 恢复原来的装饰。内置 `icon` 由 Skia 直接绘制，默认跟随文字颜色，可用 `back`、`forward`、`up`、`down`、`check`、`share`、`more`、`search`、`calendar`、`minimize`、`maximize`、`restore`、`close`，用 `none` 清除。只显示图标或只显示文字时不会预留图文间距。

```xml
<Button borderless="true" icon="share" text="分享" font-size="13" transition="desktop"
        icon-gap="6" padding-horizontal="10" padding-vertical="5"/>
<Button borderless="true" icon="more" accessibility-label="更多"
        width="30" height="30" icon-size="16" padding="5"/>
<Button borderless="true" text="编辑" font-size="13" padding="6"/>
```

```cpp
namespace UI = XOS::UI::Builder;
auto share = UI::Button("分享").Borderless().Icon("share").FontSize(13)
    .IconGap(6).PaddingHorizontal(10).PaddingVertical(5);
auto more = UI::Button().Borderless().Icon("more").IconSize(16)
    .Padding(5).Width(30).Height(30).Attr("accessibility-label", "更多");
```

按钮的字号、图标尺寸、图文间距和内边距可独立调整。统一设置 `Padding(0)` 会清除默认的水平和垂直内边距，按钮仍保留默认最小高度 26。需要分轴调整时，先设置 `Padding`，再设置 `PaddingHorizontal` 或 `PaddingVertical`。运行时可通过 `SetAttribute` 更新同名 XML 属性，控件会重新测量。

没有指定文字颜色时，无边框按钮的文字和内置图标随窗口明暗切换。鼠标点击保留逻辑焦点，切换到键盘操作后显示焦点环。使用 `transition="desktop"` 开启状态缓动，系统要求减少动态效果时立即切换。

固定宽高时，图标会缩小到内边距以内的可用空间。若需要完整显示指定尺寸，应为图标和两侧内边距留足空间。

```xml
<Button text="Search" svg-icon-src="search.svg" icon-color="@color/ink"
        icon-gap="6" raised="true" corner-radius="8"
        border-width="1px" border-color="@color/line"
        hover-border-color="@color/thumb" pressed-border-color="@color/focus"
        disabled-border-color="@color/line" />
```

交互样式支持 `normal-`、`hover-`、`pressed-`、`disabled-` 和 `focus-` 前缀，可搭配 `background`、`border-color`、`opacity` 和 `transform`。配置按下样式后，获捕控件在指针移出时撤销按下反馈，移回时恢复。预览工具可调用 `SetStatePreview` 固定绘制状态，传入 `std::nullopt` 恢复实时交互。实际禁用仍应使用 `SetEnabled(false)`。

```xml
<Flex background="#FFFFFF" corner-radius="12"
      box-shadow="0 8px 24px -4px rgba(0, 0, 0, 0.22), inset 0 0 0 1px rgba(0, 0, 0, 0.08)"/>
```

标准桌面控件的正文默认使用 13 个逻辑像素。普通按钮和单行输入框的默认高度约为 26 个逻辑像素，仍可按页面需要设置 `height` 和 `font-size`。构建布局前可用 `InstallDesktopTheme(theme, appearance)` 安装共享桌面主题。

将同一个 `std::shared_ptr<ThemeSession>` 传给各窗口的 `LayoutOptions::theme_session_`，即可统一切换它们的配色。可用 `SetTheme()` 更新普通主题，用 `SetPackage()` 装入主题包，再用 `SetVariant()` 切换包内变体。若希望跟随系统，在 `Window::SetAppearanceCallback` 中复制当前主题，调用 `UpdateDesktopColors()` 后提交给 `SetTheme()`。组件展台顶部的主题选择器采用这套接口。

运行时会原地更新 XML 和 XML 样式中绑定的 `@color/` 属性，保留已有组件、键盘焦点、撤销记录和滚动位置。完整样式、布局属性和资源文件在构建时应用。切换成功后，每个顶层布局可用 `on-theme-changed` 接收一次通知。事件值为主题包的变体 ID，普通主题使用空字符串。选择当前主题会跳过绑定更新和重复通知。`xmake run ui_tests --benchmark-theme-switch` 可以测量 5 万条颜色绑定的更新成本。

macOS ARM64 Release 上交替应用两套颜色到 5 万个已有元素，绑定更新耗时 p95 为 2.83 ms。该测试只计颜色应用，窗口绘制和原生提交由渲染基准单独测量。

组件展台使用可选的 `DesktopThemePreset::WORKBENCH`。它提供浅色和深色调色板，正文默认使用 12 个逻辑像素，按钮、单行输入和选项行约为 24–25 个逻辑像素高。将该预设作为 `InstallDesktopTheme` 和 `UpdateDesktopColors` 的第三个参数即可在应用中使用。普通、强调和弱化按钮分别使用 `DesktopButton`、`DesktopPrimary` 和 `DesktopQuiet`。

当控制需要悬停或拖动提示时，可为 `ScrollBar` 分别设置 `thumb-hover-color` 和 `thumb-drag-color`。滚动容器在属性名前加 `scrollbar-`。这些状态只调整颜色，滑块的可见宽度和命中范围保持一致。

标签、按钮、输入框和数值编辑器支持 `font-family`、`font-weight` 和 `font-style`，字体通过桌面系统字体查找和回退。标签和按钮上的 `text-align` 支持 `left`、`center`、`right` 和 `auto`。按钮还支持 `focus-ring-width`，输入框支持 `outline-color`、`outline-width` 和焦点态 `accent-color`。

输入框支持 `text-vertical-align="top|center|bottom"`。单行默认以主字体字高居中，多行默认靠上。占位文字和录入值使用同一套基线计算。居中的单行输入框将可见光标放在文本区中央。输入法查询会用当前布局、输入状态和待应用的滚动位置计算光标矩形，与下一帧绘制共用几何结果。内容超过可视区时仍可滚动查看。`placeholder-color` 可覆盖占位文字颜色，`inherit` 恢复默认颜色。

多行源码编辑器使用 `<sublime-editor>`。它提供行号、自动换行、粘贴、原生输入法、撤销和重做。Tab 缩进选区或插入空格，Shift+Tab 减少缩进，Enter 沿用当前行的前导空白。可用 `line-numbers`、`tab-indents`、`tab-width` 和色彩属性配置样式。高亮模式可选 `language="plain|json|cpp|custom"`。在 C++ 中通过 `SublimeEditor::Find()` 循环查找，或用 `GoToLine()` 定位到指定行。

```xml
<sublime-editor id="source" language="custom" tab-width="4" font-size="13"
                syntax-keywords="def return class if else for in"
                syntax-types="int float str list"
                syntax-literals="True False None" syntax-line-comments="#"
                syntax-functions="true" flex-grow="1" min-height="0" />
```

自定义模式支持区分大小写的关键字、类型、命名常量、十进制及常用进制数字。单行注释前缀用空格分隔，`syntax-quotes` 可选择单引号、双引号和反引号作为单行字符串定界符，默认启用单引号和双引号。启用 `syntax-functions` 会给后接左括号的普通标识符着色。上例提供 Python 源码的基础词法高亮。C++ 模式还包含跨行注释、原始字符串及预处理指令的专用处理。属性也可在 C++ 中通过 `SetAttribute()` 设置。

源码编辑器从独立 JSON 文件加载配色。每个变体的 `colors` 可覆盖语法色、前景、背景、行号区、光标、选区和滚动条。C++ 和自定义模式还能通过 `keywordColors` 覆盖单个关键字的颜色。省略的颜色使用编辑器默认值，光标和选区也可显式设为 `inherit`。颜色值支持 `#RRGGBB`、`#AARRGGBB` 和 `transparent`。字体、字号和语法规则仍可在布局中配置。

```json
{
  "version": 1,
  "default": "dark",
  "variants": {
    "dark": {
      "colors": { "keyword-color": "#F92672", "background": "#272822" },
      "keywordColors": { "return": "#FF4C7C" }
    }
  }
}
```

行号和垂直滚动条默认打开。可用 `line-numbers="false"` 或 `SetLineNumbersVisible(false)` 隐藏行号。滚动条随视口和文档高度更新，可拖动滑块或点击轨道。可用 `vertical-scrollbar="false"` 关闭，颜色由 `scrollbar-track-color` 和 `scrollbar-thumb-color` 配置。滚轮和触控板默认支持缓动与惯性，可用 `smooth-scrolling="false"` 或 `SetSmoothScrolling(false)` 关闭。

桌面样例用 `xmake run ui_sublime_editor` 打开，默认载入 C++ 文档和参考 Monokai 的深色主题。用 `--theme /path/to/theme.json` 加载配色文件，用 `--theme-variant light` 选择浅色变体。应用可通过 `SublimeEditorTheme::Load()` 加载一次，并用 `theme.Apply(editor, "light")` 在 UI 线程切换配色。切换保留文档、选区及撤销历史。启动时可追加 `--no-line-numbers` 隐藏行号。 [JSON 主题示例](../../benchmark/ui/samples/sublime-editor-theme.json)

性能基准使用 `xmake run ui_tests --benchmark-sublime-editor`，追加 `--cpp` 可测量带 C++ 高亮的长文档。大文档的原生滚轮回归使用 `xmake run ui_tests --native-editor-scroll`，验证惯性、精细位移及禁用惯性，并报告重复滚动时的提交率和绘制耗时。在 30 Hz 的 AppKit Metal 输出上，611,831 字符的 C++ 样例每秒提交 30.04 帧，提交间隔 p95 为 33.63 ms，绘制 p95 为 0.59 ms。

提交编辑、撤销或重做时，行号和 C++ 跨行高亮从受影响的物理行更新，后续位置按编辑长度差平移。注释或字符串跨过重新扫描的边界时，词法索引重新识别完整上下文。`xmake run ui_tests --benchmark-sublime-editor --cpp --5m` 用 5,078,631 个字符验证这条路径。macOS ARM64 Release 在 2× CPU 绘制下，同机交替对照两轮，插入并绘制中位耗时从 19.00–22.05 ms 降到 1.91–2.12 ms，p95 从 31.96–35.95 ms 降到 6.13–10.80 ms。撤销中位耗时从 20.83–21.03 ms 降到 3.93–4.36 ms。回归核对 CRLF 合并与拆分、Unicode 换行、跨行字符串和注释、撤销及 AppKit 输入法会话。

调试控制台使用 `<ConsoleView>` 或 `<Console>`。回车提交命令，上下方向键浏览历史并可回到未提交的草稿。输入区支持原生输入法、文本选择、剪贴板和撤销。用 `on-command` 绑定 XML 事件，事件值是 UTF-8 命令。C++ 可用 `SetOnCommand` 接收提交，并用 `AppendOutput`、`AppendLine` 或 `ClearOutput` 更新输出。命令由应用解释，后台日志先投递到 UI 线程再追加。

```xml
<ConsoleView id="debug" prompt="debug@pet:~$" caret-style="block"
             max-lines="20000" history-limit="100" on-command="dispatchDebug"
             flex-grow="1" min-height="0" output-color="#D8E1DA" />
```

提示符和块状光标位于最后一行输出之后，随历史一起滚动。翻阅历史时，新日志保留当前阅读位置，继续键入会先回到提示符。输出按帧合并追加，复用视口附近的行。通过 `follow-tail` 控制自动跟随，`ScrollToBottom()` 跳到最新一行。超宽行只绘制开头，`GetOutputLine()` 可以读取完整内容。主题可调整 `background`、`font-family`、`font-size`、`output-color`、`input-color`、`prompt-color` 和滚动条颜色。用 `caret-style="bar"` 切换到竖线光标。

桌面样例用 `xmake run ui_console` 打开，可输入 `help`、`echo`、`clear` 或 `burst`。用 `xmake run ui_console --snapshot console.ppm` 导出示例的客户区画面。

`SvgView` 默认按固有宽高比居中显示，可用 `content-fit="stretch"` 让走势曲线等矢量资源随布局区域分别缩放两轴。

### 旋转、缩放和平移元素

`transform` 是 `Element` 的通用属性。普通 Skia 控件、容器和它的子树共用同一套二维仿射变换，Yoga 仍用原来的尺寸排版。`transform-origin` 默认是元素中心，支持逻辑像素、百分比以及 `left`、`center`、`right`、`top`、`bottom`。鼠标命中和 DOM 事件坐标使用逆矩阵，tile 局部更新同时清理旧位置和新位置。

```xml
<Button text="预览" width="120" height="36" transform-origin="50% 50%"
        transform="translate(12px, 6px) rotate(-8deg) scale(1.1)" />
```

XML 支持 `matrix(a,b,c,d,e,f)`、`translate`、`translateX/Y`、`rotate`、`scale`、`scaleX/Y`、`skew`、`skewX/Y` 及 `none`。C++ 可以在动画回调里调用 `SetTransform(const SkMatrix&)`。当前原生 WebView 可随场景平移和正向轴对齐缩放，旋转、斜切和镜像仍需要原生合成配合。

Skia 元素可用 XML `z-index` 或 C++ `SetZIndex()` 设置同一父容器内的叠放顺序。数值越大，绘制层级越高，重叠时越先接受指针命中。同值时，父容器当前子元素列表中位置靠后的元素在上层。默认值和 `auto` 均为 `0`。Yoga 布局和键盘导航按子元素列表顺序处理。原生 WebView 的系统合成层由各平台后端管理。

在 UI 线程调用 `window->PickElement({x, y})` 或 `host->PickElement({x, y})`。坐标使用逻辑像素，以各自窗口的客户区左上角为原点。接口返回命中层级中最前面、最深层的组件，遵循最近一次布局、组件变换、滚动偏移、父级裁剪和同窗弹层，不派发输入事件。隐藏组件会跳过，透明和禁用组件仍可拾取。窗口关闭、尚未布局或坐标超出客户区时返回空。拾取原生工具窗中的组件时，使用工具窗自身的窗口和客户区坐标。

### 交互状态与透明度

所有元素都可以通过 `GetState()` 查询 `NORMAL`、`HOVER`、`FOCUS` 或 `DISABLED`。同时满足多个条件时按禁用、焦点、悬停、普通的顺序取样式。鼠标位于子元素上时，父元素也处于悬停。静态元素可用 `focusable="true"` 加入键盘焦点导航，容器可用 `enabled="false"` 或 `disabled="true"` 禁用整棵子树的交互。重新启用父容器后，子元素按各自原有的设置恢复输入。

状态样式可应用在 XML 元素和主题的 `Item` 上。支持 `normal-`、`hover-`、`focus-` 和 `disabled-` 四种前缀，以及 `background`、`border-color`、`opacity` 三种绘制属性。某一状态没有配置的属性使用 `normal-` 值或组件原本的样式。C++ 可用 `SetStateStyle()` 替换某个状态的绘制配置。

```xml
<Button text="保存" normal-background="#1F513F" hover-background="#296950"
        focus-background="#204E87" disabled-opacity="0.45" />
<Flex opacity="0.6" />
```

`opacity` 和 `SetOpacity()` 接受 `0` 到 `1`。Skia 先绘制元素和子树，再按透明度合成，因此重叠子元素不会重复应用父级透明度。透明度只参与合成，交互开关由 `enabled` 控制。AppKit 原生 WebView 支持网页表面透明度，Windows WebView2 的 HWND 后端保留系统独立合成。

### 在 Skia 界面中嵌入网页

`WebView` 和 `Button`、`TextField` 等控件可以放在同一棵 XML 布局树中。Yoga 为浏览器安排位置和大小。原生子视图负责网页绘制和输入，跟随父容器的矩形裁剪、滚动和显示状态。隐藏后再显示会保留页面，组件从树中移出时会释放浏览器。

```xml
<Flex width="100%" height="100%" gap="8">
  <Button text="项目文档" height="36" />
  <WebView id="docs" width="100%" flex-grow="1" src="https://example.com/" />
</Flex>
```

使用 `src` 加载 HTTP(S) 或 `about:blank`。应用自己的 HTML 可通过 XML `html` 属性或 `WebView::SetHtml()` 加载。`GetStatus()` 返回初始化状态。组件工作台的 **WebView** 样例使用离线网页，可运行 `xmake run ui_gallery --component WebView`。

应用可用 `SetCustomUserAgent()` 或 XML `user-agent` 属性设置后续请求使用的 UA。空字符串恢复原来的 UA 字符串，已经打开的页面可用 `Reload()` 重新请求。`StopLoading()` 可取消当前排队或加载中的请求，重新挂接仍会加载最后配置的 `src` 或 `html`。`GoBack()`、`GoForward()`、`GetNavigationState()` 和 `GetLoadProgress()` 用于操作与查询。`EvaluateJavaScript()` 在当前顶层页面执行脚本并异步返回 JSON。应用可保留一个 `WebNavigationDelegate` 来允许或拒绝顶层导航，接收开始、成功和失败事件。

AppKit WebView 默认在 WebKit 的 UA 后追加本机 Safari 版本标识，让识别浏览器的站点发送桌面版页面。显式设置的 `user-agent` 优先，清除后恢复桌面标识。找不到 Safari 版本时使用 WebKit 自带的 UA。Windows 使用 WebView2 的默认 UA。对照 Chrome 时应使用相同的 CSS 视口尺寸、页面缩放和登录状态。macOS WebKit 与 Chrome Blink 的渲染实现有差异，字体、CSS 和站点功能仍可能不同。 [WebKit 的 Safari UA 说明](https://webkit.org/blog/17333/webkit-features-in-safari-26-0/) [Chromium Blink](https://www.chromium.org/blink/)

在 macOS 原生回归使用的 `run-clean.py` 构建中，先构建 `ui_web_demo`，再运行 `python3 benchmark/ui/tests/webview-chrome-parity.py "$NXR_TEST_RUN_DIR/build/macosx/arm64/release/ui_web_demo"`。脚本以临时配置启动 Chrome，对照两个浏览器是否收到同一份桌面 HTML，并比较 CSS Grid 和 Flex 的元素坐标。

`xmake run ui_web_demo` 用 Skia 输入框和按钮控制同窗的原生 WebView，启动时打开百度。可追加 `--url URL` 和 `--user-agent UA` 对照目标站点。普通模式用不透明的网页表面显示；`--layers` 将网页表面的 `opacity` 设为 0.62，使背后的 Skia 标签可见。`WebView::SetForegroundImage()` 将被动的 Skia 光栅图像放到浏览器上方，网页继续接收这个区域的鼠标输入。WebKit 初始化由主队列在当前帧提交之后执行，示例分别记录 Skia 首帧与 WebKit 加载进度。

一次本机前后对照中，从程序入口到 Skia 首帧提交由 1261 ms 降至 420 ms，到 WebKit 报告加载完成由 1810 ms 降至 1543 ms。页面的端到端加载时间包含服务器响应和浏览器缓存的影响。

macOS 使用系统 `WKWebView`。Windows 配置时传入 `--ui_webview2_sdk=/path/to/extracted-sdk`。构建会在 UI 的默认输出目录放置对应架构的 `WebView2Loader.dll`，`xmake install` 会把它随依赖 UI 的应用安装到默认的 `bin` 目录。自定义安装目录时将 DLL 与应用可执行文件一起放置。目标系统需安装 WebView2 Evergreen Runtime，发行安装器应把它作为前置组件。普通和非 layered 无边框窗口使用原有的 WebView2 子 HWND。 [Microsoft WebView2 部署文档](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/distribution)

Win32 layered 窗口通过 WebView2 Composition Controller 把网页挂入窗口共享的 DirectComposition 视觉树。浏览器支持透明背景、矩形裁剪、元素与祖先透明度、主键和滚轮输入。网页位于 Skia 客户区之上，浏览器纹理由系统合成。在 Windows 上运行 `ui_web_demo --layers --url https://www.baidu.com/` 可测试半透明网页与交互面板。用 `SetForegroundElement` 指定在 WebView 后绘制的同级控件容器。原控件处理输入，DirectComposition 在网页上方显示其栅格副本。上传使用独立的 D3D11 设备，Skia 可采用 CPU 或原生 D3D12。普通子 HWND 模式不支持该叠层。Linux WPE 的 DMA-BUF 导入依赖系统 EGL。本机 Vulkan 和独立 ANGLE 窗口内的 WPE 使用共享内存帧。 [WebView2 Composition Controller](https://learn.microsoft.com/microsoft-edge/webview2/reference/win32/icorewebview2compositioncontroller) [DirectComposition 窗口视觉树](https://learn.microsoft.com/en-us/windows/win32/api/dcomp/nf-dcomp-idcompositiondevice-createtargetforhwnd)

Linux 的 X11 和 Wayland 共用 WPE WebView。构建检测目标系统的 `wpe-webkit-2.0` 和 `wpe-platform-2.0`，两者均需 2.54 或更新版本。页面图像参与普通 Skia 场景绘制，随元素裁剪和透明度一起合成。WPE 提供的共享内存缓冲会在归还前复制为不可变图像。支持的 DMA-BUF 格式通过 EGL 导入，由 Ganesh 在 GPU 上生成场景图像。网页接收主键点击、滚动和 DOM 按键事件。X11 通过 XIM 提交文本，Wayland 的 text-input-v3 可传入组合文本并更新候选框位置。输入法查询会隐藏密码内容。当前支持光标处的普通周边删除，组合期间带显式替换范围的编辑仍待补齐。 [WPE Platform 架构](https://wpewebkit.org/about/architecture.html)

窗口缩放时，WPE 先检查导出缓冲区与当前视口和显示比例是否匹配。网页新帧到达前，保留上一帧原有的逻辑大小，从左上角开始裁剪。窗口放大时新露出的区域可能短暂显示背景。打开模态窗口时，所有后端保留底层网页并暂停它的输入。

`xmake run ui_tests --benchmark-web-placement` 测量 64 层嵌套场景中 WebView 定位和裁剪的耗时。用 `xmake run ui_tests --native-web-view --cpu` 和 `xmake run ui_tests --native-web-view` 检查 CPU 与 GPU 实窗中的连续缩放。Linux 可在 `--native-web-view` 后指定 `x11` 或 `wayland`。Windows 透明窗口分别使用 `--native-web-view layered` 和 `--native-web-view layered-gpu`。

可用 `xmake build ui_wpe_frame_test` 和 `xmake run ui_wpe_frame_test` 验证离线网页帧、旧图像保留、DOM 键盘事件、含 emoji 的输入法组合与提交，以及密码字段的文本隔离。已有桌面会话中运行 `xmake run ui_tests --native-web-view x11` 或 `xmake run ui_tests --native-web-view wayland`，可额外验证对应窗口内的 WebView、Skia 混排及网页右键事件。X11 测试通过 XTest 验证原生按键送达网页。Linux WPE 和 Windows layered 会把未调用 `PreventDefault()` 的 UI 右键事件交给浏览器。

Debian ARM64 和 WPE 2.54.4 已通过离线帧测试，以及 Xvfb 和 Weston 下的原生 WebView 验收。该虚拟机使用软件 Mesa，WPE 页面通过共享内存输出，DMA-BUF 路径仍需要在具备 DRM 渲染节点的机器上做硬件验收。

构建 `ui_tests` 后，用 `xmake install -o /path/to/stage ui_tests` 生成发布目录。把 `/path/to/stage/bin/ui_tests` 或 Windows 的 `ui_tests.exe` 传给 `python3 benchmark/ui/tests/webview-release.py`，在目标桌面检查离线 XML 网页、请求取消、导航拦截、UA、JavaScript 和组件重新挂接。默认要求实际提交 GPU 帧，追加 `--cpu` 可单独验证 CPU 窗口。Windows 交叉构建可追加 `--layout-only`，校验可执行文件旁的加载器及其 PE 架构。原生运行需要目标系统上的浏览器运行时。

Windows 发布目录可追加 `--layered` 验收 CPU 透明窗口，或追加 `--layered-gpu` 验收 GPU 透明窗口。两个用例都需要可见的 Windows 桌面，检查网页色块、透过网页的 Skia 背景、窗口缩放后的实际提交模式和原生窗口点击。Windows x64 和 ARM64 已通过对象交叉编译，原生用例仍需在 Windows 桌面运行。

### 注册应用自己的组件

单个控件可以继承 `Element` 并实现 `MeasureContent()` 和 `OnDraw()`，可组合的容器继承 `ElementGroup`。用 `SetAttribute()` 接受组件属性，把通用属性交给基类。用 `EmitEvent()` 发布业务事件，XML 可以用 `on-*` 绑定。复合组件可以覆盖 `GetPointerFocusTarget()`，把点击装饰区时的焦点交给内部编辑器。

```cpp
#include <ui/builder/view-factory.h>
#include <ui/builder/layout-builder.h>
#include "workspace-panel.h"

XOS::UI::ViewFactory factory;
factory.Register<WorkspacePanel>("WorkspacePanel", {
    .after_children_ = {"selected-child"},
    .after_configuration_ = {"on-selection-changed"},
    .file_attributes_ = {"preview-file"},
});

XOS::UI::LayoutOptions options;
options.factory_ = &factory;
```

`after_children_` 中的属性在子节点装好后按声明顺序设置。`after_configuration_` 可以让 XML 事件绑定从运行时开始生效。`file_attributes_` 中的路径以布局文件目录为基准，也可以引用主题资源。组件自行管理所有子节点时，可在注册时设置 `accepts_children_ = false`。有构造参数的组件可以通过 `RegisterDefinition()` 提供自定义工厂。

### 分割布局和数值输入

```xml
<SplitView orientation="horizontal" divider-size="8" flex-grow="1">
  <SplitPane minimum-size="140" weight="1">
    <SpinBox range="1 24" step="1" value="4" on-value-changed="setColumns" />
  </SplitPane>
  <SplitPane minimum-size="180" weight="2">
    <DoubleSpinBox range="0.25 4.00" step="0.05" value="1.00" />
  </SplitPane>
</SplitView>
```

`SplitView` 接受多个 `SplitPane`，可以横向或纵向布局。拖动分隔条会调整相邻面板。聚焦分隔容器后，方向键调整尺寸，Shift 加方向键细调，Home 和 End 移到当前分隔条的边界，空格选择下一条分隔条。`minimum-size` 是空间允许时的面板最小尺寸，狭窄窗口下由 Yoga 按比例缩小。`on-divider-moved` 的事件值是分隔条前方面板的索引字符串。

`SpinBox` 默认输入整数，`DoubleSpinBox` 默认保留两位小数。`decimals` 可设为 0 到 9，`wrapping` 控制边界循环。用户可输入、粘贴、按上下方向键或点击步进按钮。回车、失焦和步进会确认输入，Escape 恢复上次有效值。`on-value-changed` 携带 `double`。小数输入采用带符号的点号格式。

## 组件对应关系

| NXR 组件 | Android | UIKit | AppKit | Qt Widgets 对应用途 |
|---|---|---|---|---|
| `View` | View | UIView | NSView | `QWidget` 基础组件 |
| `Flex`、`LinearLayout` | ViewGroup、LinearLayout | UIStackView | NSStackView | `QBoxLayout`、`QHBoxLayout`、`QVBoxLayout` |
| `Label`、`TextView` | TextView | UILabel | NSTextField 的标签模式 | `QLabel` 文本用途 |
| `ImageView` | ImageView | UIImageView | NSImageView | `QLabel` 图像用途 |
| `Button`、`ImageButton` | Button、ImageButton | UIButton | NSButton | `QPushButton`、`QToolButton` 的普通命令和图标用途 |
| `ComboBox` | Spinner | 选择菜单 | NSPopUpButton | `QComboBox` 的只读选项选择 |
| `CalendarView`、`DatePicker` | CalendarView、DatePicker | UICalendarView、UIDatePicker 的日期模式 | NSDatePicker 的日期模式 | `QCalendarWidget` 与 `QDateEdit` 的日历选择 |
| `TextField`、`EditText` | EditText | UITextField、UITextView | NSTextField、NSSecureTextField、NSTextView | `QLineEdit` 和 `QPlainTextEdit` 的纯文本用途 |
| `SpinBox`、`DoubleSpinBox` | NumberPicker 与数值编辑 | UIStepper 与 UITextField | NSStepper 与 NSTextField | `QSpinBox`、`QDoubleSpinBox` 的数值编辑与步进 |
| `CheckBox`、`RadioButton`、`Switch` | CheckBox、RadioButton、Switch | UISwitch、UIButton 的选择模式 | NSButton 的复选和单选模式、NSSwitch | `QCheckBox`、`QRadioButton` |
| `Slider`、`SeekBar` | SeekBar | UISlider | NSSlider | `QSlider` 的横向输入 |
| `ProgressBar`、`ActivityIndicator` | ProgressBar | UIProgressView、UIActivityIndicatorView | NSProgressIndicator | `QProgressBar` 的进度和忙碌反馈 |
| `ScrollView`、`ScrollBar` | ScrollView 的滚动区域与滑块 | UIScrollView 的滚动区域与指示器 | NSScrollView、NSScroller | `QScrollArea`、`QScrollBar` 的纵向滚动 |
| `ListView`、`RecyclerView` | RecyclerView、ListView | UITableView、列表式 UICollectionView | NSTableView 的单列列表 | `QListView` 的固定行高列表 |
| `TabView`、`TabPage` | TabLayout 与分页内容 | UITabBar 与分页内容 | NSTabView | `QTabWidget` 与分页内容 |
| `StackedView` | ViewFlipper 的手动分页 | 自定义分页容器 | 隐藏标签栏的 NSTabView | `QStackedWidget`、`QStackedLayout` 的单页模式 |
| `SplitView`、`SplitPane` | 可调整尺寸的多窗格布局 | 自定义多窗格容器 | NSSplitView、NSSplitViewItem | `QSplitter` 的多窗格布局与分隔条 |
| `Dialog`、`MessageBox` | Dialog、AlertDialog | 自定义模态控制器、UIAlertController | 自定义模态窗口、NSAlert | `QDialog`、`QMessageBox` |
| `CanvasView`、`SvgView`、`LottieView` | 自定义绘制 View、矢量资源、LottieAnimationView | 自定义绘制 UIView、矢量图像、LottieAnimationView | 自定义绘制 NSView、矢量图像、LottieAnimationView | 自绘 `QWidget`、`QSvgWidget`，Lottie 使用 Skottie |

`StackedView` 支持同时保留多个页面的状态，可以用 `current-index` 初始化页面，用 `SetCurrentIndex()` 或 `SetCurrentView()` 切换。`on-current-changed` 可绑定运行时选页事件，事件值是页索引字符串，空栈使用 `-1`。应用可以动态插入、移动和删除页面。

```xml
<StackedView current-index="1" on-current-changed="pageChanged">
  <Flex id="overview" flex-grow="1" />
  <Flex id="details" flex-grow="1" />
</StackedView>
```

`Alert::Show(app, owner, "已保存")` 打开单按钮提示。需要二次确认时可传入 `AlertOptions`。设置 `kind_ = AlertKind::DANGER` 后，焦点默认在取消按钮上。只有收到 `Alert::Result::PRIMARY` 才执行不可撤销操作。提示文本随窗口宽度换行，长正文支持滚动。可通过语言资源 `ui.alert.ok` 和 `ui.alert.cancel` 提供默认按钮文字。

`Dialog::Open()` 接收 XML 或 C++ 构建的任意视图树，用于定制表单和弹窗。`MessageBox::Show()` 默认显示单按钮 Alert，也可以指定多个操作、初始焦点、Esc 对应的操作和主题。关闭回调在原生窗口释放且所属窗口恢复输入后收到按钮索引，关闭按钮直接关窗时收到 `std::nullopt`。捕获阶段的 `key-command` 事件通过 `ViewEvent::GetValue()` 提供 `TextCommand`，自定义组件可以调用 `PreventDefault()` 接管按键。

`ComboBox` 的下拉列表复用 `ListView`，只创建视口附近的选项。`items` 用 `|` 分隔，包含任意字符的选项可以通过 `SetItems()` 传入。`selected-index` 从零开始，`-1` 表示显示 `placeholder`。方向键、Home 和 End 移动高亮，Enter、空格或点击选项提交选择。Esc、Tab、窗口失焦、点击外部或锚点滚出视口都会关闭弹出层。`on-selection-changed` 携带索引字符串，也可以使用类型化的 `SetOnSelectionChanged()`。`SetOptionsSize()` 和 `SetOptionRowHeight()` 可调整已经展开的列表，保留键盘焦点及高亮。下拉宽度为 `0` 时跟随输入栏。

```xml
<ComboBox items="自动|浅色|深色" selected-index="0" on-selection-changed="changeAppearance"
          popup-width="0" popup-max-height="224" popup-row-height="32" popup-background="#FFFFFF"
          popup-text-color="#1E293B" popup-highlight="#DBEAFE" />
```

自定义组件可使用 `Popup::Open(anchor, content, preferredSize)` 在同一个窗口叠放任意已分离的 XML 或 C++ 视图树。锚点需要先完成布局，弹出层随布局和滚动移动，底边空间不足时可翻转至上方，并按窗口边界裁剪。每个宿主保留一个临时弹出层。点击外部关闭时，同一按下与释放不会触发底层控件。

`ComboBox` 通过 `Popup::OpenToolWindow()` 使用单独的原生下拉窗口。AppKit 使用无激活工具面板，Win32 使用无激活工具窗口，X11 使用 override-redirect 窗口，Wayland 使用 xdg-shell v3 的 `xdg_popup`。菜单仍由 Skia 绘制，键盘焦点保留在触发控件。旧版 xdg-shell 和无原生窗口的测试宿主使用同窗弹层。

`MenuWindow::Open(anchor, items)` 继承宿主窗体的外观、对比度和减少动态效果偏好。传入第四个参数 `MenuStyle` 可覆盖样式。方向键上下移动高亮，并跳过分隔线和禁用项。Home 和 End 直达首尾。Enter 选中当前项，Escape 关闭当前层。向右进入子菜单，向左返回上一级，从右到左排版时方向相反。关闭菜单后继续在原控件输入。

下拉框和菜单展开时，面板立即出现，内容在 144 ms 内淡入。选项的悬停高亮使用 75 ms 缓动。动画复用平台帧回调和原生重绘路径，选项从第一帧就能操作。macOS 和 Windows 会读取系统减少动态效果设置。也可以用 `popup-animation="false"`、`ComboBox::SetPopupAnimationEnabled(false)` 或 `MenuStyle::animate_ = false` 关闭。

`ComboBox` 可用 `popup-gap` 指定触发器与弹出面板之间的距离，单位为逻辑像素。WorkBench 预设使用 3 px，面板在屏幕边缘翻转时沿用同一距离。多级菜单可通过 `MenuStyle::gap_` 设置首层间距。

多级菜单默认在指针停留 140 ms 后切换子菜单，划过一行或移开指针会取消待执行动作，点击立即打开。`MenuStyle::submenu_delay_` 可调整停留时间。开关的值和事件在激活时立即更新，滑块和轨道在原生帧回调驱动下短暂过渡。`off-track-color` 可单独设置关闭轨道的颜色。可用 `toggle-animation="false"` 或 `Switch::SetToggleAnimationEnabled(false)` 关闭开关动效，系统启用减少动态效果时也会直接切换。

### 文件选择窗口

`FilePickerWindow::OpenFiles()` 打开模态窗口并允许选择多个文件。传入允许的后缀和可选的启动目录即可。

```cpp
auto picker = FilePickerWindow::OpenFiles(
    app, mainWindow, {"png", "jpg"}, [](auto selection) {
        if (selection) {
            ImportFiles(*selection);
        }
    }, projectDirectory);
```

启动目录省略时使用当前工作目录。后缀支持 `png`、`.PNG` 和 `*.tar.gz` 等写法，也会约束用户手输的路径。确认、取消、Esc 和关窗都会在父窗口恢复输入后回调一次。确认返回绝对路径，取消或关窗返回 `std::nullopt`。

`FilePickerWindow::Open()` 支持单文件、文件夹、保存路径和自定义筛选菜单。设置 `FilePickerOptions::locale_` 为 `zh-CN` 或 `en` 可以覆盖应用语言。窗口默认尺寸为 960 × 560，最小为 790 × 416。默认将标题栏与工具栏合并。macOS 保留 AppKit 窗框和原生窗口按钮，Windows 使用右上角关闭按钮和 Win32 圆角遮罩。X11 由客户端绘制标题栏，Wayland 根据合成器协商结果切换系统或客户端装饰。窗口默认跟随系统深浅色，设置 `options.dark_ = true` 可固定为中性黑，`false` 为纸白配蓝色主按钮。

点击当前目录可编辑路径。在搜索框按 ↓ 进入结果，在首项按 ↑ 返回搜索框。按 Esc 先清除搜索。列表中的 ← 和 → 分别返回上级和进入文件夹。工具栏可收起预览，排序时保留选择。原生窗口在后台读取目录和图片。虚拟列表仅为已挂载行请求小图，当前目录最多缓存 64 项。独立创建的同步预览使用本地读取。多个窗口可共用 `FilePickerOptions::places_` 保存书签和最近位置。

使用 `xmake run ui_gallery --component FilePickerWindow --open --dark --locale zh-CN` 预览黑色文件选择器。将 `--dark` 换成 `--light` 可预览浅色。交互测试入口为 `xmake run ui_tests --file-picker`，原生测试入口为 `xmake run ui_tests --native-file-picker`，Linux 可追加 `x11` 或 `wayland`。

### 颜色选择器

`ColorPickerWindow::Open()` 使用所属窗口的模态生命周期。`CreateContent()` 可嵌入其他界面，建议使用 `GetContentSize()` 返回的尺寸。预览回调仅在有效颜色发生变化时触发。应用后完成回调收到 `SkColor`，取消后收到 `std::nullopt`。如果预览直接改动文档，调用方应在取消时恢复原色。

输入框和复制操作使用 `#RRGGBB` 或 `#RRGGBBAA`。六位输入保留原有透明度，八位输入的最后两位指定透明度。框架属性仍用 `ColorPickerWindow::FormatHex()` 输出 `#RRGGBB` 或 `#AARRGGBB`。

R、G、B、A 分别接受 0 到 255 的整数，按 ↑ 或 ↓ 微调一个单位。Tab 切换输入框。色相滑轨的方向键每次移动 1°，不透明度滑轨每次移动一个百分点。点击「还原」恢复打开时的颜色，输入错误期间保留最后一次有效预览。

可用 `xmake run ui_gallery --component ColorPickerWindow --open --light --locale zh-CN` 预览，深色模式使用 `--dark`。交互测试入口为 `xmake run ui_tests --color-picker`。

### 虚拟树

`TreeView` 使用紧凑的编辑器侧栏样式，支持指针和键盘展开、折叠、选中及激活。数据使用先序排列，根的层级为 0，节点 ID 唯一。树复制拓扑，文本和图标由应用按 ID 提供，只在绑定视口及预备行时读取。辅助技术查询也可以按需读取节点文本。

```xml
<TreeView id="files" width="280" height="320" row-height="22" indent="14"
          file-icon-src="icons/file.png" folder-icon-src="icons/folder.png"
          multi-select="true" drag-enabled="true"
          on-selection-changed="showNode" on-selection-set-changed="updateSelection"
          on-node-moved="saveTree" />
```

```cpp
const XOS::UI::TreeNode nodes[]{{10, 0, true}, {11, 1}, {12, 1}};
tree.SetNodes(nodes, [&](std::uint64_t id) { return files.at(id).name; });
tree.SetIconProvider([&](std::uint64_t id) { return files.at(id).icon; });
tree.SetDropFilter([&](auto source, auto target, auto where) {
    return CanMoveFile(source, target, where);
});
```

`file-icon-src` 和 `folder-icon-src` 接受相对布局文件的位图路径。`SetDefaultIcons()` 可以传入内存中的 Skia 图像。`SetIconProvider()` 可按节点 ID 覆盖默认图标，返回空图像时继续使用默认图标。`show-icons="false"` 隐藏图标并收回图标占位。

`indent` 或 `SetIndent()` 设置每深入一级增加的水平距离，默认 14 个逻辑像素。`GetIndent()` 返回配置值。很深的层级会按当前宽度限制视觉缩进，行点击与箭头位置使用同一计算。

`SetExpanded()` 控制展开状态。`Select()` 和 `ScrollToNode()` 使用稳定 ID。`InsertNodes()`、`RemoveNode()`、`ReplaceNode()` 和 `VisitNodes()` 可以操作整棵树或指定子树。`ApplyEdits()` 按顺序校验并原子提交插入、删除、替换和移动，批中可以引用前一操作插入的节点。结构修改一次性重建索引，展开、折叠和随机定位使用对数级查询或更新。层深由数据决定，遍历不会使用递归调用栈，视觉缩进会为文字保留空间。

`ClearChildren(id)` 保留父节点并删除全部后代，`Clear()` 清空整棵树与选中状态。`SetNodeEnabled(id, false)` 禁用单行的选择、激活与拖放，键盘导航跳过该行。可通过 `IsNodeEnabled(id)` 查询。子节点拥有独立状态。

可为还没有加载子数据的节点设置 `TreeNode::expandable_ = true`。收到 `node-expanded` 后，应用可读取数据并调用 `InsertNodes()` 更新子节点。`PickNode(point)` 可在右键事件中取得行 ID，再用项目的菜单组件显示对应操作。

`multi-select="true"` 或 `SetMultiSelect(true)` 开启多选。Ctrl 点选在 Windows 与 Linux 上切换单行，macOS 使用 ⌘。Shift 点选及 Shift 加方向键选择可见范围，Ctrl 或 ⌘ 加 A 选择当前已展开的可用节点。连续选区以区间存储，选择范围不创建行组件，也不读取标签或图标。禁用或折叠造成不可选的节点会从选区移除。

`GetSelection()` 返回主选中节点。`GetSelectedCount()` 返回选区大小，`VisitSelection()` 按显示顺序枚举 ID，`SetSelectedNodes()`、`SelectRange()` 和 `ToggleSelection()` 可在 C++ 中修改选区。`selection-changed` 携带主节点 ID，`selection-set-changed` 携带选区大小。启用 `on-node-context-menu` 后，右键已选行保留现有选区。

拖放默认关闭，可通过 XML 或 `SetDragEnabled()` 打开。拖到行边缘前后插入，拖到分支中部移入该分支，靠近视口边缘时自动滚动。如果从已选行开始拖动，最外层的选中子树作为一批移动，任一落点检查失败都会拒绝整批。树会拒绝循环移动。应用可用 `SetDropFilter()` 限制落点。`node-expanded`、`node-collapsed`、`node-activated` 和 `selection-changed` 携带十进制节点 ID，清空选中时值为空。`node-moved` 携带三个以空格分隔的字段，即源 ID、目标 ID 和 `before`、`inside` 或 `after`。移动多棵子树时还会发出一次 `nodes-moved`，值为移动的子树数。

用 `FindNext()` 查找标签中的子串，支持前后查找、循环、大小写选项和只查当前已展开的节点。默认可查折叠分支，也能通过 `SetSearchProvider()` 接入应用的数据索引。默认搜索只读取节点标签。查找结果可以交给 `SearchAndReveal()` 展开祖先、选中并定位。

`EnsureNodeVisible(id, options)` 可以定位折叠分支中的节点，`ScrollToNode(id, options)` 用于已经展开的节点。`TreeScrollOptions` 支持最近边缘、顶部、居中与底部四种对齐。把 `duration_` 设为正值可按原生帧时钟平滑滚动，系统启用减弱动态效果时直接定位。`IsNodeInViewport()` 检查当前实际可见区域，`CancelScrollAnimation()` 可中断动画。鼠标按下、滚轮或 Esc 也可接管滚动。

`nodes-changed` 在结构提交后携带节点总数，`node-enabled` 和 `node-disabled` 携带状态变化的节点 ID。`node-found` 和 `node-revealed` 携带节点 ID，`search-miss` 携带搜索词。`scroll-animation-started` 携带目标偏移，`scroll-animation-finished` 和 `scroll-animation-cancelled` 携带实际偏移，单位均为逻辑像素。

在组件展台选择 `TreeView`。输入 `record-500000` 并点击 Find next 可以测试搜索、展开和动画定位。运行 `xmake run ui_tests --tree-view` 可以验证百万节点、百万层单链、图标、搜索、键鼠操作和批量修改。原生动画及提交测试使用 `xmake run ui_tests --native-tree-view cpu` 或 `gpu`。

### 多级菜单与输入框右键菜单

`MenuWindow::Open` 可以在任意已布局元素的位置打开菜单，坐标使用该元素的逻辑像素。`MenuItem` 支持位图、SVG、禁用行、分隔线和子菜单。悬停有子菜单的行时会打开下一层工具窗，并在接近屏幕边缘时向另一侧展开。每次只创建当前打开的层级，选择命令后关闭整条菜单。

```cpp
const bool opened = MenuWindow::Open(
    *editor,
    {{.text_ = "导出", .children_ = {
        {.text_ = "纯文本", .on_select_ = exportText},
        {.text_ = "JSON", .on_select_ = exportJson},
    }}},
    SkPoint::Make(20, 36),
    {.width_ = 200, .hover_ = SkColorSetRGB(215, 229, 248)});
```

所有 `TextField` 派生编辑器共用右键菜单，支持剪切、复制、粘贴、全选和清空。清空走正常编辑路径并支持撤销，密码字段禁用剪切和复制。应用可以监听 `context-menu` 并调用 `PreventDefault()` 接管默认菜单。菜单文案可通过 `ui.edit.cut`、`ui.edit.copy`、`ui.edit.paste`、`ui.edit.select-all` 和 `ui.edit.clear` 配置。

独立菜单窗、下拉窗和所有子菜单默认使用 Skia CPU 渲染。需要 GPU 的菜单可设置 `MenuStyle::render_mode_ = RenderMode::GPU`。回退到客户区内绘制的弹层随所属窗口渲染。

`xmake run ui_tests --native-appkit-popup` 在真实 AppKit 窗口中验证下拉菜单随窗口缩放，移到屏幕边缘时翻转，以及鼠标选中、键盘取消、点击外部关闭和连续开关后的资源释放。

### 月历与日期选择

`CalendarView` 用 Yoga 排列月历，用 Skia 绘制日期和选择状态。`DatePicker` 用同一个月历作为弹层。两者都支持 `date`、`minimum-date`、`maximum-date`、`disabled-dates` 和 `first-weekday`。日期使用 `YYYY-MM-DD`。上下限可包含在选择范围内，单个禁选日期用 `|` 分隔。星期从周日 `0` 到周六 `6`。方向键移动一天或一周，Shift 加上下方向键移动一月，Home 和 End 移动到月内边界，Enter 和空格确认。Escape 取消弹层预览并恢复焦点，Tab 关闭弹层并继续遍历。

```xml
<Flex gap="12">
  <CalendarView date="2028-02-29" minimum-date="2028-02-01" first-weekday="1"
                accent-color="#275FC9" on-date-changed="setCalendarDate" />
  <DatePicker placeholder="Choose a review date" maximum-date="2028-12-31"
              calendar-background="#FFFFFF" calendar-accent-color="#275FC9" allow-clear="true"
              on-date-changed="setReviewDate" on-date-input-invalid="showDateError" />
</Flex>
```

`date-changed` 在实际值变化时发送 ISO 字符串，清空时发送空字符串。`CalendarView` 另有 `date-selected`，每次用户确认都触发。同一窗口可以用主题设置月历背景、边框、字色、字体和选中颜色。日历读取语言文件中的 `calendar.first-weekday`、`calendar.month-title` 和 `calendar.weekday.sun` 到 `calendar.weekday.sat`。日期选择器读取 `calendar.placeholder` 和 `calendar.date-label`，日期格式模板支持 `{year}`、`{month}` 和 `{day}`。

`DatePicker` 默认可以直接键入或粘贴 `YYYY-MM-DD`。它使用同一个日期模型校验手动录入和日历选择。Enter 或离开编辑区确认有效内容，Escape 放弃当前草稿。非法草稿在 Enter 后保留供修改，并触发 `on-date-input-invalid`，事件值为原始文本。离开编辑区时恢复上次确认的值。编辑期间保留 IME 预编辑、选区、撤销和重做，失焦后可按当前语言显示日期。通过 `input-read-only="true"` 切换为日历选择，`allow-clear` 控制清除按钮，点击时触发 `on-clear`。

`DateRangePicker` 使用同一个月历逐步选择起止日期，可跨月导航。选第一个日期后，鼠标或方向键预览区间，两端都确认后才触发 `on-date-range-changed`。日历选择自动将两端按日期排序。禁选配置限制两个端点，区间中间可以包含禁选日期。Escape 或点击弹层外部放弃未完成的选择。输入栏也可直接编辑 `YYYY-MM-DD|YYYY-MM-DD`。输入和 XML 值需按日期排序。C++ 中用 `DatePicker::SelectionMode::RANGE` 构建，用 `SetDates()` 与 `GetDates()` 一次读写两个端点。`calendar.range-placeholder` 和 `calendar.range-label` 可用于本地化空值提示和显示文本，显示模板支持 `{start}` 和 `{end}`。

```xml
<DateRangePicker date-range="2028-02-26|2028-03-05" width="100%" height="36"
                 minimum-date="2028-02-01" disabled-dates="2028-03-01"
                 calendar-range-color="#DBEAFE" on-date-range-changed="setProjectDates"
                 on-date-range-input-invalid="showDateError" />
```

单日期和区间选择器都可以用 `calendar-width` 和 `calendar-height` 独立设置下拉面板大小。宽度为 `0` 时跟随输入栏。运行中可用 `SetCalendarSize()` 调整已打开的面板。

日历和日期选择器的 XML 样例在 [calendar.xml](../../benchmark/ui/samples/design/calendar.xml)，可通过设计稿预览工具打开。

```sh
xmake run ui_design_preview --layout benchmark/ui/samples/design/calendar.xml \
  --theme benchmark/ui/samples/design/calendar-theme.xml --size 700 416
```

### 运行时调整组件尺寸

所有 `Element` 组件共用 `SetSize(SkSize)` 和 `SetSize(width, height)`。前者使用逻辑像素，后者接受和 XML 相同的值，例如 `SetSize("75%", "auto")`。两轴都通过校验后才更新尺寸。用 `SetAttribute()` 可以单独更新一轴，或设置 `min-width`、`min-height`、`max-width` 和 `max-height`。约束设为 `none` 即移除该约束。Yoga 在下一帧按父容器重新布局，绘制阶段应用屏幕像素倍率。自定义弹层可用 `Popup::Resize()` 在打开时调整尺寸并保留内容和焦点。

Qt 对照以 Qt Widgets 官方组件目录为基准。还需要独立实现可编辑下拉选择、日期区间、时间和富文本编辑，分组框和工具盒，表格树与列视图、菜单栏、工具栏、状态栏、停靠和文件、颜色等专用对话框。现有分割容器仍有独立分隔控件和完整窗格折叠等功能差距。数值步进框后续还需支持本地化小数分隔符和长按连发。布局、数据模型与委托、无障碍和专用图形场景也需要继续补齐。 [Qt Widgets 官方组件目录](https://doc.qt.io/qt-6/widget-classes.html)

Ant Design 6.7.2 的组件和行为逐项记录在 [组件验收清单](../../benchmark/ui/ant-design-acceptance.md)。

## 引擎验收

桌面引擎的交付验收覆盖 AppKit、Win32、X11 和 Wayland。

1. 非客户区可自定义，标题栏、窗口按钮、拖动和边缘缩放在各自的系统消息循环中可用。
2. 组件支持 normal、hover、focus、disabled 四种状态。下拉菜单验证锚点、屏幕边缘、键盘选择和关闭。WebView 从发布目录验证加载、导航、UA、JavaScript 和与 Skia 控件混排。
3. Yoga 布局验证绝对定位、尺寸变化、局部重排和复杂树的布局耗时。
4. 每个窗口在创建时单独选择 CPU 或 GPU，默认请求 GPU。GPU 场景验证实际提交后端和零像素回读，包含 tile 与 WebView 混合场景。
5. 动画通过简洁的接口支持关键帧、缓动、组合、序列和取消，按原生显示节拍验收。
6. 滚动条外观可定制，验证惯性、拖动、滚轮，以及不等高条目的快速滚动和高度更新。
7. XML 可创建界面和自定义组件，支持属性、主题、文本资源及事件绑定。
8. 元素树可以动态挂接、移除和销毁，验证事件分发期间变更，以及焦点、动画和原生组件资源的释放。
9. 系统托盘可定制图标、提示和菜单，验证点击回调、退出清理及桌面托盘服务重启后的恢复。托盘实现位于 [Platform 模块](../platform/README.md#全局快捷键和系统托盘)。
10. 分别跑 5 万条数据的虚拟列表和 5 万个可见元素的密集场景。60 Hz 环境以 60 FPS 为目标，记录帧间隔、布局与绘制耗时、输入到提交延迟和内存占用，并注明分辨率、像素比例和 GPU。

项目级易用性和稳定性以 Qt Widgets 的同功能实现作对照。使用同一组交互任务检查 XML 创建界面、绑定事件、注册自定义组件、替换主题和处理布局错误，记录所需步骤、修改文件和诊断可读性。 [Qt Designer 的 XML 界面](https://doc.qt.io/qt-6/designer-using-a-ui-file.html)

稳定性验证覆盖 AppKit、Win32、X11 和 Wayland 的窗口生命周期、焦点、输入法组合与提交、剪贴板、拖动缩放、视图树变更以及大列表快速跳转和追加。大列表对照使用相同数据、窗口尺寸、像素比例、测试操作与构建模式，分别记录首屏、滚动、输入延迟、内存和错误。Qt 侧使用列表模型和委托。 [Qt 模型与视图](https://doc.qt.io/qt-6/model-view-programming.html) [Qt Test](https://doc.qt.io/qt-6/qtest-overview.html)

`xmake run ui_tests --benchmark-dense` 在 1600×800 逻辑像素、2× 的 Skia 光栅表面上分别绘制两万个实色元素和两万个每帧改变颜色的自绘元素。每个场景测量 160 帧，校验各元素的绘制结果，并统计超过 16.67 ms 的帧数。`xmake run ui_chat_demo --benchmark` 另行测量每张列表 20 万条记录时的滚动和批量刷新。两项基准的计时范围是 CPU 上的布局、更新或光栅化。

`xmake run ui_tests --benchmark-picking` 测量 5 万个同级元素下的组件拾取，分别统计首次查询、网格命中、空白区域和最上层命中。固定位置容器可在拾取与局部 tile 重录时共享空间索引。布局和层级变化会使索引失效，频繁变化时继续使用逆绘制顺序查询。组件变换与自定义容器偏移仍走精确的命中判断。

```sh
xmake run ui_tests --benchmark-dense-native 20000 gpu
xmake run ui_tests --benchmark-dense-native 50000 gpu
xmake run ui_tests --benchmark-dense-native 50000 cpu
xmake run ui_tests --benchmark-dense-native 50000 gpu fills
xmake run ui_tests --benchmark-dense-native 50000 gpu damage
xmake run ui_tests --benchmark-dense-native 50000 gpu shared-tiles
xmake run ui_tests --benchmark-dense-native 50000 gpu animated-fills
xmake run ui_tests --benchmark-dense-native 50000 gpu independent-fades
xmake run ui_tests --benchmark-dense-native 50000 gpu secondary-damage
xmake run ui_tests --show-dense-tiles
xmake run ui_tests --benchmark-layout
xmake run ui_tests --benchmark-list-heights
```

原生密集基准使用 800×500 逻辑像素的窗口。每个自绘元素占据一块可见区域，每帧切换颜色。预热 12 帧后测量 160 个原生显示节拍驱动的帧，逐帧检查渲染模式与实际自绘调用数。报告记录首次 Yoga 布局、帧准备和绘制、原生提交和提交间隔。渲染计时截止到后端接收提交。

在 Apple Silicon 的 macOS Release 构建上，物理尺寸为 1600×1000，输出为 60 Hz。2 万元素使用 Metal 时每秒提交 60.07 帧，帧准备到提交的 p95 为 8.42 ms。5 万元素使用 Metal 时每秒提交 51.49 帧，p95 为 19.61 ms，其中准备和绘制的 p95 为 18.67 ms。5 万元素使用 CPU 时每秒提交 35.96 帧，p95 为 16.39 ms，提交间隔的 p95 为 32.98 ms。

`fills` 使用交错颜色的普通元素绘制同尺寸的网格。GPU 合批处理共享裁剪和坐标变换的连续不透明实色矩形，保持子元素的绘制顺序。每批包含至多 1024 个矩形，5 万个矩形在此场景中由 49 次 Skia 绘制调用提交。同一台 macOS 主机上，两轮配对测试测得完整帧工作 p95 从 13.53–14.23 ms 降到 1.32–5.70 ms。GPU 回归逐像素比较合批和逐个绘制的输出，覆盖分批边界、缩放、裁剪、叠放和自绘穿插。

`damage` 让 5 万个自绘元素始终可见，每帧只改变一个元素。macOS Metal Release 在 1600×1000 物理像素、2× 和 60 Hz 下，每个采样帧的自绘回调由 50,000 次降到 4 次。原生完整帧工作 p95 从 20.28 ms 降到 5.29 ms，局部补绘每秒提交约 60 帧。`--show-dense-tiles` 打开相同规模的交互网格，鼠标移动时只更新原先和当前的高亮元素。

`secondary-damage` 额外打开一个小窗口，让被测窗口保持可见并覆盖失去焦点的路径。原生密集基准检查显示节拍的时间顺序，并拆开每轮最长间隔和所有超过 1.5 个刷新周期的提交间隔。报告包含上一帧提交到本帧所用的订阅、原生节拍到达、绘制目标获取、Skia 绘制和后端提交。Core Video 转发的帧另外记录从工作线程入队到 UI 接收，原生目标时间戳只在同一时钟域内比较。

macOS ARM64、1600×1000、2×、60 Hz 的局部更新场景中，第一组 CPU 和 Metal 各运行三轮，Metal 的平均提交率为每秒 59.98 帧，最长间隔为 17.37 ms。第二组交替运行普通窗口和双窗口后，单窗口 Metal 的一次 108.37 ms 间隔中，97.47 ms 发生在上一帧提交到本帧所用的订阅之间。双窗口 Metal 的一次 91.95 ms 间隔中，Core Video 入队到 UI 接收占 75.16 ms，相邻原生目标时间戳相差 16.67 ms。两帧从获取绘制目标到后端提交分别耗时 0.33 ms 和 0.48 ms。

统一使用 AppKit 屏幕节拍后，在同分辨率下交替执行单窗口和双窗口各三轮。Metal 提交率为 59.98–60.00 帧每秒，960 个采样帧全部由 AppKit 屏幕节拍驱动。提交间隔 p95 为 16.91–17.17 ms，最长为 28.70 ms，有两个间隔超过 25 ms。双列表各 5 万条数据的原生滚动和批量更新分别以每秒 60.00 和 59.95 帧提交，80 次原生缩放从请求到提交的 p95 为 4.91 ms。本轮原生键盘基准因测试窗口失去前台焦点而中止，AppKit 输入法会话回归通过。

加入变换动画后在 30 Hz 输出上复测 `--benchmark-dense-native 50000 gpu damage`。160 帧全部随原生节拍提交，仍然每帧调用 4 次自绘。全帧工作 p95 为 1.27 ms，提交间隔 p95 为 33.80 ms。场景每帧改变一个元素。

跳过没有帧源的子树后，同机复测中局部补绘的完整帧工作 p95 从 5.45 ms 降到 1.16 ms。5 万个自绘元素每帧都变化时，完整帧工作 p95 为 19.57 ms，约每秒提交 52 帧。

WebView 发布回归同轮从 macOS 安装目录复测了 5 万个可见元素的两个 Metal 场景。1600×1000 物理像素、2×、30 Hz 下，两项均提交 160 个原生节拍帧，提交率均为 30.00 帧每秒。单元素更新每帧调用 4 次自绘，完整帧工作 p95 为 1.35 ms。5 万个元素每帧同时变化时，完整帧工作 p95 为 19.91 ms，高于 60 Hz 下每帧 16.67 ms 的预算。

在 Apple M4 的 60 Hz 输出上复测。1600×1000 物理像素、2× 下，单元素更新提交率为 60.00 帧每秒，完整帧工作 p95 为 0.27 ms。5 万个自绘元素逐帧同时变化时，提交率为 49.76 帧每秒，完整帧工作 p95 为 20.21 ms。两张各 5 万条数据的变高虚拟列表在 1960×1340 物理像素下通过滚动、批量更新和输入并发验收。混合场景提交率为 60.00 帧每秒，活跃工作 p95 为 0.48 ms，最多实例化 24 个会话和 21 条消息，记录到的滚动 GPU 回读为零。

绘制遍历复用同级元素的父级裁剪范围。叶节点的最后一次自绘使用外层画布保存状态。Apple M4 Metal 在相同 1600×1000 物理像素、2×、60 Hz 下各测两轮。5 万个自绘元素每帧都变化时，完整帧工作 p95 从 19.85–20.27 ms 变为 18.88–19.95 ms，提交率从 50.79–50.88 帧每秒变为 51.36–53.36 帧每秒。GPU 像素回归覆盖了自绘越界裁剪、画布状态恢复和离屏自绘跳过。同轮两张各 5 万条数据的列表通过混合负载门槛，提交率为 60.03 帧每秒，滚动 GPU 回读为零。

`--benchmark-layout` 在 50,000 个 flex-wrap 子项上分别计时纯 Yoga 缩放、完整 Element 缩放和行高改动。纯 Yoga 缩放覆盖无边距样式、四分之一子项设置边距等属性、以及全部子项设置这些属性。Yoga 为每个容器的逐行布局复用临时数组，只有存在可伸缩子项且确实有剩余空间时才执行第一阶段的约束分配。布局回归覆盖换行、无换行、双向布局、最小最大尺寸、自动边距和 `display: contents`。

同机交替运行的独立 Yoga 测试中，5 万个子项交替换行时，每次布局的临时分配请求从 251 次、100,600,000 字节降到 9 次、4,088 字节。两版重排耗时的 p95 均约为 46–47 ms。512 棵不同的布局树在六种尺寸和方向组合下的前后结果校验一致。

后续在边距、内边距、边框和定位偏移未设置时跳过对应的查找，像素取整改用截断计算小数部分。两轮同机交替测试中，无边距样式的缩放 p95 从 51.2–51.4 ms 降到 48.1–48.7 ms，四分之一子项设置这些属性时从 54.3–55.1 ms 降到 52.8–53.0 ms。全部子项设置这些属性时，p95 从 60.8–62.5 ms 变为 62.9–63.1 ms。4,096 次布局与 100 万组像素取整的结果哈希前后一致。布局对照包含样式复制及清除、双向布局、测量节点的取整和小数像素比例。

行高索引基准单独测量 5 万行模型的累计位置更新。一次更改 512 行的平均耗时从约 3.34 µs 降到 0.60 µs，一次更改全部 5 万行从约 235 µs 降到 56 µs。下方的原生聊天基准测量完整的滚动与更新路径，同轮配对测试中滚动时批量更新约每秒提交 60 帧，提交间隔 p95 为 16.78 ms。输入到提交的 p95 为 16.84 ms，滚动与输入结束时进程峰值常驻内存约为 137 MiB。

使用估算行高的列表也会在批量更新时合并累计高度和已测行数。同机 Apple M4 Release 交替跑两轮，5 万行索引中一次更新 512 行的平均耗时由 13.89–14.92 µs 降到 0.78–0.80 µs，一次更新全部 5 万行由 695–703 µs 降到 78–80 µs。回归还校验了非整数估算下按行索引跳转、批量更新视口上方的行时保留滚动锚点，以及非法批次不改变索引。

布局回填会跳过行高未变的已测行，并按连续的变化区间合并索引更新。只有本轮实际写入行高时，才记录并恢复滚动锚点。24 行连续变化的索引回填微基准在同机交替运行，CPU 时间由每次 0.964–0.965 µs 降到 0.309–0.314 µs。24 行高度均未变化时，由 0.283–0.295 µs 降到 0.012–0.013 µs。计时覆盖测量结果的比较、索引更新及更新前的锚点查找。

在有窗口管理器的桌面会话中运行 `xmake run ui_chat_demo --benchmark-native`。Linux 可追加 `x11` 或 `wayland` 指定后端。程序打开真实窗口并装载各 5 万条会话和消息，先经滚轮命中测试连续滚动两张列表，再在滚动期间每帧批量更新 512 条消息的行高并刷新已实例化的行。随后测试文本提交、退格、系统最大化和还原。报告记录提交率、原生节拍等待、收到节拍到开始绘制的时间、Skia 绘制、GPU 像素读回、后端提交、输入延迟、峰值常驻内存和实例化行数。X11 还记录原生刷新计数跨过多个刷新周期的次数。读回时间包含等待 GPU 完成前序绘制的时间。批量更新阶段另计处理输入、更新、布局、绘制及提交的实际工作耗时。60 Hz 输出每帧预算约 16.67 ms。计时截止到后端接受或排队提交像素，合成器最终呈现时间需要另行测量。

原生键盘基准分别在空闲编辑器和两张列表持续滚动、每帧更新 512 行时交替输入 `a` 与退格，各验证 32 次。每次先核对输入框实际内容，再匹配首次在编辑后开始绘制且已提交的帧。报告分开记录编辑处理、等待绘制和帧工作，以及分发到提交的总延迟。计时从按键进入编辑器事件分发开始，截止于窗口后端提交。AppKit 使用本进程的事件队列，Win32 使用本进程窗口的消息队列。Linux 驱动为每轮创建独立 Xvfb 桌面，再通过 X11 或嵌套 Weston 注入键盘事件。 [AppKit 事件队列](https://developer.apple.com/documentation/appkit/nsapplication/postevent(_:atstart:)) · [Win32 消息队列](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-postmessagew)

```sh
xmake run ui_chat_demo --benchmark-native --verify-performance
xmake run ui_chat_demo --benchmark-native-input
xmake run ui_chat_demo --benchmark-native-input --verify-performance
xmake run ui_chat_demo --benchmark-native-input --rolling --verify-performance
xmake run ui_chat_demo --benchmark-native-input --200k --rolling --verify-performance
python3 benchmark/ui/tests/chat-native-keys.py /path/to/ui_chat_demo x11
python3 benchmark/ui/tests/chat-native-keys.py /path/to/ui_chat_demo wayland
```

基准记录每次提交的间隔，报告 p50、p95、最大值及长帧数量。批量更新另外记录行高更新、可见行刷新、绘制目标获取、Skia 绘制和后端提交各阶段的耗时。`--verify-performance` 要求输出报告刷新率，并核对实际使用的 Skia 渲染模式。纯滚动、边滚动边更新及三项并发各阶段都要求平均提交率处于刷新率的 95% 至 105%，间隔 p95 不超过 1.5 个刷新周期，最长间隔不超过 3 个周期。批量更新阶段的实际工作 p95 上限为 1 个周期，键盘分发和连续缩放各自到提交的 p95 上限为 2 个周期。超出任一边界时进程返回非零。可用 `--benchmark-native --verify-performance` 单独验收滚动和窗口几何，并通过宿主接口检查文本提交和退格。原生键盘与滚动并发的验收使用 `--benchmark-native-input --verify-performance`。没有刷新率的 Xvfb 输出仍可用默认模式记录完整测量。

三项并发也验收实际工作 p95，计入列表更新、编辑处理和绘制提交，预算为一个刷新周期。最长间隔会同时列出列表工作、绘制目标获取、Skia 绘制、提交和可用的原生节拍时间，便于定位应用工作与显示等待各自占用的时间。

AppKit CPU 在 1960×1340 物理像素、2×、30 Hz 下通过 `xmake run ui_chat_demo --renderer cpu --benchmark-native-input --verify-performance`。双列表各有 5 万条逻辑数据，每帧批量更新 512 行并同时滚动和验证键盘输入，平均每秒提交 30.15 帧，提交间隔 p95 为 42.04 ms，实际工作 p95 为 11.84 ms。键盘分发到提交 p95 为 2.89 ms，80 次连续缩放均在对应节拍提交，p95 为 3.22 ms。两张列表共最多实例化 33 行，恢复窗口大小后进程峰值常驻内存为 252.50 MiB。最慢帧的后端提交耗时 9.03 ms，原生节拍间隔为 33.33 ms。

Linux ARM64 虚拟机用 Mesa 软件驱动运行 Skia GPU 路径，分别以 X11、Wayland、Wayland、X11 的顺序在独立桌面运行。两轮 Wayland 在滚动、更新与打字同时进行时每秒提交 59.07–59.09 帧，按键分发到提交的 p95 为 13.72–14.16 ms，峰值常驻内存为 217.04–217.57 MiB。X11 两轮分别每秒提交 55.73 和 59.39 帧，p95 为 23.50–30.60 ms，峰值常驻内存为 206.51–211.70 MiB。两个后端的编辑处理 p95 均不超过 0.05 ms。X11 的延迟变化发生在等待绘制与绘制到提交阶段，物理 X11 输出仍待复核。

AppKit Metal 在 1960 × 1340、2×、60 Hz 的严格原生键盘轮次通过。批量阶段的行高更新与可见行刷新 p95 均为 0.02 ms，Skia 绘制 p95 为 1.11 ms，整帧工作 p95 为 1.78 ms。更新、滚动和按键同时发生时每秒提交 59.99 帧，按键分发到提交 p95 为 1.28 ms，连续缩放 p95 为 2.50 ms，峰值常驻内存为 137.62 MiB。同一轮的 AppKit CPU 通过独立滚动和缩放验收，原生键盘在混合负载期间未能将按键入队。

加入滚动追加与淘汰 API 后，AppKit Metal 在 1960×1340、2×、30 Hz 下复跑 `--benchmark-native-input --verify-performance`。双列表各 5 万行，滚动、每帧批量更新行高及键盘输入并发时，提交率为 30.00 帧每秒，实际工作 p95 为 0.58 ms，按键分发到提交 p95 为 0.63 ms。80 次连续缩放的请求到提交 p95 为 1.35 ms。两张列表最多分别实例化 18 和 15 行，峰值常驻内存为 138.08 MiB。滚动追加与淘汰本身由 `--native-frame-coalescing` 验证。

`--rolling` 在两个批量阶段各帧淘汰最旧的 192 条消息并追加同样数量的新消息，历史始终保留 5 万条。它检查原行实例、文本、滚动偏移以及最后能否滚到最新消息。Linux 键盘驱动也接受 `--rolling`。AppKit Metal 在 1960×1340、2×、60 Hz 的严格验收中，通过了共 187 批、35,904 条记录的追加和淘汰。滚动、批量更新与键盘输入并发时每秒提交 59.99 帧，帧间隔 p95 为 17.77 ms，按键到提交 p95 为 2.50 ms。80 次缩放均在对应节拍提交，p95 为 3.60 ms。还原窗口后，进程峰值常驻内存为 139.84 MiB，两张列表最多共实例化 45 行。

同一显示配置下，AppKit CPU 也通过了滚动更新的严格验收。滚动、更新与键盘输入并发时每秒提交 60.20 帧，帧间隔 p95 为 22.26 ms，实际工作 p95 为 7.59 ms。80 次缩放均在对应节拍提交，p95 为 4.14 ms。

AppKit 在临时的 60 Hz 系统显示输出上走 Metal，物理客户区为 1960×1340，倍率为 2×。两张列表滚动、每帧批量更新与打字同时进行时每秒提交 60.00 帧，按键分发到提交的 p95 为 17.39 ms，编辑处理的 p95 为 0.04 ms，峰值常驻内存为 136.28 MiB。窗口已显示但没有键盘焦点时，从当前显示器的 Core Video 获取原生节拍。`xmake run ui_tests --native-appkit-clock` 验证连续两次原生回调及后续帧提交。

本次 AppKit GPU 回归在 1960×1340 物理像素、2× 和 60 Hz 下，纯滚动与每帧更新 512 行都测得每秒提交 60.00 帧。批量更新的实际工作 p95 为 0.48 ms，文本编辑到提交的 p95 为 16.75 ms。两张列表合计最多实例化 45 行，整个过程峰值常驻内存为 137.11 MiB。窗口最大化与还原分别在约 354 ms 和 352 ms 后提交目标尺寸的画面。

AppKit 上，同一基准还会在最大化之前按原生显示节拍执行 80 次客户区尺寸变化，从 980×670 逻辑像素缩到 900×630，再回到原尺寸。每一步核对提交尺寸与布局，并分别报告尺寸请求到提交、表面获取、绘制和原生提交的时间。显示回调发出的尺寸变更纳入当前帧的几何快照。绘制期间发生的新变更仍会作废旧尺寸的帧。修复前，80 次更新都在后续帧才提交，尺寸请求到提交的 p95 为 5.95–6.63 ms。修复后，80 次更新均在本次显示节拍内提交，p95 为 4.30 ms。回归同时覆盖绘制途中改变尺寸的情况。

`xmake run ui_tests --native-frame-coalescing` 用原生窗口和 5 万条虚拟列表回归重绘合并。显示回调修改列表并请求重绘时，AppKit 的节拍内提交次数由两次降到一次。绘制过程中再次请求重绘时，第二帧仍会提交。测试使用随后两个只请求时钟、不请求绘制的节拍检查额外提交，并可在 Linux 追加 `x11` 或 `wayland` 参数。同轮 AppKit CPU 严格验收在 60 Hz 下通过，双列表滚动、批量更新和键盘输入并发时每秒提交 60.34 帧，输入到提交的 p95 为 3.08 ms。80 次缩放均在对应节拍提交，p95 为 2.97 ms。

窗口获得或失去系统键盘焦点时，有焦点控件、弹出层或 WebView 的组件树会安排绘制，以更新光标、关闭弹出层或同步嵌入浏览器状态。普通列表在窗口激活时可以沿用已提交的画面。修复前帧合并回归在 30 轮中有 4 轮因 AppKit 激活窗口而多提交一帧，修复后连续 40 轮通过。

同轮 macOS Release 在 1960×1340、2×、60 Hz 的输出上通过 CPU 和 Metal 严格验收。双列表各 5 万行，滚动、批量更新及打字并发时，Metal 每秒提交 59.98 帧，活跃帧工作 p95 为 3.24 ms，按键分发到提交 p95 为 3.16 ms。CPU 对应为每秒 60.36 帧、8.40 ms 和 2.29 ms。80 次连续缩放的请求到提交 p95 分别为 4.05 ms 和 2.13 ms。两种渲染路径最多实例化 24 条会话和 20 条消息，进程峰值常驻内存分别为 141.59 MiB 和 219.06 MiB。Metal 滚动期间像素回读为零。

节拍回调内到期的视图重绘请求合并到当前帧。使用 AppKit 原生显示节拍交替验证五轮，修复前均推迟到下一拍，修复后均在当前拍提交一帧，随后的时钟请求只交付回调。另有一次独立启动在此前的重绘合并阶段观测到额外提交。

本轮以相同的 Skia m145 SDK 在 1960×1340、2×、30 Hz 下通过 Metal 和 CPU 的严格验收。双列表并发滚动、更新、输入时，Metal 和 CPU 分别每秒提交 30.00 和 30.05 帧，键盘分发到提交 p95 分别为 3.59 和 1.96 ms，80 次缩放的提交 p95 分别为 5.55 和 2.25 ms。两条路径各最多实例化 33 行，还原后进程峰值常驻内存分别为 138.31 和 252.11 MiB。

X11 使用独立的 XCB 连接发出同样的 80 次尺寸请求，检查窗口管理器和 X Server 的异步配置最终得到对应尺寸的帧。报告另列等待新尺寸期间提交的其他帧，以及从收到原生几何事件到提交的时间。

Win32 按显示节拍调整现有 HWND 的客户区，使用与 AppKit 和 X11 相同的 80 步序列。Wayland 的连续缩放使用下方的独立 `wayland-configure.sh` 验证，由测试合成器发送 `xdg_toplevel.configure`。

另一次在同一 Xvfb 虚拟桌面上连续运行三轮 X11 键盘基准，滚动、更新与打字同时进行时每秒提交 59.72–60.12 帧，按键分发到提交的 p95 为 15.01–26.97 ms。纯滚动及带更新的 180 帧中没有跳过 Present 刷新计数，服务端相邻通知的时间戳间隔 p95 为 28.12–29.19 ms。客户端收到节拍到绘制的 p95 小于 0.01 ms，后端提交工作 p95 为 4.23–4.35 ms。这组测量覆盖虚拟输出和 Mesa 软件驱动，物理屏幕的呈现延迟仍待测量。

最新 AppKit 回归在 2×、60 Hz 下验证了全部 80 次尺寸变化都在同一显示节拍提交，尺寸请求到提交的 p95 为 1.51 ms，期间没有提交其他尺寸。两阶段滚动均为约 60 帧每秒。

在 Apple M4 的 1960×1340、2×、60 Hz 输出上，两轮 Metal 验收均通过。三项并发的提交率为 59.95–59.98 帧每秒，间隔 p95 为 18.02–18.43 ms，按键分发到提交的 p95 为 3.33–3.64 ms。连续缩放 p95 为 1.84–2.11 ms，峰值常驻内存为 138.61–139.02 MiB，两个列表合计最多实例化 44 行。较早一轮 Metal 中，验收发现一次 83.52 ms 的批量更新提交间隔。另一次选用 CPU 的验收测得纯滚动 55.74 帧每秒，空闲输入时按键分发到提交的 p95 为 34.16 ms，这两项超出验收边界。

Linux ARM64 的 Xvfb 和嵌套 Weston 各跑一轮，均通过交互检查。三项并发的提交率分别为 59.96 和 59.66 帧每秒，间隔 p95 为 20.56 和 19.60 ms，峰值常驻内存为 222.94 和 225.91 MiB。X11 的 80 次缩放到提交 p95 为 4.59 ms。在未报告刷新率的 Xvfb 会话中另跑一轮严格验收，报告保留测量并返回失败状态。

AppKit CPU 在相同的 1960×1340、2×、60 Hz 条件下以改动前、改动后、改动后、改动前的顺序交替运行。接到显示节拍至开始绘制的 p95 从 6.05–6.45 ms 降至 0.01 ms，三项并发时按键分发到提交的 p95 从 8.46–16.49 ms 降至 2.13–2.48 ms。改动后两轮均通过验收，三项并发的提交间隔 p95 为 21.76–22.94 ms，空闲按键延迟仍在 27.28–28.05 ms。Metal 验收及 AppKit 非前台节拍、缩放和旧帧保留回归也通过。

本轮在 Apple M4 的 1960×1340、2×、60 Hz 输出上复跑，两种渲染模式均通过严格验收。持续滚动、批量更新与打字并发时，Metal 和 CPU 分别每秒提交 59.98 帧和 60.25 帧，间隔 p95 分别为 17.35 ms 和 22.41 ms，按键分发到提交的 p95 分别为 1.80 ms 和 2.53 ms。两种模式均在同一显示节拍内提交全部 80 次尺寸变化，缩放延迟 p95 分别为 2.95 ms 和 2.85 ms。两张列表各有 5 万条数据，合计最多实例化 44 行。整个过程峰值常驻内存分别为 129.88 MiB 和 295.44 MiB，其中 CPU 在缩放前的峰值为 172.98 MiB。AppKit 非前台显示节拍和窗口状态回归也已通过。

AppKit CPU 路径按窗口缓存最多 32 MiB 的栅格存储。只有缓存独占的像素缓冲才可重新绘制，Core Animation 持有的图像保留自己的像素引用。近似尺寸可复用同一容量，超出容量上限或缓存仍被占用时使用临时缓冲。`xmake run ui_tests --native-appkit-resize` 验证跨尺寸复用、旧帧像素、事件跟踪中的缩放和过期帧丢弃。独立的栅格与 Core Graphics 微基准保留前两帧，固定尺寸绘制的 CPU 平均耗时由 0.275–0.281 ms 降到 0.216–0.218 ms，缩放时由 0.240–0.245 ms 降到 0.179–0.181 ms。

同机按原版、新版、新版、原版交替执行原生列表基准。两版 CPU 在连续缩放后都维持约 175–181 MiB 的峰值，最大化后升到约 219–224 MiB，还原后约为 323–325 MiB。两个版本均完成 80 次对应显示节拍的尺寸提交。原版两轮并发输入时均约为每秒 30 次提交，新版两轮分别为 29.97 和 60.29 次，另一次复测为 30.01 次。Metal 对照通过严格验收。独立的 AppKit 缩放和菜单测试通过，组合原生测试中复现了焦点和光标闪烁检查失败。

macOS 14 起，AppKit CPU 路径从窗口当前屏幕订阅显示节拍，跨屏时作废旧的屏幕订阅。Metal 继续使用窗口级节拍，保留原有的非前台回退路径。基准记录连续画面的原生目标时间。 [Apple 的屏幕显示节拍接口](https://developer.apple.com/documentation/appkit/nsscreen/displaylink(target:selector:))

Apple M4 在 1960×1340、2×、60 Hz 下按窗口级、屏幕级、屏幕级、窗口级交替运行。CPU 在两张 5 万条列表滚动、更新和打字并发时，目标时间间隔的 p95 由 33.33 ms 降至 16.67 ms，提交率由每秒 30.14–30.33 提升到 60.25–60.41，按键分发到提交的 p95 由 36.45–38.40 ms 降到 2.21–2.37 ms。独立复测为每秒提交 60.45 帧，按键延迟 p95 为 2.18 ms。屏幕级三轮及 Metal 对照均通过严格验收。AppKit 非前台节拍与实时缩放回归通过，组合原生测试仍可复现光标闪烁检查失败。CPU 两轮屏幕级对照的全程峰值常驻内存为 320.67–325.06 MiB。

对光标检查增加分阶段诊断后，复现的超时发生在应用退到后台时。更新后的回归让编辑器窗口实际取得键盘焦点，从呈现的像素核对光标的两个闪烁周期和重设选区后的显示。随后把焦点交给同一进程的另一个窗口，再切回编辑器，分别验证光标隐藏和恢复。仅在 AppKit 报告应用已停用时重新取得焦点并重试一次完整的闪烁周期。更新后，AppKit 组合原生回归连续五轮通过。

验收使用 `python3 benchmark/run-clean.py`，把 Skia 等 xmake 配置参数传给脚本，可在 `--` 后指定构建和测试命令。目标文件、包构建缓存、xmake 配置和构建工具的临时文件都放入本轮专用目录。成功、失败、Ctrl+C 或收到 SIGTERM 后，脚本清理整个目录。需要保留的报告或截图应写到另行指定的路径。

原生聊天基准同时记录进程峰值和各阶段的当前常驻内存，最后一次基准绘制后再等两个原生显示节拍采样。macOS 额外报告系统内存账本中的 `phys_footprint`，Windows 读取当前和峰值工作集，Linux 的当前值取自 `/proc/self/statm`，用于同机同场景的近似比较。 [Windows 工作集计数器](https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters) · [Linux statm](https://man7.org/linux/man-pages/man5/proc_pid_statm.5.html)

### 候选发布验收

把目标平台的 Skia 和其他 SDK 配置参数传给 `benchmark/run-clean.py`。在 `--` 后运行下面的命令，构建并安装工作台、聊天样例和测试程序。安装目录自带 XML、主题和媒体资源，可复制到目标机器验证。

```sh
python3 -B benchmark/ui/tests/release-check.py --build --native --report /path/to/ui-release.json
```

默认安装目录随本轮编译产物一起清理。指定 `--stage /path/to/empty-directory` 可保留候选包。对已复制的候选包运行 `python3 -B /path/to/candidate/share/nxr-ui/tests/release-check.py --stage /path/to/candidate --native`，无需源码构建。报告单独保存在候选包之外，记录构建提交、工作区变更状态、包内文件哈希、逐项结果和日志。

省略 `--native` 时只跑安装包内容和离屏用例，报告将原生验收标记为待执行。传入 `--native` 后，缺少所选桌面会话或用例失败均返回非零。Linux 默认分别检查 X11 和 Wayland，可用 `--backend x11` 或 `--backend wayland` 指定当前会话。专用 Linux 服务端协议和修改 X11 DPI 的测试继续通过下文的隔离原生套件执行。附加 `--verify-performance` 启用既有显示节拍和性能门槛。

### macOS 原生回归

macOS 14 及以上的 CPU 和 Metal 窗口从 `NSScreen` 获取原生显示节拍。窗口跨屏时重新绑定，焦点变化和 Metal 回退到 CPU 时继续使用同一屏幕的节拍。旧系统或创建屏幕显示链失败时使用 Core Video。`xmake run ui_tests --native-appkit-clock` 验证可见但失焦的 Metal 窗口仍然提交画面，并在应用能够获得焦点时检查两个窗口之间的键盘焦点转移。 [AppKit 屏幕显示链](https://developer.apple.com/documentation/appkit/nsscreen/displaylink%28target%3Aselector%3A%29)

AppKit 在暂时拿不到 Metal drawable 时，合并恢复请求并通过下一次原生显示回调重试。Metal 初始化或提交失效时，同一个窗口改用 CPU 重新绘制，保留 AppKit 内容视图、焦点和原生子视图。`xmake run ui_tests --native-appkit-metal-recovery` 在一帧临时缺失后检查真实的 Metal 呈现，再使 GPU 路径失效并验证 CPU 画面及随后到达的原生显示回调。 [Metal drawable 获取接口](https://developer.apple.com/documentation/quartzcore/cametallayer/nextdrawable%28%29)

在有活动显示输出的 macOS 图形会话中运行。将 `SKIA_SDK` 指向已解压的 macOS Release ARM64 包。下列命令会在同一个临时 Release 构建中逐一验证 Metal 和 CPU，并在任何一项超出性能阈值时返回失败。标准输出包含后端、像素尺寸、刷新率、帧与输入延迟以及峰值常驻内存。 [Skia m145-f2bc5d570a](https://github.com/HumbleUI/SkiaBuild/releases/tag/m145-f2bc5d570a)

```sh
python3 benchmark/run-clean.py -m release --ui_only=y --skia_root="$SKIA_SDK" \
    --skia_libdir="$SKIA_SDK/out/Release-arm64" \
    --skia_libs=skia,skcms,bentleyottmann,dng_sdk,expat,freetype2,harfbuzz,icu,jpeg,jpeg12,jpeg16,jsonreader,piex,png,webp,webp_sse41,wuffs,zlib \
    -- sh -c '
        xmake build ui_tests && xmake build ui_chat_demo && xmake run ui_tests || exit
        xmake run ui_tests --native || exit
        xmake run ui_tests --native-appkit-clock || exit
        xmake run ui_tests --native-frame-coalescing || exit
        xmake run ui_tests --native-appkit-metal-recovery || exit
        xmake run ui_tests --native-appkit-ime-sessions || exit
        xmake run ui_tests --native-appkit-accessibility || exit
        result=0
        for renderer in gpu cpu; do
            xmake run ui_chat_demo --renderer "$renderer" --benchmark-native-input \
                --verify-performance || result=1
        done
        exit "$result"
    '
```

### Windows 原生回归

在带显示输出的 Windows 桌面会话中运行。`SKIA_SDK`、`SKIA_LIBDIR` 和 `EXPAT_SDK` 指向同一目标架构已有的 SDK，`SKIA_LIBS` 填入 Skia 发布包对应的库列表。该入口在一次临时构建中验证 `WM_PAINT`、DXGI、输入、UI Automation 和 GPU 后端回退，再分别以 CPU 和 GPU 跑 5 万条滚动更新。各项测试独立报告，任何一项失败都会使入口返回非零。基准从首帧校验实际渲染模式。`--verify-performance` 另行检查刷新率和帧时间预算。

```powershell
$config = @(
    '-m', 'release', '--ui_only=y',
    "--skia_root=$env:SKIA_SDK", "--skia_libdir=$env:SKIA_LIBDIR",
    "--ui_expat_root=$env:EXPAT_SDK",
    "--skia_libs=$env:SKIA_LIBS"
)
py -3 benchmark/run-clean.py @config -- py -3 benchmark/ui/tests/win32-native-suite.py --verify-performance
```

使用同时包含 OpenGL 和 Ganesh Direct3D 的 Windows Skia SDK 时，可以在同一个临时构建中验收透明窗口。下面的命令会检查实际 GPU 提交、原生显示节拍、连续缩放后的提交尺寸、纹理 tile 的复用，并分别以 CPU 和 GPU 运行透明窗口的 5 万条滚动基准。此流程独立于 WebView2。

```powershell
py -3 benchmark/run-clean.py @config --ui_windows_d3d=y -- py -3 benchmark/ui/tests/win32-native-suite.py --layered-gpu --verify-performance
```

要同时验证 WebView2，把 `WEBVIEW2_SDK` 指向解压后的 SDK，并在 Windows 桌面安装 WebView2 Runtime。加上 `--webview2` 后会检查普通窗口的 CPU、GPU 以及透明窗口的 CPU 路径。与 `--layered-gpu` 一起使用可再检查透明窗口的 GPU 路径。

```powershell
py -3 benchmark/run-clean.py @config --ui_windows_d3d=y "--ui_webview2_sdk=$env:WEBVIEW2_SDK" -- py -3 benchmark/ui/tests/win32-native-suite.py --webview2 --layered-gpu --verify-performance
```

可单独运行 `xmake run ui_tests --native-win32-layered cpu` 或 `xmake run ui_tests --native-win32-layered gpu` 检查启动模式与真实提交。Windows 原生用例需要在带硬件显示输出的桌面运行。

### Linux 原生回归

Ubuntu 24.04 ARM64 的 Release 验证使用 GCC 13.3 和 xmake 3.0.7。干净的 Ubuntu 环境还需要 `nlohmann-json3-dev`，供 Common 的 JSON 实现使用。将 `SKIA_SDK` 指向解压后的 Linux Release ARM64 包，将 `ABSEIL_SDK` 指向使用 C++20 构建并安装的 Abseil 20260817.0。以下静态库顺序适用于该 Skia 发布包。 [Skia m145-f2bc5d570a](https://github.com/HumbleUI/SkiaBuild/releases/tag/m145-f2bc5d570a)

```sh
python3 benchmark/run-clean.py -m release --ui_only=y --abseil_root="$ABSEIL_SDK" \
    --skia_root="$SKIA_SDK" \
    --skia_libdir="$SKIA_SDK/out/Release-arm64" \
    --skia_libs=skia,skcms,bentleyottmann,dng_sdk,expat,freetype2,harfbuzz,icu,jpeg,jpeg12,jpeg16,jsonreader,piex,png,webp,webp_sse41,wuffs,zlib,GL,EGL \
    -- sh -c '
        xmake build ui_tests && xmake build ui_chat_demo && xmake run ui_tests || exit
        output="$NXR_TEST_RUN_DIR/build/linux/arm64/release"
        sh benchmark/ui/tests/linux-native-suite.sh "$output/ui_tests" "$output/ui_chat_demo"
    '
```

批量入口需要 Xvfb、Openbox、Weston、xdotool、X11 键盘和诊断工具，以及 Wayland 服务端和协议开发包。它在相互隔离的会话中执行窗口、缩放突发、键盘和输入法回归，再分别报告两种 Linux 后端的 5 万条列表滚动、更新和输入延迟。某项失败后仍会继续运行其他项，最后返回失败状态。Xvfb 未报告输出刷新率时，结果用于定位回归和比较提交时间。严格性能门槛需在报告刷新率的输出上单独运行。

批量入口接受 `--verify-performance --x11-display=:90`。X11 性能基准会在指定的、尚未启动窗口管理器的专用显示上运行，其他 X11 回归继续使用隔离的 Xvfb，Wayland 性能基准继续使用嵌套 Weston。执行严格验收时，如果没有指定 X11 显示，批量入口仍会运行 Xvfb 诊断和 Weston 验收，并报告 X11 严格验收未完成。

键盘基准用 EWMH 子窗口的自引用确认窗口管理器仍在运行。Openbox 退出后，即使根窗口保留了上轮属性，也能复用同一个专用显示。Ubuntu ARM64 原生复测覆盖了正在运行的 Openbox 和退出后保留属性的两种状态。 [EWMH 窗口管理器检查](https://specifications.freedesktop.org/wm/latest/ar01s03.html)

`ui_x11_clock_probe` 在一个小窗口中连续请求相邻的 Present 刷新计数，报告 240 个样本的服务端时间戳间隔、客户端接收间隔和跳过的刷新计数。它不加载 Skia 或 UI 组件。先在同一个专用显示上运行探针，再执行聊天基准，可以区分原生通知节拍波动与应用当帧的工作耗时。 [PresentNotifyMSC 协议](https://sources.debian.org/src/xorgproto/2025.1-1/presentproto.txt)

```sh
xmake build ui_x11_clock_probe
DISPLAY=:90 timeout 15s xmake run ui_x11_clock_probe
sh benchmark/ui/tests/linux-native-suite.sh /path/to/ui_tests /path/to/ui_chat_demo \
    --verify-performance --x11-display=:90
```

Alpine 3.22 ARM64 虚拟机中，Xvfb 三轮裸 Present 接收间隔 p95 为 22.29–22.72 ms。Xorg dummy 在 1920×1200、59.88 Hz 下五轮为 21.17–22.41 ms，其中一轮最长 30.81 ms，并跨过两个刷新计数。各轮服务端和客户端间隔 p95 的差均不超过 0.04 ms。这些数字来自独立时钟探针，覆盖虚拟输出。

在四核 Ubuntu 24.04.5 ARM64 虚拟机中，当前构建的完整原生批量回归连续两轮通过。Xorg dummy 59.88 Hz 和 Weston 13.0 60 Hz 上，两张各 5 万条数据的列表同时滚动、更新并处理键盘输入。X11 每秒提交 60.04–60.05 帧，提交间隔 p95 为 19.73–20.25 ms，键盘分发到提交 p95 为 16.82–16.83 ms。Wayland 每秒提交 59.61–59.97 帧，两项 p95 分别为 19.17–19.58 ms 和 14.62–16.16 ms。X11 连续缩放到提交的 p95 为 4.99–5.41 ms。独立 Wayland CPU 配置测试的 p95 为 1.34–1.44 ms。

两种后端也通过两张各 20 万条数据的滚动更新验收。每轮验证 187 批共 119,680 条追加与淘汰。X11 的并发提交率为每秒 60.01 帧，Wayland 两轮为 59.73–59.75 帧。X11 键盘分发到提交的 p95 为 18.12 ms，Wayland 为 14.77–16.98 ms。X11 和 Wayland 进程峰值常驻内存分别为 311.21 MiB 和 310.16–311.69 MiB。测试使用 Mesa 25.2.8 软件驱动，两种后端记录的滚动 GPU 回读均为零。

节拍期限修复后的 Ubuntu 24.04 ARM64 原生批量回归通过。X11 和 Wayland 都验证了只请求时钟的回调能在同一拍提交到期的重绘。双列表各 5 万条数据，在滚动、批量更新和输入并发时，X11 和 Weston 分别每秒提交 60.00 和 59.81 帧，输入分发到提交的 p95 分别为 16.07 和 15.73 ms。Wayland 60 Hz 严格复测为每秒 59.54 帧，输入到提交 p95 为 16.64 ms。X11 连续缩放到提交的 p95 为 5.44 ms，独立 Wayland 协议测试中 80 次 CPU 缩放的 p95 为 1.15 ms。上述 EGL 测试使用 Mesa 软件驱动。

X11 在独立的 Xorg dummy 输出上通过 60.01 Hz 严格验收。三项并发时每秒提交 59.99 帧，提交间隔 p95 为 18.89 ms，按键分发到提交 p95 为 16.85 ms，80 次缩放的 p95 为 5.04 ms。两张列表最多分别实例化 23 和 19 行，窗口还原后峰值常驻内存为 205.67 MiB。验收使用 Mesa 软件驱动。可先用 `xrandr --current` 核对独立显示的刷新率。在测试专用的、尚未启动窗口管理器的 Xorg 会话中，使用 `DISPLAY` 指向该显示，然后让键盘基准启动 Openbox 并运行严格验收。

```sh
python3 benchmark/ui/tests/chat-native-keys.py --private-display /path/to/ui_chat_demo x11 --verify-performance
```

X11 触控板松手修复后，Ubuntu 24.04.5 ARM64 虚拟机通过完整 Linux 原生套件和两种后端的 `--rolling --verify-performance` 检查。5 万行触控板用例验证了双指停顿、反向滚动和松手惯性，快速松手后移动约 600 个逻辑像素，经过 25 次原生帧提交。聊天基准中两张列表各 5 万条，滚动期间追加并淘汰 35,904 条记录并处理真实键盘事件。X11 和 Wayland 分别达到每秒 59.98 和 59.44 次提交，提交间隔 p95 为 18.98 和 19.33 ms，按键分发到提交 p95 为 16.20 和 16.40 ms，进程峰值常驻内存为 204.45 和 207.03 MiB。X11 连续 80 次缩放的请求到提交 p95 为 6.18 ms，独立 Wayland CPU 用例的配置接收到提交 p95 为 1.26 ms。聊天基准使用 Mesa 软件驱动执行 Skia GPU 路径，滚动 GPU 回读为零。

当前动画接口和列表更新实现在 Ubuntu 24.04.5 ARM64 Release 上通过完整的 X11 与 Wayland 原生功能回归。两个后端都验证了原生显示节拍上的交错动画、50,000 行列表批量移除和追加后的滚动锚点、输入法和 EGL 故障恢复。独立 Wayland CPU 测试中，80 次缩放的配置到提交 p95 为 1.16 ms，最多实例化 23 行。

在同一台四核虚拟机上，Weston 13.0 的 60.00 Hz 输出通过严格门槛。两张列表各 50,000 条，滚动、批量更新和打字并发时每秒提交 59.14 帧，输入到提交 p95 为 16.22 ms，进程峰值常驻内存为 193.48 MiB。Xorg dummy 的 59.88 Hz 输出三轮默认配置有两轮通过。通过的两轮每秒提交 60.05–60.07 帧，80 次缩放到提交的 p95 为 4.69–4.77 ms，峰值常驻内存为 191.07–194.60 MiB。未通过的一轮纯滚动和批量更新的提交间隔 p95 分别为 30.80 和 31.56 ms，该轮批量更新的应用工作 p95 为 5.70 ms。独立 XCB 客户端连续请求 240 个相邻 Present 计数，收到通知的间隔最高为 33.25 ms。上述 EGL 测量使用 Mesa 25.2.8 软件驱动，记录到的滚动 GPU 回读为零。物理 Linux 显示设备上的稳定性仍待验证。

X11 校验 Present 通知的时间戳和刷新计数。收到零时间戳或未推进的节拍时，窗口取消待处理的 VSync 回调，并继续处理普通重绘。窗口重新映射、切换输出或接到 RandR 配置通知后会重新探测。`ui_tests --native-x11-unavailable-vsync` 可在会返回无效 Present 节拍的 Xorg 输出上验证回调取消和连续重绘。 [Present 协议](https://sources.debian.org/src/xorgproto/2025.1-1/presentproto.txt)

Ubuntu ARM64 虚拟机的 VirtIO 输出报告 59.95 Hz。独立探针收到的 32 次 Present 回复均为零时间戳和零刷新计数，等待时间为 0.02–0.08 ms。启用双向提交率验收后，旧后端在并发负载中每秒提交 284.53 次，基准返回失败。更新后的后端通过 `--native-x11-unavailable-vsync`，同时让滚动基准明确报告原生时钟失效。

X11 对异步 Present 请求的协议错误使用非阻塞轮询。请求被拒绝后，窗口解除节拍等待并继续处理待重绘内容。窗口重新映射或 RandR 通知输出变化后，可以重新订阅原生节拍。`xvfb-run -a /path/to/ui_tests --native-x11-present-rejection` 在私有 X 服务器上强制一次请求被拒绝，检查待重绘帧仍能提交，并在窗口重新映射后验证原生节拍恢复。 [XCB 非阻塞请求处理](https://xcb.freedesktop.org/ProtocolExtensionApi/)

Ubuntu 24.04.5 ARM64 的 Release 构建通过 X11 拒绝与重新映射回归、完整 Linux 原生套件和瓦片基准。在虚拟机的 Xvfb 与 Weston 会话中，两张列表各 5 万条，滚动、更新与原生键盘输入并发时分别每秒提交 59.99 和 58.41 帧。按键分发到提交的 p95 分别为 17.78 和 17.84 ms，提交间隔 p95 分别为 20.87 和 20.20 ms，滚动 GPU 回读为零。Xvfb 未报告刷新率，该次运行使用默认诊断模式。GCC 下的五万元素瓦片基准仍记录到对齐视口首帧 256 次自绘、滚回已更新离屏瓦片 13 次自绘。

完整 Linux 原生功能回归通过。复测 `--rolling --verify-performance` 时，Weston 60.00 Hz 和 Xorg dummy 59.88 Hz 都在两张各 5 万条的列表中验证了 187 批追加与淘汰，共 35,904 条更新。Weston 通过严格验收，并发阶段每秒提交 59.26 次，提交间隔 p95 为 22.13 ms，输入分发到提交 p95 为 16.68 ms。Xorg dummy 同阶段每秒提交 59.95 次，间隔 p95 为 25.74 ms。纯滚动与边滚动边更新的间隔 p95 分别为 30.73 和 30.13 ms，超出严格门槛。其滚动阶段的 Present 时间戳间隔 p95 为 28.11 ms。

原生批量测试还会在两种后端分别注入首次 EGL 交换失败、窗口显示后的交换失败，以及窗口显示后的上下文绑定失败。每种情况都验证原窗口仍能提交 CPU 重绘，并在随后的原生显示回调上提交另一帧。运行 `xmake run ui_tests --native-egl-recovery wayland swap-mapped` 可单独验证 Weston 上的交换失败，也可将 `wayland` 换为 `x11`。故障注入只编入测试程序。

Ubuntu ARM64 虚拟机上的六种故障场景均已通过。X11 对照版本在绑定失败后先提交一帧 CPU 画面，随后误用失效的 GPU 路径，未通过回归。修复版本通过同一用例及整套 Linux 原生回归。Mesa 软件驱动下，两张各 5 万条数据的列表在滚动、批量更新和输入并发时，X11 和 Weston 分别每秒提交 60.05 帧和 59.90 帧，记录到的 GPU 像素回读为零。Weston 严格性能复测以每秒提交 59.78 帧通过，负载下键盘分发到提交的 p95 为 15.20 ms。

X11 用 1600×1000 的 Xvfb 21.1.12 输出和 Openbox 3.6.1。Wayland 用 Weston 13.0.0 的桌面 shell 和 Pixman 渲染器，分别运行在 X11 嵌套输出与 headless 输出上。用 `DISPLAY` 或 `WAYLAND_DISPLAY` 指定对应会话，Wayland 会话还需配置 `XDG_RUNTIME_DIR`。Weston 嵌套测试以 1900×1200 的 Xvfb 为宿主，启动参数为 `--backend=x11 --renderer=pixman --shell=desktop --width=1600 --height=1000 --idle-time=0`。改用 `--backend=headless` 可复跑 headless 路径。

```sh
xmake run ui_tests --native-x11
xmake run ui_tests --native-x11-window
xmake run ui_chat_demo --benchmark-native x11
xmake run ui_tests --native-wayland
xmake run ui_chat_demo --benchmark-native wayland
```

`--native-x11-window` 覆盖窗口状态、在 Present 回调中启动嵌套事件循环并关闭窗口，以及缩放和切换 VSync 后由 X Server 实际返回的像素。

`xvfb-run -a /path/to/ui_tests --native-x11-scroll` 检查主键点击、传统滚轮和兼容的 Core 事件。高分辨率滚轮可在隔离 Linux 虚拟机中运行 `python3 benchmark/ui/tests/x11-scroll-uinput.py /path/to/ui_tests`，加上 `--touchpad` 切换到双指滚动。Linux 原生测试套件的 `--x11-high-resolution-wheel` 会运行这两项。虚拟机需要 `uinput` 和 `evdev` 内核支持，并允许访问 `/dev/uinput` 和创建的 `/dev/input/event*`。测试使用 Python evdev、Xorg dummy 和 libinput 驱动，检查兼容事件去重、手指停顿、反向滑动和松手后的原生 Present 减速。触控板回归用 5 万行列表核对位移和已实例化的行数。

Ubuntu 24.04 ARM64 的 Xorg 回归中，6 次半格输入产生 6 次高精度事件，累计位移为水平 −24、垂直 +72 逻辑像素。5 万行列表的偏移从 300 到 372。开启平滑滚动后再输入半格，测试观察到原生 Present 节拍上的中间位移，列表最终停在 396。Xvfb 同轮通过了传统滚轮、键盘组合输入、12 次缩放合为一帧，以及 5 万行列表的原生帧合并回归。

同一轮 Wayland CPU 协议回归中，5 万行列表在 80 次连续缩放期间最多实现 23 行。配置到帧提交的 p95 为 2.91 ms，峰值进程常驻内存为 49.15 MiB。触控板松手后继续产生了 4 次显示节拍驱动的提交，滚动期间最多实现 31 行。

Wayland 的帧统计记录合成器在 `wl_callback.done` 中发送的毫秒时间戳。框架处理 32 位回绕，跳过时钟中断的一个样本，并在基准里报告相邻原生通知的间隔。该时间用于比较合成器回调节拍，事件循环和帧调度继续使用本地单调时钟。 [Wayland 帧回调协议](https://raw.githubusercontent.com/wayland-mirror/wayland/main/protocol/wayland.xml)

Ubuntu 24.04.5 ARM64 虚拟机通过 X11 和 Wayland 原生回归。Wayland 输入法单测连续三轮均核对了 5 次会话激活和 22 次上下文提交。80 次 Wayland 连续缩放从配置到提交的 p95 为 1.61 ms，模拟 GPU 初始化受限并回退到 CPU 时为 1.88 ms。Mesa 软件驱动下，两张各 5 万条数据的列表在滚动、批量更新和打字并发时，X11 和 Weston 分别每秒提交 59.88 帧和 59.84 帧。Weston 原生回调间隔的 p95 为 17 ms，帧统计来自嵌套合成器。

在独立的 Xvfb 会话中可以验证已排队的缩放事件。测试从另一条 X11 连接连续发出 12 次尺寸变化及曝光事件，然后检查应用提交的帧数和最终布局尺寸。修复前提交了 24 帧。修复后，X11 在同一有界事件批次内合并曝光并使用最后的尺寸和所属输出绘制。三轮都只提交了最终尺寸的一帧。

```sh
xvfb-run -a -s '-noreset -screen 0 1900x1200x24 -nolisten tcp' \
    xmake run ui_tests --native-x11-resize-burst
```

键盘回归可在项目根目录运行 `benchmark/ui/tests/linux-native-input.sh`。它在独立 Xvfb 会话中测试 X11，在嵌套 Weston 会话中测试 Wayland。两条路径都通过原生键盘事件检查输入、Tab 焦点遍历、Ctrl+Z、完整 Compose 序列和切换文本框时的组合取消。X11 还验证窗口失去原生键盘焦点时会清除未完成的组合。Wayland 使用自定义 Compose 规则提交 132 字节的 UTF-8 文本，核对 emoji 和汉字完整保留，并验证一次 Ctrl+Z 撤销整次提交。需要 Xvfb、xauth、setxkbmap、Weston 和 xdotool。

Wayland 合成器输入法可在独立协议服务中复跑。需要 `wayland-scanner`、Wayland 服务端和 xkbcommon 的开发文件，以及 `wayland-protocols` 的协议 XML。

```sh
protocols=$(pkg-config --variable=pkgdatadir wayland-protocols)
sh benchmark/ui/tests/wayland-ime.sh /path/to/ui_tests \
  "$protocols/stable/xdg-shell/xdg-shell.xml" \
  "$protocols/unstable/text-input/text-input-unstable-v3.xml"
```

服务端检查候选选区的 UTF-8 字节索引、带周边删除的批量提交、原生 Ctrl+Z、回执晚到时的方向键更新，以及切换编辑器后的旧候选隔离。服务端也检查密码框不发送周边文本，长文本最多发送 4000 个字节并保留完整的 Unicode 字符。

Wayland 的长按输入使用合成器下发的重复延迟和速率，并遵守 XKB 键表对各按键的设定。松键、窗口失焦和编辑器切换会结束当前重复。独立协议测试每次只发送一次物理按下，校验连续输入、连续退格，以及松键、切换输入框和原生窗口失焦后的停止。 [Wayland 键盘协议](https://python-wayland.org/wayland/wl_keyboard/)

修复延迟回执时的变更来源后，Linux ARM64 上连续三次通过协议回归，每次校验四次编辑会话激活。相同环境的 5 万条变高列表 CPU 缩放回归完成 80 次尺寸变更，配置到提交的 p95 为 2.20 ms，峰值常驻内存为 49.32 MiB。

引入长按重复后，Ubuntu 24.04 ARM64 的 Release 构建通过 `ui_tests`，并连续三次通过 `wayland-ime.sh`。每次在真实 `TextField` 上核对了五次编辑会话激活和 22 次上下文提交。同轮 CPU 缩放回归使用 5 万条逻辑数据，80 次缩放从收到配置到提交的 p95 为 1.88 ms，最多实例化 23 行，峰值常驻内存为 49.34 MiB。测量使用独立测试合成器。

`sh benchmark/ui/tests/wayland-configure.sh /path/to/ui_tests /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml gpu` 启动独立的 Wayland 协议测试服务。该服务使用 v3 表面，验证 GPU 请求会回退到 CPU 绘制。末尾可用 `cpu` 验证显式的 CPU 路径。客户端挂载 5 万条动态行高列表。测试占满三个共享缓冲区，在切换到 2× 后释放一个缓冲并检查恢复的画面，然后进行 80 次连续缩放，中途切回 1×。服务端验证每批最新尺寸、缓冲区标记像素、在释放前一直保持的像素内容和共享内存池分配次数。客户端检查最后一个 `wl_surface.frame` 回调，并报告各阶段耗时和峰值常驻内存。

缩放结束后，同一测试用 5 万条固定行高数据核对精确的滚动位移。合成器发送触控板滚动和纵向 `axis_stop`。测试验证跟手滚动、指针移出列表后松手仍能触发惯性、点击和新手势均可中断滑行，以及滑到最后一行时准确停住。合成器按 16 ms 间隔交付帧回调。Ubuntu 24.04 ARM64 上的 CPU 和 GPU 请求回退路径均通过，滚动期间最多实例化 31 行。两条路径各完成 80 次缩放，配置到提交的 p95 分别为 1.21 和 1.26 ms。

在 ARM64 Linux 虚拟机单独运行上述测试，以新实现、对照、对照、新实现的顺序交替运行。对照逐尺寸分配新池，GPU 读回先进入中转光栅，并使用原始 Ganesh 预算。CPU 和 GPU 均提交了 84 个预期缓冲，池分配从 84 次减至 4 次，列表最多实例化 23 行。80 次缩放从收到配置到提交的 p95 在 CPU 下从 2.90–2.94 ms 降到 1.13–1.39 ms，在 GPU 下从 5.77–5.82 ms 降到 3.90–3.91 ms。GPU 路径的峰值常驻内存从 415.26–415.42 MiB 降到 171.47–180.93 MiB。宿主同时运行其他测试时，新实现有一轮 GPU 缩放 p95 为 9.70 ms。

在同一虚拟机里的真实 Weston 会话中，另外运行两轮更新后的 GPU 聊天基准，纯滚动提交率为 59.56–59.79 帧每秒，边滚动边更新 512 行为 58.96–59.66 帧每秒。两张列表各有 5 万条数据，合计最多实例化 33 行。

窗口初始尺寸为 980×670，像素比例为 1×。两种后端的 180 个滚动采样帧均由原生回调驱动，最多实例化 18 个会话行与 15 个消息行。以下为虚拟机里的应用提交数据。

- X11 的滚动提交间隔 p95 为 20.7–22.6 ms，进程峰值常驻内存约为 81–83 MiB。
- Wayland 在 Weston X11 嵌套输出上的滚动提交间隔 p95 为 22.5–22.9 ms，进程峰值常驻内存约为 88 MiB。最大化后恢复到初始尺寸，并用恢复后的布局提交像素。
- Weston headless 宣告 60 Hz，测得的滚动提交间隔中位数约为 32–33 ms。协议跟踪中，同样提交 225 个像素缓冲时，合并帧回调请求后将窗口的 `wl_surface.commit` 次数从 450 次降到 226 次。该结果包含第一次映射前的提交。

本次 OpenGL GPU 回归通过分数缩放和半像素裁剪的像素比对。5 万条列表在 X11 的纯滚动与批量更新分别测得每秒提交 60.02 帧和 60.02 帧，Wayland 嵌套会话分别为 60.03 帧和 59.38 帧。两种后端都最多实例化 33 行。窗口缩放之后，X11 和 Wayland 的进程峰值常驻内存分别为 216.20 MiB 和 218.91 MiB。

接入弹出层后的同一虚拟机复测中，Wayland 的 5 万条列表纯滚动与批量更新分别为每秒提交 58.84 帧和 59.51 帧。X11 在同一 Xvfb 会话交替测试完整弹出层与临时还原的主树路径时，两组批量更新提交率分别为 33.80–54.59 和 50.48–53.48 帧每秒，应用实际工作的 p95 分别为 7.32–9.58 ms 和 7.64–7.65 ms。Xvfb 没有报告输出刷新率，这组提交间隔存在明显波动，仍需在物理 X11 输出上复核。

EGL 窗口表面接入后，在同一 ARM64 Xvfb 会话以直呈、离屏、离屏、直呈的顺序运行 4 次 5 万条列表基准。两种构建只在 X11 初始化时是否允许 EGL 窗口表面这一点有差异。离屏路径的 GPU 读回 p95 为 5.41–6.00 ms，直呈路径跳过 Skia 像素读回。滚动后端提交的 p95 从 6.78–7.34 ms 降到 4.51–4.98 ms。滚动并批量更新 512 行的实际工作 p95 从 8.38–9.32 ms 降到 5.37–7.42 ms，提交率从 29.96–39.56 增至 42.91–54.60 帧每秒。直呈的纯滚动提交率为 52.37–59.22 帧每秒，缩放后的峰值常驻内存为 203.81–211.58 MiB，两张列表合计最多实例化 33 行。测试使用 Mesa 软件驱动，记录到的是应用提交时间。物理 X11 输出以及稳定 60 FPS 仍待验证。

进一步调整节拍和缩放后，在同一 ARM64 Xvfb 会话按新实现、对照、对照、新实现的顺序运行。对照恢复了每次由服务器选择未来刷新计数、保留布局中触发的追加重绘，以及缩放节拍强制绘制这三项行为。新实现的纯滚动提交率为 59.01–60.10 帧每秒，边滚动边更新 512 行为 59.90 帧每秒，对照分别为 49.12–55.58 和 44.99–54.62。原生计数跨过多个刷新周期的间隔从每 180 个中的 16–48 个降到 0–1 个，收到回调到开始绘制的 p95 小于 0.01 ms。80 次缩放均提交了目标尺寸，等待期间提交的其他尺寸帧从 80 张降到 1–3 张，尺寸请求到提交的 p95 从 10.17–10.20 ms 降到 8.03–8.48 ms。两张列表仍合计最多实例化 33 行，缩放后的峰值常驻内存约 205 MiB。虚拟机的计数跨期次数下降后，事件到达间隔仍有波动。

批量入口在 4 核 Ubuntu 24.04 ARM64 虚拟机上通过全部原生检查。Wayland 缓冲使用 `memfd_create`，启动环境未挂载 `/dev/shm`。80 次缩放从收到配置到提交的 p95 为 CPU 1.39 ms、OpenGL 4.05 ms，5 万条变高列表最多实例化 23 行。 [Linux `memfd_create`](https://man7.org/linux/man-pages/man2/memfd_create.2.html)

双列表基准中，每张列表各有 5 万条数据。X11 和 Wayland 纯滚动分别提交 60.02 和 59.79 帧每秒，同时更新 512 行时分别为 59.97 和 59.91。滚动并更新时，真实键盘事件到提交的 p95 分别为 18.22 和 16.85 ms，进程峰值常驻内存分别为 194.28 和 213.68 MiB。该轮 OpenGL 由 Mesa 软件驱动，X11 虚拟输出未报告刷新率。

在 Weston 报告 60 Hz 的模式下，用 `python3 benchmark/ui/tests/chat-native-keys.py /path/to/ui_chat_demo wayland --verify-performance` 单独复测。纯滚动、滚动并更新、滚动并同时输入和更新的提交率分别为 59.99、59.66 和 59.77，均通过帧间隔与输入延迟门槛。模拟 `memfd_create` 返回 `ENOSYS` 后，挂载 `/dev/shm` 的 POSIX 路径也通过 Wayland CPU 缩放和缓冲回收回归。

切换到 Wayland EGL 直呈后，同一虚拟机的 X11 和 Wayland 均通过批量原生回归，聊天基准记录的 GPU 帧回读次数为零。Weston 60 Hz 的最后两轮严格复测中，滚动、批量更新与输入并发时分别提交 59.84 和 59.47 帧每秒，键盘分发到提交的 p95 为 16.98 和 17.11 ms。另在 Weston 2× 输出上确认了 EGL 提交的缓冲缩放和 GPU 瓦片像素。上述回归使用 Mesa 软件驱动。

## 事件、渲染与输入

文件拖入默认关闭。需要接收文件的组件可设置 `accept-file-drop="true"` 或调用 `SetAcceptsFileDrop(true)`，通过 `on-file-drop` 或 `AddEventListener("file-drop", …)` 订阅。命中最前面的组件后，沿父链寻找最近的可接收目标，事件经过捕获、目标和冒泡阶段。`std::get<FileDropEvent>(event.GetValue())` 提供本地文件和目录路径 `paths_`，以及窗口逻辑坐标 `position_`。应用根据文件类型和当前状态决定如何处理这些路径。

```xml
<Flex accept-file-drop="true" on-file-drop="importFiles"
      border-width="hairline" border-color="#C8D1D7">
  <Label text="拖入文件" />
</Flex>
```

所有 `Element` 都可以用 `AddEventListener` 监听捕获、目标和冒泡阶段。按钮、文本框和滑块等组件还提供类型化回调。XML 用 `on-click` 或 `on-submit` 监听目标，用 `on-capture-click` 和 `on-bubble-click` 在容器上集中处理后代事件。这些属性把应用动作名和 `ViewEvent` 一起传给 `LayoutOptions::on_event_`。事件沿开始时保留的路径传播。可用 `xmake run ui_tests --benchmark-picking` 复跑 5 万元素的命中查询和指针派发。指针事件的 `GetValue()` 提供当前监听者的局部点，`GetWindowPointerPosition()` 在捕获、目标和冒泡阶段都返回原始的窗口客户区逻辑坐标。可以从 UI 线程增删子树或替换根。绘制期间增删子树会请求下一帧，测量回调应只计算尺寸。

进度条和滑块通过 `value-changed` 发送归一化数值，活动指示器通过 `running-changed` 发送布尔状态。标签页的 `selection-changed` 值是从零开始的索引字符串，空标签页为 `-1`。`ScrollView` 在绘制帧内合并 `scroll-changed`，发送最终的归一化位置。进度条的 `track-height` 用逻辑像素指定厚度。活动指示器会遵循窗口的减少动态效果设置。

`ListView::SetItems` 接收行工厂和数据绑定回调。列表适合固定行高的超大数据集，滚动位置用双精度表示。可见行范围不变时，滚动只更新绘制和命中坐标。离开可见范围的行由复用池回收，仍有焦点或在处理指针输入的行会直接退役。固定行高的数据源可以用 `SetUniformItemCount(count, dropped)` 报告追加和头部淘汰。仍在视口内的条目保留原组件、编辑焦点和相对位置，绑定回调会收到新索引。行回调里可以请求替换数据源，新数据源会在当前回调返回后生效。`ScrollView` 和 `ListView` 提供比例滚动条，支持拖动、轨道点击和主题颜色。

`ScrollView`、`ListView`、多行编辑器和控制台默认支持惯性滚动。普通滚轮和无手势阶段的高分辨率滚轮随原生 VSync 减速。触控板在手指移动时直接跟随输入。AppKit 使用系统提供的惯性阶段，Wayland 和 X11 的 libinput 触控板在收到原生松手信号后按最近速度减速。手指停在触控板上或松手前已经停稳时，内容保持静止。触及边界或被下一次操作接管时，惯性停止。可在 XML 设置 `smooth-scrolling="false"`，也可调用 `SetSmoothScrolling(false)`。拖动滚动条和调用 `ScrollTo()` 会直接设置位置。 [Wayland 指针滚动协议](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_pointer) · [libinput 滚动](https://wayland.freedesktop.org/libinput/doc/latest/scrolling.html)

AppKit 的惯性位移由接收触控板手势的组件处理。列表和滚动容器在一帧内合并通过事件路由的系统惯性位移，只更新一次位置和可见行，结束事件携带的最后一段位移也会合入该帧。指针移到相邻组件时，惯性留在原组件内。组件被移除、隐藏或禁用后，后续惯性输入结束。需要由应用计算的触控板惯性按实际经过时间指数减速，松手前短暂停顿会降低滑行距离。可运行 `xmake run ui_tests --native-appkit-scroll-routing` 验证原生事件转换、逐帧合并和跨组件路由。 [AppKit 滚动惯性阶段](https://developer.apple.com/documentation/appkit/nsevent/momentumphase)

X11 通过 XInput 2.1 的滚动轴保留两个方向的分数位移，并过滤已由滚动轴表示的兼容按钮事件。传统滚轮沿用每格 48 逻辑像素和原生显示节拍减速。XInput2 的滚动轴不提供触控板松手阶段。 [XInput2 协议](https://xorg.freedesktop.org/archive/current/doc/inputproto/XI2proto.txt)

Win32 分别读取纵向滚动行数和横向字符数，并在 `WM_SETTINGCHANGE` 后刷新缓存。设为零时该轴不滚动。整页和每格上限由接收控件使用自己的视口计算，自定义控件可调用 `PointerEvent::ResolveScrollDistance()`。同向的分数滚轮位移会累加到尚在减速的整格位移中。 [Win32 滚轮设置](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-mouse-input)

新的 Wayland 触控板手势会停止上一段滑行，包括从另一个列表开始滚动。禁用、隐藏或卸载组件，以及切换弹出层时，宿主清除相关控件的待用速度。控制台从提示行转发给输出列表的手势，在提示行移出视口后仍能收到松手事件。

`ListView::SetSizedItems` 接收已知的不等行高。树状数组以 `O(log n)` 定位行和更新单个行高。视口上方的行高变化会保留当前阅读位置。`SetItemHeights(first, heights)` 以 `O(k + log n)` 时间更新连续的 `k` 行，整批验证通过后只协调一次视口。`AppendSizedItem` 追加行高，`RefreshItem` 和 `RefreshItems(first, count)` 只重新绑定已实例化的受影响行。

`ListView::SetMeasuredItems(count, estimate, create, bind)` 让 Yoga 根据已实现行的内容测量高度。未实现行使用初始估计，随后用已测行的平均高度修正滚动范围。树状数组分别保存已测高度和已测行数，改变估计值只需更新一个标量。滚动条使用同一份范围估计，列表调整已测高度时保留视口锚点和进行中的惯性位移。AndroidX `RecyclerView` 也使用已布局行的尺寸估算滚动条范围。 [AndroidX ScrollbarHelper](https://raw.githubusercontent.com/androidx/androidx/androidx-main/recyclerview/recyclerview/src/main/java/androidx/recyclerview/widget/ScrollbarHelper.java)

持续更新的数据源可用 `UpdateSizedItems(heights, dropped)` 或 `UpdateMeasuredItems(appended, dropped)` 一次追加尾部数据并淘汰头部记录。先修改应用数据源，再通知列表。仍在视口里的记录保留组件、焦点和行内位置。默认会用更新后的索引重新绑定。若保留记录的内容和呈现都保持一致，可向这两个接口或 `SetUniformItemCount()` 传入 `ListView::RetainedRowBinding::KEEP`，复用已有绑定。内容或随索引变化的样式可通过 `RefreshItems()` 更新。新进入视口的行仍会绑定，估算模型也会测量这些行。`--benchmark-list-heights` 可测量 20 万行中每批追加并淘汰 512 行的索引开销，`--native-frame-coalescing` 在原生 VSync 回调中验证批量更新和视口位置。

原生聊天基准默认每张列表 5 万条。`--200k --rolling` 将模型扩到每张 20 万条，每批追加与淘汰 640 条，覆盖索引压缩、滚动锚点和最新记录的定位。Linux 键盘驱动和 Windows 批量入口都接受 `--200k`。

AppKit Metal Release 在 60 Hz、1960×1340、2× 输出上通过 20 万条严格验收。消息列表在 187 批中验证了 119,680 条追加与淘汰，会话列表同时滚动。两张列表最多实例化 24 和 21 行。滚动、更新与打字并发时每秒提交 59.96 帧，帧间隔 p95 为 18.28 ms，按键分发到提交 p95 为 2.84 ms，连续缩放到提交 p95 为 4.05 ms。进程峰值常驻内存为 222.88 MiB，滚动阶段 GPU 像素回读为零。5 万条回归也通过同一组门槛。

同一 20 万条场景的 AppKit CPU 路径也通过严格验收。并发阶段每秒提交 60.31 帧，帧间隔 p95 为 22.72 ms，按键分发到提交 p95 为 2.35 ms，连续缩放到提交 p95 为 2.42 ms。进程峰值常驻内存为 406.83 MiB，在窗口最大化并恢复的阶段记录。

AppKit CPU 对超过 32 MiB 的帧使用独立虚拟内存映射。尺寸相近时复用大缓冲，映射池上限为 128 MiB，单块最大为 64 MiB。窗口大幅缩小时丢弃池引用，Skia 和原生图像释放最后一个引用后，映射归还给系统。20 万条对照中，最大化的画面为 5006×2756 像素。恢复后两个显示节拍时，当前常驻内存由 354.12 MiB 降至 301.70 MiB，进程内存账本读数由 283.27 MiB 降至 230.80 MiB。恢复过程的峰值约为 407 MiB。修改后的并发阶段每秒提交 60.33 帧，严格性能验收通过。

`xmake run ui_chat_demo --renderer cpu --benchmark-native-input --size=2080x1130 --rolling --verify-performance` 将基准窗口的初始客户区设为 2080×1130 逻辑像素，对应 2× 输出的 4160×2260 物理像素。尺寸参数至少为 980×670，留出连续缩小的空间，并需要屏幕仍能提供更大的最大化尺寸。

大缓冲池在原有 Core Graphics 位图提交路径上使进程峰值常驻内存从约 429 MiB 降至约 394 MiB。该路径在 4160×2260、每张列表 5 万条时每秒提交约 44–45 帧。帧耗时分解中，Skia 绘制 p95 为 3.89 ms，原生提交 p95 为 18.65 ms。

AppKit CPU 在尺寸稳定时从 8 MiB 起将 Skia 光栅输出直接绘制到 IOSurface，尺寸变化的帧从 16 MiB 起使用共享表面，并把结束 CPU 写入的图像交给 Core Animation。每个窗口最多缓存三个同尺寸缓冲，缓存合计不超过 128 MiB。复用前需要确认上一轮交付取得了系统使用计数、缓冲已从当前图层换下、系统已结束读取，而且 Skia 已释放对像素的引用。低于对应门槛或共享缓冲不可用时使用 Core Graphics 位图。成功提交共享帧后释放备用位图缓存的引用，旧图像继续持有自己的像素。 [Apple 在 Core Animation 中使用 IOSurface](https://developer.apple.com/videos/play/wwdc2023/10181/?time=1398) · [IOSurface 全局使用状态](https://developer.apple.com/documentation/iosurface/iosurfaceisinuse%28_%3A%29)

同机 4160×2260、60 Hz、每张列表 5 万条的两轮 CPU 严格验收均通过。提交耗时 p95 降至 0.91–1.26 ms，并发阶段每秒提交 60.12–60.18 帧，间隔 p95 为 17.36–17.98 ms，进程峰值常驻内存约 217 MiB。相同尺寸的 Metal 对照每秒提交 59.97 帧。1960×1340 的 20 万条 CPU 场景也通过严格验收，最大化后恢复阶段的进程峰值常驻内存由约 407 MiB 降至 302 MiB。测试统计应用提交，最终显示时刻由系统合成器决定。

同尺寸下，启用 IOSurface 复用的两轮 CPU 原生键盘严格验收均通过。滚动、批量更新和输入并发时每秒提交 59.83–59.88 帧，连续 80 次缩放均在对应显示节拍提交。空闲按键分发到提交的 p95 为 23.12–26.40 ms，临时关闭复用的两轮为 23.27–28.99 ms。启用复用的进程峰值常驻内存约 235–236 MiB。随后三轮测试分别遇到未获得键盘焦点或未收到输入后的有效提交。原生缩放回归另行验证了系统仍持有缓冲、图层仍安装缓冲和 Skia 仍引用像素时的复用限制。

1960×1340、2×、60 Hz 的同机 CPU 对照中，每张列表各 5 万条数据。改动前测一次，新策略测两次，均通过严格验收。滚动提交 p95 从 6.11 ms 降至 0.08–0.10 ms，滚动、更新和真实键盘输入并发时应用侧工作 p95 从 8.91 ms 降至 5.52–5.75 ms，提交率为 60.00–60.01 FPS。并发输入到提交的 p95 从 2.54 ms 升至 5.61–5.77 ms。连续 80 次缩放的 p95 从 2.17 ms 升至 2.42–2.54 ms，固定使用共享表面的实验为 5.12–5.15 ms。全程峰值常驻内存从约 220 MiB 升至约 251 MiB，峰值出现在最大化后恢复阶段。`--native-appkit-resize` 同时检查两种原生图像在切换后仍保留原先的像素。

固定负载交替测量两轮 `REBIND` 和两轮 `KEEP`，只切换消息列表的保留行绑定策略。每批列表更新和锚点检查的中位耗时由 0.04 ms 降到 0.01–0.02 ms，p95 由 0.07 ms 降到 0.05 ms。四轮均通过严格性能门槛。

macOS ARM64 Release 的 2,000 批滚动更新中，已知行高和估算行高索引耗时 p95 分别为 0.96 µs 和 2.00 µs，含偶发的内部压缩与扩容时最慢各为 0.77 ms。计时覆盖追加、淘汰及索引维护。

复用结构参考 Android `RecyclerView` 的数据绑定与回收池。`CreateRow` 只负责创建行结构，`BindRow` 把逻辑索引上的数据绑定到复用视图。视口附近的预备行参与准备，真正的绘制范围以 Skia 的视口裁剪为准。 [Android RecyclerView](https://developer.android.com/develop/ui/views/layout/recyclerview)

`Element::Animate()` 将当前缓动进度传给属性回调，支持线性、常用 `ease`、三次 Bézier 和 `Easing::Spring()`。弹簧在指定时长内从静止启动并平稳停止。`AnimateOpacity()` 和 `AnimateTransform()` 可分别驱动透明度与矩阵，同属性的新动画从当前值接管，两种属性可并行，用 `CancelAnimation()` 停止指定动画。动画随原生 VSync 推进，无原生帧时钟时应用最终值。

组件的 `transition` 可以直接写在 XML 或主题里，也可用 C++ 的 `SetStateTransition()` 设置。悬停、聚焦和禁用状态切换时，背景色、边框颜色、透明度和矩阵使用同一进度。旋转沿最短角度变化，位移、缩放和斜切可组合。每帧的矩阵同时用于绘制和鼠标命中，Yoga 布局尺寸保持不变。快速切换时从最后显示的值接着过渡。`normal-*` 可作为颜色回退，纯色背景也可直接从已配置的 `background` 或 `button-color` 开始过渡。透明度和矩阵可以分别回退到 `opacity`、`transform`。`transition="none"` 关闭过渡。

窗口失去键盘焦点或被模态窗口阻止交互时，焦点配色恢复为普通配色。编辑位置和逻辑焦点会保留，窗口恢复交互时重新显示焦点反馈。

`transition="spring"` 或 C++ 的 `SetStateTransition()` 启用 240 毫秒的轻微回弹预设。弹簧被悬停、聚焦或禁用状态中断时，位移、缩放和旋转从已显示的位置接续，并带着原来的速度转向新目标。`transition="320ms spring"` 可覆盖时长。 [Apple 的弹簧动画说明](https://developer.apple.com/videos/play/wwdc2023/10158/)

```xml
<Button text="应用" transition="spring"
        normal-background="#24405C" hover-background="#365F8B"
        focus-background="#416FA7" focus-transform="scale(1.04)" disabled-opacity="0.5" />
```

`spring(0.65, 2)` 的两个参数是阻尼比和时长内的固有振荡周期数。阻尼比取 `0.1` 到 `1`，周期数取 `1` 到 `8`。位移、缩放和旋转可以超调回弹，颜色和透明度保持在端点范围内。

在 C++ 中可把 `AnimationOptions` 传给 `Animate()`、`AnimateOpacity()` 或 `AnimateTransform()`。`delay_` 设置延迟，`iterations_` 设置总遍历次数，其中 `0` 表示循环，`reversed_` 控制初始方向，`alternate_` 每轮反转方向。例如 `iterations_ = 2, alternate_ = true` 会播放一次往返。`PauseAnimation()` 保留已显示值及剩余延迟，`ResumeAnimation()` 从原进度继续，`RestartAnimation(id)` 重置到起点并重新播放，`FinishAnimation()` 应用终点并触发一次完成回调。延迟播放只登记下一次有效绘制的期限，动画帧仍由原生显示时钟驱动。

`ui/view/animation/animate.h` 提供直接接收目标属性的 `Animate()`，`ui/view/animation/timeline.h` 提供 `CreateTimeline()`。直接动画和时间线都可以通过 `AnimationHandle` 控制，支持 `Play()`、`Resume()`、`Pause()`、`Seek()`、`Reset()`、`Restart()`、`Complete()` 和 `Cancel()`。句柄通过弱引用访问组件。直接动画可用 `autoplay_ = false` 预先配置，之后用 `Play()` 启动。 [Anime.js 动画接口](https://animejs.com/documentation/animation/)

`Seek(120ms)` 立即应用该时刻的属性，保留暂停状态，可用于进度预览。直接动画的位置从初始延迟结束后起算，时间线的位置与 `Add()` 一致。定位到末尾时完成回调由后续播放或 `Complete()` 触发。`Restart()` 用同一组已解析端点恢复初始姿态，并从原始延迟重新播放。完成或取消会释放句柄对应的轨道，再次播放时可重新调用 `Animate()` 或 `Timeline::Play()`。 [Anime.js Seek](https://animejs.com/documentation/animation/animation-methods/seek/) · [Anime.js Restart](https://animejs.com/documentation/animation/animation-methods/restart/)

布局动画直接写入未取整的逻辑尺寸，使用 Yoga 排版并在设备像素网格上统一对齐边缘。可把 `width_`、`height_`、`from_width_`、`from_height_` 与透明度、变换一起提交，关键帧支持 `width_` 与 `height_`。中途反向从上一帧的逻辑值继续。百分比与自动尺寸读取最近一次布局结果，首次布局前请显式给出起始尺寸。播放后保留最终的固定点值，需要响应式尺寸时重新设置相应属性。`Reset()` 暂停并返回起点，`Resume()` 继续。接口参考 [Anime.js 动画方法](https://animejs.com/documentation/animation/animation-methods/)，执行使用框架的原生帧时钟。

```cpp
auto expand = Animate(*panel, {.width_ = 280, .height_ = 180}, {.duration_ = 220ms});
```

滑块或手势可以直接调用 `SeekProgress(fraction)` 预览有限动画或时间线，`0.5` 对应全部播放时长的中点，包含重复和交错播放。`IsPaused()` 可查询轨道是否已暂停或正在等待显式播放。先调用 `Pause()` 可把控制交给手势，释放时用 `Play()` 从预览位置继续。`GetDuration()` 返回不含初始延迟的总时长，无限循环可以用 `Seek()` 按时间定位。

```cpp
using namespace std::chrono_literals;

auto reveal = Animate(*panel,
    {.opacity_ = 1.f, .transform_ = SkMatrix::I(),
     .from_opacity_ = 0.f, .from_transform_ = SkMatrix::Translate(0, 12)},
    {.duration_ = 280ms, .easing_ = Easing::EaseOut(), .autoplay_ = false});
reveal.Play();

auto entrance = CreateTimeline(*root);
Element* cards[] = {firstCard.get(), secondCard.get(), thirdCard.get()};
auto playback = entrance
    .Label("entrance")
    .Add(*panel, {.opacity_ = 1.f, .from_opacity_ = 0.f}, {.duration_ = 240ms}, "entrance")
    .Add(*note, {.from_transform_ = SkMatrix::Translate(0, 12)}, {.duration_ = 200ms}, "<<+=90")
    .Add(cards, {.opacity_ = 1.f}, {.duration_ = 180ms}, Stagger{35ms}, "<-=60")
    .Play();
```

`opacity_` 和 `transform_` 设置终点，`from_opacity_` 和 `from_transform_` 设置起点。每个属性省略的一端使用组件的当前值。在时间线内，当前值按该片段实际开始时刻从前面的片段计算。同一时间线再次播放会重新编排起止值，直接动画中共享属性的新组会接管旧组。 [Anime.js 起点和终点](https://animejs.com/documentation/animation/tween-parameters/from/)

需要让浮层、卡片跟随不断改变的目标时，可以重复调用 `Animate(element, {.transform_ = target}, {.duration_ = 240ms, .easing_ = Easing::InteractiveSpring()})`。立即播放的单次正向弹簧会从当前矩阵接管正在运行的直接动画，保留变换速度。`AnimateTransform()` 使用同一规则。显式起点、延时、暂停和循环仍按各自配置播放。

`keyframes_` 在一次动画内指定多个姿态，同样可传给 `Timeline::Add()` 或批量 `Animate()`。位置 `offset_` 从 0 到 1，必须严格递增，例如 `0.6` 表示总时长的 60%。每个属性只读取设置了该属性的关键帧。关键帧的 `easing_` 控制到达该帧的区间，省略时使用 `AnimationOptions::easing_`。起点缺省时使用当前值。某个属性的最后一帧早于 100% 时，该值保持到播放结束，也可以通过属性终点安排最后一段。0% 和 100% 的关键帧优先于对应的起止属性。 [Anime.js 百分比关键帧](https://animejs.com/documentation/animation/keyframes/percentage-based-keyframes)

```cpp
auto bounce = Animate(*panel,
    {.transform_ = SkMatrix::I(),
     .keyframes_ = {
         {.offset_ = 0, .opacity_ = 0.f, .transform_ = SkMatrix::Translate(0, 24)},
         {.offset_ = .55, .transform_ = SkMatrix::Translate(0, -6), .easing_ = Easing::EaseOut()},
         {.offset_ = .8, .opacity_ = 1.f},
     }},
    {.duration_ = 420ms});
```

时间线上的组件位于同一个时钟宿主的子树中。`Add()` 可以按毫秒指定绝对位置，也可以引用已登记的 `Label()`。`"<<"` 表示上一段或上一批的起点，`"<"` 表示终点，均可加上 `+=N` 或 `-=N`。单独的 `"+=N"` 或 `"-=N"` 相对于整条时间线的终点。省略位置时顺序追加，超出有效范围或引用未知标签会使 `Play()` 和 `Prepare()` 返回空句柄。 [Anime.js 时间线位置](https://animejs.com/documentation/timeline/time-position/)

只需一组动画时可直接调用 `Animate(*root, cards, {.opacity_ = 1.f}, {.duration_ = 180ms}, Stagger{35ms})`。默认从首个组件开始，也可用 `Stagger::Origin::CENTER` 从中间向两侧播放，或用 `Stagger::Origin::LAST` 从末尾开始。下一段时间线从这组最后结束的组件之后追加。批量动画共享一个原生帧时钟和完成回调，使用有限的播放次数。可调用 `Timeline::Prepare()` 预先编排，返回的句柄用 `Play()` 启动。 [Anime.js Stagger](https://animejs.com/documentation/utilities/stagger/)

时间线从组件的首个片段开始更新该组件，写入最后一个片段的终值后释放。跳过多帧或手动调用 `Complete()` 时，仍会应用跨过的终点。AppKit 原生回归在时间线的两个片段之间修改已完成和待播放的组件，确认应用写入的值在这段间隔里得到保留。

`xmake run ui_tests --benchmark-animation` 通过宿主绘制入口测量 256 和 50,000 个目标交错播放与同时播放的帧开销。基准隐藏目标容器，计时包含动画采样、属性应用和空白宿主帧绘制。macOS ARM64 Release 对比中，50,000 个已编排目标里只有一个正在播放时，p95 从 1.43–1.58 ms 降到 0.21–0.33 µs。50,000 个同时播放时，p95 从 1.32–1.51 ms 变为 0.77–1.40 ms。

同一基准还覆盖每个目标有三个透明度关键帧的情形。macOS ARM64 Release 测得 50,000 个同时播放的目标耗时 p95 为 1.87 ms，普通双端点动画在同轮测得 1.44 ms。原生播放可单独通过 `xmake run ui_tests --native-animation` 验证。

`CanvasView::SetPaintCallback()` 在 UI 线程提供一个借用的 `SkCanvas*`。回调内使用逻辑像素，画布指针只在本次回调内有效。组件根据实际设备像素密度分配离屏层，GPU 窗口在同一个 Skia GPU 上下文中绘制，CPU 窗口使用光栅表面。常规帧直接合成已绘制的图像。内容变化后调用 `RequestDraw()` 重绘整层，也可以用 `RequestDraw(rect)` 更新局部。尺寸、像素密度或渲染设备变化时会重建离屏层。

单次绘制更新大量独立画布时，Ganesh 每累计 1024 个新快照执行一次 `flush()`，限制一次资源排序涉及的离屏表面数量。复用快照和 CPU 光栅绘制不计入此阈值。窗口仍在完成绘制后统一呈现。可用 `xmake run ui_tests --benchmark-dense-native 50000 gpu damage` 分开观察首次提交与后续单元素更新的耗时。

大量小图元可以在父容器设置 `tile-cache="true"`，并在子 `CanvasView` 设置 `layer-cache="false"`，C++ 对应 `SetLayerCachingEnabled(false)`。此时各画布在父级当前绘制目标上绘制，父级瓦片统一缓存结果。同一回调可能在重新录制时执行，应能根据应用状态重画。清除操作和混合模式会作用于当前元素裁剪内的场景背景。需要独立透明底图、访问独立设备表面或保存局部像素时使用默认模式。两种模式都可通过 `GetCanvasMetrics()` 取得实际像素比例。

`CanvasBoard` 支持主动绘制。应用可在 UI 线程的任意业务代码或输入回调中调用 `Draw()`，立即执行绘制函数并记录为 `SkPicture`。提交后组件直接标记内容和脏区，由下一次系统重绘呈现。使用 `Draw(rect, callback)` 可在还没挂接或排版时用显式逻辑范围记录。绘制函数的 `SkCanvas*` 只在本次调用中有效。连续追加会保留之前的绘制命令。整帧更新用 `Replace()` 替换旧命令，`Clear()` 清空画板。

`<CanvasBoard layer-cache="true" />` 默认复用中间层。追加命令只回放新提交的部分，替换内容、像素密度或渲染设备变化会重建缓存。设置 `layer-cache="false"` 或调用 `SetLayerCachingEnabled(false)` 会把同一批命令直接回放到场景，混合模式作用于当前绘制目标。可用 `xmake run ui_gallery --component CanvasBoard` 查看主动绘制和清空。

`CanvasView` 和 `CanvasBoard` 都提供 `GetCanvasMetrics()`，返回 `logical_size_`、取整后的 `physical_size_`，以及横、纵轴每逻辑像素对应的 `pixel_ratio_`。这些值可用于准备渲染参数。应用向 `SkCanvas*` 提交的坐标仍使用逻辑像素。

框架记录子树内使用帧回调的组件与正在运行的属性动画，空闲子树无需逐元素执行帧更新。动画可以在组件挂载前开始，也可以从动画的完成回调注册后续动画。

同一容器只有少数分支需要逐帧更新时，宿主缓存这些分支在子节点中的顺序。分支的活动状态或树结构变化后重建索引，帧回调里挂接、移除或重排组件时仍遵循当前帧的遍历顺序。`xmake run ui_tests --benchmark-frame-dispatch` 在 5 万个同级 `CanvasView` 中推进一个动画，复用已绘制的 32×32 瓦片。macOS ARM64 Release 改动前后各测三轮，稳定帧的 p95 从 94–131 µs 降到 0.67–1.50 µs。计时覆盖宿主调度和缓存绘制，索引首次建立与系统呈现位于测量范围之外。

`TextField` 支持单行、多行、十进制数字和密码模式。使用 SkParagraph 和 ICU 进行文本 shaping、字体回退和字素分段。输入法接入 NSTextInputClient、Win32 IMM、XIM 和 Wayland text-input-v3。Wayland 的输入法协议由合成器提供。密码模式遮盖字符并从平台输入状态中省略周边文本。当前编辑器支持光标、选区、撤销和系统纯文本剪贴板。复制、剪切和粘贴使用平台快捷键。密码字段允许粘贴，复制和剪切不会公开密码。异步粘贴在输入目标、选区或内容发生变化时会作废。

编辑器按 Unicode 词边界移动、扩展选区和删除，删除可以整步撤销。Win32、X11 和 Wayland 使用 Ctrl 配合左右方向键、退格或 Delete。AppKit 使用 Option 配合左右方向键或删除键，向前移动到词尾。左右方向键同时按下 Shift 时保留选区锚点。逐词导航只索引当前连续非空白文本，重复操作复用已分段的边界。密码框把掩码内容视为一个单位。 [Windows 文字快捷键](https://support.microsoft.com/en-us/accessibility/windows/keyboard-shortcuts-in-windows) · [macOS 文字快捷键](https://support.apple.com/en-us/102650)

同一份已提交文本的选区移动、点击定位和密码掩码共用字素边界。输入或删除连接符使相邻字符合并时，光标移到新字素之后，退格和撤销按完整字素恢复。`xmake run ui_tests --benchmark-editor-selection` 测量长文本上重复对齐选区的耗时。同机 macOS ARM64 Release 基准使用 56,000 个 UTF-16 代码单元和 1,024 次查询，选区对齐的 p95 从 436.21 µs 降到 0.125 µs。计时范围是已预热的 `SetSelection()` 调用。

撤销与重做记录保存实际改动的文本片段和选区的两个端点，保留最近 64 次已提交编辑。密码字段不保存编辑历史。`xmake run ui_tests --benchmark-editor-history` 在一份 95 万 UTF-16 代码单元的文档上追加 80 个字符，并核对全部可撤销和可重做的结果。同机 macOS ARM64 Release 基准中，进程峰值常驻内存从 134.58 MiB 降到 19.03 MiB，追加耗时的 p95 从 4.99 ms 降到 2.94 ms。耗时从编辑器接收提交开始，记录到文本变更通知返回。

多行编辑器默认接受 1,048,576 个 UTF-16 代码单元，`max-length` 可以显式提高至 8,388,608。较大的文档按原有段落边界分块，只为视口内的块计算精确排版。屏幕外的块使用独立的高度估计，滚动进入视口时修正尺寸并保留当前锚点。同一行内的编辑会保留其他块的排版和实测高度。连续缩放及常规的输入法同步也会跳过完全在视口外的光标块。输入法仍可同步选区和周边文本，显式查询光标位置或键盘操作把光标带回视口时会解析精确坐标。一个超长段落一旦需要排版，Skia 仍按完整段落处理，以保留自动换行和双向文本规则。窗口宽度改变时复用段落边界、硬换行数量和已生成的字形，只重算块高估计及可见行的换行位置。

`xmake run ui_tests --benchmark-large-editor` 用 50 万个汉字验证首帧、滚动、插入、撤销、退格、连续缩放、文档首尾跳转和分块边界上的输入法。加 `single-paragraph` 测一个超长段落，加 `mixed-paragraph` 测中间夹有超长段落的文档，并检查跳转和点击定位。计时覆盖编辑器接收事件到 Skia CPU 绘制完成，内存统计采用整个测试进程的峰值常驻集。

`xmake run ui_text_demo` 打开使用同一份数据的可编辑窗口，可切换分段、混合和单段文档，直接跳转到开头、段内或结尾。加 `--5m` 载入 500 万字。切换文档会载入新的测试数据。标题栏显示实际使用的 Skia 渲染后端，可加 `--cpu` 强制 CPU 绘制。

`xmake run ui_tests --benchmark-large-editor --5m` 测 10 万行、500 万汉字。macOS ARM64 Release 下，三轮缩放并绘制的中位耗时为 0.160–0.164 ms，复用段落索引前同一用例为 2.65 ms。三轮滚动并绘制为 0.36–0.37 ms，最慢样本低于 0.58 ms，峰值常驻内存约 186 MiB。加 `single-paragraph` 测相同字数的一个无换行段落，首帧排版和绘制为 1.68 秒，插入一个字并重绘为 1.77 秒，峰值常驻内存约 2.21 GiB。

多段落文档中的普通输入、换行和撤销可以增量更新受影响的块，跨块边界或需要重新分块的编辑由完整排版路径处理。相同的 500 万汉字多行基准中，macOS ARM64 Release 两轮对照的换行并绘制中位耗时从 5.03–5.36 ms 降至 0.90–0.92 ms，撤销换行从 4.76–4.79 ms 降至 0.63–0.65 ms，普通插字从 2.27–2.40 ms 降至 1.08–1.09 ms。回归覆盖 CRLF 合并与拆分、下游段落偏移、候选提交和撤销。

同轮 `xmake run ui_tests --native-large-editor` 在 60 Hz 的 AppKit Metal 窗口中滚动 500 万汉字的多行文档，每秒提交 59.63 帧，提交间隔 p95 为 18.22 ms，滚动分发到提交的 p95 为 17.81 ms。

`xmake run ui_tests --native-large-editor` 驱动原生窗口滚动同一份分段文档。加 `cpu` 选择 CPU 路径。本轮 AppKit 在 1800×1240、30 Hz 输出上，Metal 和 CPU 均完成 120 次原生节拍提交，分别为每秒 29.99 和 29.97 次。提交间隔 p95 分别为 34.47 和 34.13 ms。测量涵盖 UI 滚动事件到应用提交，画面呈现时间由系统合成器决定。

长段落首次绘制时为 Skia 原始绘制指令建立空间索引。之后按画布裁剪区重放可见指令，仍使用原段落做选区、命中测试和光标定位。间距、双向文字及表情经过 2× 像素对照，覆盖段落头部、中间、末尾和重新换行。连续缩放时，每个新宽度的首帧直接绘制，宽度稳定后再建立索引。500 万字单段落在 macOS ARM64 Release 下，滚动并绘制的中位耗时从 14.16 ms 降到 0.155–0.164 ms，三轮最慢样本不超过 0.25 ms。首次排版和插入仍使用 Skia 的完整段落布局，实测约 1.8–2.0 秒。索引版本的峰值常驻内存约 2.24 GiB。

`xmake run ui_tests --native-large-editor single-paragraph` 驱动同一单段落的原生滚动。1800×1240、30 Hz 输出上，Metal 和 CPU 均完成 120 次原生节拍提交，每秒分别提交 29.97 和 29.95 帧，提交间隔 p95 分别为 33.73 和 33.98 ms。Metal 可绘制对象恢复与 CPU 回退回归也通过。

同机 macOS ARM64 Release 测试中，分段文档的首帧由 231 ms 降至 26 ms，插入并绘制的中位耗时由 212 ms 降至 0.62 ms，峰值常驻内存由 409 MiB 降至 49 MiB。后来加入的混合段落基准把中间的超长段落留在屏幕外，首帧由 252 ms 降至 25 ms，插入并绘制的中位耗时由 200 ms 降至 0.60 ms，缩放并绘制的中位耗时为 0.33 ms。整份文档只有一个超长段落时，插入并绘制的中位耗时为 176 ms，缩放并绘制为 20 ms。

混合段落基准还覆盖先把光标移入超长段落，再滚回短段落并交替以 640 和 720 逻辑像素宽度绘制的情况。macOS ARM64 Release 下，缩放并绘制的中位耗时从 9.65 ms 降到 0.32–0.48 ms，三轮最慢样本低于 0.69 ms。Ubuntu ARM64 虚拟机上同一用例的中位耗时为 0.38 ms。测试同时验证了屏外光标的选区和周边文本、显式查询返回的屏外坐标，以及光标重回视口时的准确位置。

超长段落的选区按视口查找行范围，再交给 Skia 计算高亮矩形。选择、复制和撤销仍使用完整的 UTF-16 选区。原生替换文本相同时，只更新选区与光标。输入法候选的内容和替换范围相同时，候选光标移动也复用已有排版。macOS ARM64 的 50 万字单段落基准中，全选后滚动并绘制的中位耗时为 1.89 ms，候选光标移动并绘制为 1.56 ms。实际插入仍涉及完整段落排版，本轮实测中位耗时为 185 ms。高亮回归对照了混合左右向文字、表情、尾随空格和 CRLF 的可见像素。

已分块的大文档中，落在单个普通段落块内的候选只替换该块的显示文本。候选变化无需移动已提交字符，也无需调整后续段落的原始索引。显示查询按候选长度差映射位置，取消时恢复该块的已测高度。跨硬换行的候选继续使用完整布局路径。500 万字分段基准中，候选更新并绘制的中位耗时从 5.6–8.3 ms 降至 0.13–0.14 ms，确认后可一次撤销。AppKit 原生焦点与输入法会话回归通过。

AppKit 在切换编辑器、失去窗口键盘焦点或被模态窗口阻止输入时结束当前转换。焦点切换后，同一按键触发的旧会话回调作废。Cocoa 请求确认候选文本时，编辑器将整段替换计为一次撤销。可用 `xmake run ui_tests --native-appkit-ime-sessions` 验证切换、晚到回调和撤销。 [Cocoa 转换取消接口](https://developer.apple.com/documentation/appkit/nstextinputcontext/discardmarkedtext%28%29) · [Cocoa 候选确认接口](https://developer.apple.com/documentation/appkit/nstextinputclient/unmarktext%28%29)

原生输入适配器按需读取会话、选区、文本和候选位置。AppKit 的普通输入和选区查询只取长度与 UTF-16 偏移，系统请求候选位置时才解析几何。窗口失去键盘焦点后，晚到的文本和编辑命令都会被丢弃。Win32 IMM 和 X11 XIM 更新候选位置时无需复制正文，Wayland 本地 XKB 组合只读取会话状态。启用 Wayland text-input-v3 的编辑器继续提供协议所需的周边文本。密码输入在所有查询中省略文本、长度和选区。

`xmake run ui_tests --benchmark-appkit-input-context` 在真实 NSTextInputClient 上对比完整快照和按需快照，检查 50 万字文档中包含表情的替换范围、候选、选区和周边文本。一次同机测量中，Cocoa 提交回调从 134 ms 降至 0.038 ms，随后立刻请求候选坐标仍花费 147 ms。该成本来自超长单段落的排版。

超长单段落也使用编辑器的分块缓存，首次遇到新内容仍交给 Skia 完整排版。确认已显示的候选、撤销和重做可以复用文本、样式及排版上下文完全匹配的结果。每个编辑器在超长段落源文本合计不超过 1,048,576 个 UTF-16 代码单元时最多保留两个结果，单段超过预算时只保留当前结果。滚动、绘制和光标查询复用同一个块的排版时按块索引查找。超长文档的光标对齐从已知字素边界开始分段，遇到未完整包含的字素时使用完整文本分段。

macOS ARM64 Release 的 50 万字单段落回归中，确认已显示候选并立即读取坐标从 119.49 ms 降到 0.59 ms，撤销从 175.03 ms 降到 0.19 ms，重做从 121.81 ms 降到 0.18 ms。三个操作均核对了候选位置、选区和完整正文。首次排版不同的提交结果约需 123 ms。独立的持续编辑基准中，50 万字单段落的进程峰值常驻内存从 524 MiB 增至 754 MiB。500 万字单段落的滚动并绘制中位耗时为 0.17 ms，首次插入新内容并绘制约需 2.02 秒。

AppKit 的原生键盘基准通过应用激活和窗口取得键盘焦点的通知开始采样，并在基准窗口内限定采样按键的来源。采样需要测试窗口成为前台键窗口。焦点等待超时会报告当前前台应用和测试窗口状态。两张各 5 万条数据的列表同时滚动、更新和处理输入时，本轮 Metal 和 CPU 分别每秒提交 59.98 和 60.23 帧，按键分发到提交的 p95 分别为 1.18 和 2.63 ms。

切换到焦点通知后，使用 `ui_chat_demo --renderer gpu --benchmark-native-input --rolling --verify-performance` 在 1960×1340 物理像素、2× 和 60 Hz 输出上通过严格验收。双列表各 5 万条同时滚动、更新和输入时每秒提交 59.99 帧，提交间隔 p95 为 17.05 ms，按键分发到提交 p95 为 0.88 ms。80 次连续缩放均提交目标尺寸，p95 为 2.80 ms，进程峰值常驻内存为 137.41 MiB。另一次运行完成原生输入，但纯滚动阶段出现 55.64 ms 的提交间隔，超过三个刷新周期的上限。

macOS 的控件无障碍树由 AppKit 原生接口提供，覆盖标签、按钮、复选框、单选按钮、开关、单行与多行输入框、密码输入框和虚拟列表。组件可以通过 XML 的 `accessibility-label` 或 `SetAttribute("accessibility-label", …)` 设置名称。无障碍操作走现有按钮事件与编辑器撤销路径，密码字段仅暴露安全输入框的角色。 [Apple 自绘控件无障碍接口](https://developer.apple.com/documentation/Accessibility/integrating-accessibility-into-your-app)

AppKit 和 Win32 查询编辑器角色、名称、焦点和位置时，均使用 `AccessibilityQuery::METADATA`，由显式读取值的接口提供全文。AppKit 另支持读取 UTF-16 字符数、选区和指定范围，密码字段不返回这些信息。`xmake run ui_tests --native-appkit-accessibility` 核对 50 万汉字编辑器中的反向选区、表情范围、密码保护和控件移除后的句柄失效。同机 Release 的进程内查询 p95，从含全文的约 2.88 ms 降到元数据的 0.084 µs。该计时覆盖共享控件快照，不包含系统跨进程传输。 [AppKit 文本范围查询](https://developer.apple.com/documentation/appkit/nsaccessibilityprotocol/accessibilitystring%28for%3A%29?language=objc)

AppKit 辅助技术可以设置普通编辑器的 UTF-16 选区。选区按字素边界对齐，沿用现有的候选取消和光标更新路径。文字范围和插入点使用编辑器当前排版转换成屏幕坐标，矩形裁剪到可见区域。原生回归覆盖大文档末尾的表情和光标、移出视口的文字、禁用控件和密码字段。 [AppKit 文本范围坐标](https://developer.apple.com/documentation/appkit/nsaccessibilityprotocol/accessibilityframe%28for%3A%29?language=objc)

AppKit 文本行查询使用当前宽度下的视觉行，包括自动换行、CRLF 和末尾空行。分块编辑器仅在明确查询时补算此前各块的行数并缓存累计值，查询不会把这些块的实测高度写入滚动布局。改变文字、候选或宽度会使受影响的计数失效。在 macOS ARM64 Release 的 50 万汉字原生回归中，首次查询文档末尾的视觉行耗时 160.81 ms，重复读取该行范围的 p95 为 0.584 µs。 [AppKit 行范围接口](https://developer.apple.com/documentation/appkit/nsaccessibilityprotocol/accessibilityrange%28forline%3A%29)

Win32 通过 `WM_GETOBJECT` 公开 Windows UI Automation 树，使用同一组控件名称、焦点、屏幕坐标和行标识。UI Automation 客户端可激活按钮、切换复选框、编辑公开文本、按坐标命中和定位虚拟行。平台回调在窗口所属的 STA 上执行。`xmake run ui_tests --native-win32-accessibility` 从独立客户端线程检查标准控件、密码值保护、可撤销的编辑和 5 万行列表定位。 [Microsoft UI Automation 服务端](https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-serversideprovider)

`ListView::SetAccessibleRows(describe, activate)` 接收按绝对索引读取行名称的回调，以及可选的行激活回调。AppKit 可以读取总行数、当前可见行和指定的屏幕外行。读取行名称直接访问数据源，实际滚动才绑定视口附近的组件。逻辑行对象在滚动复用和内容刷新时维持身份，重新设置数据源或语义回调时撤销旧行句柄。`xmake run ui_tests --native-appkit-accessibility` 覆盖 20 万行列表的随机查询、定位、激活以及模型替换。 [AppKit 无障碍列表接口](https://developer.apple.com/documentation/appkit/nsaccessibilitylist)

AppKit 的无障碍位置查询优先交给命中的原生子视图。Skia 控件按绘制层级、变换和父级裁剪查找。虚拟列表用累计行高直接定位逻辑行，位置查询无需读取行名称、绑定组件或预先枚举无障碍树。

AppKit 和 Win32 在成功提交界面后发布无障碍树更新。控件增删、显隐、名称变化以及虚拟列表换数据等同一帧内的修改合并为一次通知。提交失败时保留待发更新，正常滚动复用行视图时保留原有逻辑行标识。Win32 的原生测试订阅 UI Automation 结构事件，并检查模型替换后旧行句柄已失效。

Win32 在切换编辑器或丢失原生键盘焦点时取消原有 IMM 组合，并丢弃尚未配对的 UTF-16 代理项。退出旧编辑器后，晚到的 IMM 更新、结束和字符消息不会修改新编辑器。新的组合开始或 IME 按键可以恢复输入。同一编辑器仍可处理在组合结束消息之后到达的确认字符。IMM 仅报告候选光标变化时，编辑器保留候选文字并更新 UTF-16 选区。读取不到结果时保留已提交文本和选区。Win32 窗口回归使用独立 IMM 上下文检查这些顺序，也在失焦回调中派发旧消息，验证嵌套分发期间的焦点隔离。 [Microsoft 的 IMM 组合消息说明](https://learn.microsoft.com/en-us/windows/win32/intl/wm-ime-composition)

Win32 分别配对普通键盘和 IMM 消息中的 UTF-16 代理项，控制字符会中断未完成的配对。`WM_UNICHAR` 可直接输入补充平面字符。原生按键重复逐个提交，使输入框能在最大长度处停止，并在一次编辑触发焦点切换时终止本批重复输入。`--native-win32-window` 覆盖了这些字符消息和焦点变化。 [WM_CHAR](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-char) · [WM_UNICHAR](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-unichar)

X11 在同类焦点边界重置 XIM。Wayland 本地 XKB Compose 将未完成的序列绑定到发起组合的编辑器，独立于合成器的 text-input-v3 会话。

插入光标在输入、点击和键盘移动时立即亮起，静止时每 500 毫秒切换亮灭。输入法组合期间光标保持可见，文本形成选区或窗口失去键盘焦点时隐藏。闪烁只在下一次亮灭切换时请求绘制。

窗口通过 Skia 将画面绘制到当前后端的 GPU 或 CPU 表面。布局仅在约束或 Yoga 样式变化时重新计算，平台合并重绘请求。`HasVSync()` 查询原生时钟能力，`RequestVSync()` 注册一次性原生回调并请求绘制。`RequestDisplayTick()` 只请求回调，回调造成的界面变更可在当前节拍绘制。macOS 用 CADisplayLink 和旧系统的 CVDisplayLink，Windows 用 DXGI，X11 用 Present MSC，Wayland 用合成器帧回调。X11 的连续重绘以最近一次原生刷新计数为基准请求下一拍，显式回调、恢复后的首帧和屏幕变更后的首帧重新向服务器请求节拍。应用定时器独立于 VSync。没有可用原生时钟时，显示回调请求返回失败。窗口不可绘制时，已排队的回调可能暂停。 [X11 Present 协议](https://cgit.freedesktop.org/xorg/proto/presentproto/tree/presentproto.txt)

对内容较稳定的视图子树，可用 `tile-cache="true"` 或 `SetTileCaching(true)` 开启 Skia tile 缓存。组件布局和变化范围使用逻辑像素，缓存按 Skia 的实际比例和亚像素原点对齐物理像素。普通场景使用 256×256 tile，符合细网格预算的大场景使用 128×128 tile。每个子树的图像缓存最多 64 MiB。GPU 窗口将图像保留为同设备纹理，CPU 模式使用光栅图像。

`CanvasView::RequestDraw(rect)` 接收逻辑像素变化范围。每块 tile 最多保留四个互不重叠的物理脏区，合并相交区域，超过上限时用包围矩形覆盖全部变化。缓存复用绘制表面，分别清除并补绘各脏区。绘制命令仍引用旧快照时，Skia 会保留旧像素。大型固定位置容器通过空间索引查询和按顺序绘制相交的子视图。布局变化和缺失的局部变更记录会触发完整缓存更新，缩放和亚像素原点变化会重建物理网格。同设备、同物理网格的完整内容更新可复用离屏表面。GPU 合成连续瓦片时直接提交缓存中的图片列表，跨行的局部视口复用批次缓冲区。原生窗口提交完整帧。

大型 tile 网格在小视口内只补录与裁剪相交的瓦片。已缓存瓦片离开视口后保留原图和累计脏区，重新可见时只补绘变化部分。内容连续变化时，可直接按视口绘制，待同一版本再次出现后再生成瓦片。视口覆盖网格较大比例时可复用完整的 Skia 指令录制。

瓦片可见范围使用设备像素裁剪。5 万个固定位置组件中，256×256 物理像素的视口与单块瓦片对齐时，首次自绘回调从 2,304 次降到 256 次。像素回归检查了 1.25× 缩放、亚像素平移，以及水平或垂直抗锯齿裁剪边缘跨进相邻瓦片时的像素覆盖。两个分数像素裁剪边缘相交时，Metal 的瓦片合成和直接填充在角点存在覆盖率差异，优化前后均可复现。 [Skia 设备裁剪边界](https://api.skia.org/classSkCanvas.html)

`xmake run ui_tests --benchmark-tiles` 验证直接绘制、稳定缓存、移动视口和内容更新。在 macOS ARM64 Release 的交替测试中，384×320 物理像素、2× 的视口覆盖 5 万个固定位置组件。首次绘制回调数从 50,000 降到 1,024，耗时从 15.37–15.61 ms 降到 2.52–2.55 ms。连续变更的 p95 从 0.75–0.88 ms 降到 0.130–0.132 ms。稳定内容平移的 p95 从 0.272–0.282 ms 升到 0.512–0.530 ms，该阶段会为首次进入视口的瓦片补录指令。`xmake run ui_tests --benchmark-dense 50000` 单独测量 5 万个元素同时可见的光栅绘制成本。

同轮 AppKit Metal 在 1960×1340、2×、60 Hz 输出上通过原生像素回归和 `--rolling --verify-performance`。两张各 5 万条的列表验证了 35,904 条追加与淘汰。滚动、更新和输入并发时每秒提交 59.96 帧，提交间隔 p95 为 17.98 ms，按键分发到提交 p95 为 2.83 ms，连续缩放到提交 p95 为 4.12 ms。滚动阶段 GPU 像素回读为零。

`--benchmark-tiles` 还覆盖单瓦片、跨四瓦片的脏区更新以及旧快照的保留。macOS ARM64 的 384×320 像素 CPU 光栅对照中，复用表面后，单瓦片更新中位数从 51–53 µs 降至约 31 µs，跨四瓦片从 73–99 µs 降至约 34 µs。Metal 的 5 万个可见元素局部更新以 60.00 帧每秒提交，160 帧平均每帧只调用 4 次自绘，完整帧工作 p95 为 0.31 ms。

滚回一块已缓存且有两处离屏变更的瓦片时，5 万元素基准的自绘回调峰值从 256 次降到 13 次。在同一台 macOS ARM64 设备上，改动前后各测试三轮，每轮返回视口 160 次。各轮绘制中位数从 0.145–0.344 ms 降至 0.041–0.102 ms。原生 Metal 像素回归额外验证了两次离屏修改跨帧累计后，与直接绘制结果一致。

同一瓦片的稀疏补绘基准在 5 万个固定位置组件的 384×320 像素视口里交替提交包围矩形和两个独立脏区。macOS ARM64 CPU 光栅下，单帧绘制回调峰值从 225 次降到 13 次，p95 从 0.144 ms 降到 0.045 ms。像素回归覆盖独立脏区间的内容保留、相交脏区传递合并和容量回退。双列表各 5 万条的 Metal 滚动与批量更新基准在 60 Hz 输出达到每秒 60.00 次提交，连续缩放到提交 p95 为 1.50 ms，峰值常驻内存为 137.88 MiB。该轮文本通过宿主接口提交，单独的原生键盘测量在等待 AppKit 焦点时中止。

三个桌面系统都先合并窗口的重绘请求，再进入平台绘制入口。macOS 通过 `common/thread/backend/apple/run-loop.h` 接入 AppKit 主循环，CPU 和 Metal 均在 `updateLayer` 中执行布局、Skia 绘制及提交。Win32 使客户区失效后在 `WM_PAINT` 中绘制。X11 将请求放入本地 Expose 队列，与原生暴露事件同批处理。Wayland 的合成器帧回调唤醒宿主事件循环，事件循环在该批协议事件处理完毕后处理申报的重绘。显示信号可以为动画和重绘调度提供节拍，尺寸变化可以直接请求原生绘制。 [Xlib 事件队列](https://www.x.org/docs/X11/xlib.pdf#page=227) · [Wayland 表面帧回调](https://wayland.freedesktop.org/docs/html/apa.html)

获取绘制表面期间收到尺寸变化或关闭通知时，共用绘制流程会释放这次获取的帧资源。待绘制的最新尺寸由下一次原生绘制处理。`xmake run ui_tests` 模拟获取表面期间的 1× 到 1.5× 变化，检查旧帧跳过布局与绘制，以及下一帧使用一致的逻辑视口和物理尺寸。

### 运行中调整显示缩放

应用统一使用逻辑尺寸。普通控件、XML 布局、虚拟列表和 [GridView](component-api.md#虚拟网格) 由 UI 模块跟踪系统变化。调整显示缩放或把窗口拖到另一台显示器时，无需重建窗口、重载 XML、监听系统消息或手动乘以 DPI。用户的浏览器页面缩放由浏览器保留。

自绘回调收到的画布已应用逻辑到物理像素的变换。自管位图时，可在绘制中用 `GetCanvasMetrics()` 取得目标密度和像素尺寸。窗口预绘制期间 `Window::GetMetrics()` 返回正在准备的几何，其他时候查询原生窗口。外部渲染器自行维护的纹理和交换链仍由接入方按本帧尺寸更新。可用 `WindowMetrics::MatchesFrame` 判断像素、逻辑尺寸与缩放是否匹配。详见[运行中显示缩放验收](commercial-checks.md#运行中显示缩放)。

已打开的窗口会随系统缩放设置刷新。Win32 响应 `WM_DPICHANGED` 并应用系统建议的窗口尺寸，AppKit 响应 backing 属性变化，Wayland 跟随合成器给出的每表面分数比例，并保留 xdg-shell 规定的逻辑尺寸。合成器缺少分数缩放或 viewport 扩展时，继续使用整数输出比例。X11 订阅根窗口的 `RESOURCE_MANAGER`，在 `Xft.dpi` 变化后更新布局、输入坐标、屏幕信息和窗口最小及最大尺寸约束。X11 的物理窗口尺寸由窗口管理器控制。独立 Xvfb 上的 `xmake run ui_tests --native-x11-dpi` 可验证整窗重排和输入坐标。 [Win32 DPI 通知](https://learn.microsoft.com/en-us/windows/win32/hidpi/wm-dpichanged) [GNOME 的 X11 DPI 发布逻辑](https://browse.dgit.debian.org/gnome-settings-daemon.git/tree/plugins/xsettings/gsd-xsettings-manager.c)

Wayland 分数缩放使用同一套逻辑布局和输入坐标。CPU 和 GPU 都按合成器指定的比例获取整像素缓冲，并在提交时设置逻辑 viewport。原生协议回归同时检查缓冲尺寸、左右对角像素、50,000 条虚拟列表以及没有 xdg-shell configure 时的纯比例切换。 [Wayland 分数缩放协议](https://wayland.app/protocols/fractional-scale-v1) [Viewporter](https://wayland.app/protocols/viewporter)

改用上述重绘入口后，Ubuntu 24.04 ARM64 虚拟机通过完整 Linux 原生回归。X11 在最大化和还原后读取客户区右下角的像素，12 次同批尺寸变更只提交一帧。Wayland 在 1× 和 2× 下检查每次提交的两个对角，普通、透明和 GPU 请求回退到 CPU 的三种模式各通过 84 帧，其中 80 次连续缩放的配置接收到提交 p95 分别为 1.43、2.13 和 1.30 ms。同一套件还验证了 X11 和 Wayland 的 EGL 恢复、键盘组合输入以及 Wayland 输入法的撤销与焦点切换。

AppKit 收到新的窗口尺寸或显示比例时，同步更新 Metal 图层和后续 drawable 的尺寸，再使整个内容视图失效。等候 `updateLayer` 的短暂间隙里，旧帧随新视口缩放。绘制期间请求的最大化、最小化和还原由原生主循环在当前图层更新结束后执行。`xmake run ui_tests --native-appkit-maximize` 检查普通尺寸、放大、最大化和还原时的 CPU 四象限像素和 Metal 绘制范围，并验证从帧回调请求最大化的路径。修复后在 1960×1340、2×、30 Hz 输出上，两张各 5 万行的列表在连续 80 次缩放中，CPU 的请求到提交 p95 为 2.88 ms，Metal 为 5.43 ms。两种模式在滚动和批量更新阶段均通过帧间隔门槛。 [AppKit 图层重绘策略](https://developer.apple.com/documentation/appkit/nsview/layercontentsredrawpolicy-swift.enum/duringviewresize?language=objc)

原生聊天基准按纯滚动、批量更新、空闲输入、并发输入和连续缩放分别输出帧内阶段。`Frame stages` 包括表面获取、清屏、布局、帧更新、原生子视图同步、Skia 绘制、收尾和提交。此测量只在基准为宿主显式启用时采集，其中分位数按各阶段独立计算。

上述重绘入口在同一 Ubuntu ARM64 虚拟机用 Xorg dummy 59.88 Hz 和 Weston 13.0 60 Hz 通过 `--rolling --verify-performance`。Skia GPU 路径使用 Mesa 25.2.8 软件驱动，滚动 GPU 回读为零。两张各 5 万行的列表同时滚动、更新和处理原生键盘时，X11 和 Wayland 分别每秒提交 60.01 和 59.86 帧，提交间隔 p95 分别为 19.25 和 19.52 ms，按键分发到提交的 p95 分别为 16.61 和 16.06 ms。每轮滚动追加并淘汰 35,904 条记录，峰值常驻内存分别为 195.99 和 193.07 MiB。X11 连续 80 次缩放请求到提交的 p95 为 6.45 ms。仅滚动和批量更新的 Wayland 阶段有 3 次提交间隔超过 25 ms，最长为 33.73 ms。

改用原生重绘入口后，在 1960×1340、2×、30 Hz 的 AppKit 输出上，两张各 5 万行的列表同时滚动、批量更新和处理原生键盘。CPU 的表面获取、清屏、布局、动画、原生子视图、Skia 绘制、收尾和提交 p95 依次为 0.256、2.782、0.735、0.064、0.001、4.843、0.123 和 0.023 ms。Metal 同样各阶段为 0.127、0.041、0.826、0.057、0.001、0.709、0.192 和 0.883 ms。应用侧工作 p95 为 CPU 8.71 ms、Metal 2.75 ms，两者分别每秒提交 30.00 和 29.99 帧。连续 80 次缩放请求到提交的 p95 分别为 3.27 和 5.37 ms。纯滚动加批量滚动阶段等候原生节拍的 p95 分别为 27.93 和 32.55 ms，显示节拍的等待单独记录。

在相同输出上另建两个 Release 二进制，只切换 AppKit 的重绘入口，按交错顺序比较两条路径。CPU 使用带原生按键的完整测试，旧路径完成两轮，新路径完成三轮。纯滚动帧间隔 p95 的轮次中位数为 34.95 → 34.94 ms，缩放请求到提交为 3.37 → 4.04 ms。Metal 使用应用内的文本输入，避免原生键盘对照中遇到的前台焦点变化。两条路径各完成三轮，纯滚动帧间隔 p95 为 33.74 → 34.70 ms，缩放为 2.78 → 4.46 ms。收到显示节拍到开始绘制的 p95 从 0.045 增到 0.92 ms（CPU），从 0.01 增到 0.26 ms（Metal）。两种渲染模式的纯滚动提交率都接近 30 帧每秒。Metal 新路径有一轮批量更新出现 92.67 ms 的最长帧间隔，通过了该基准的 100 ms 上限。

AppKit 的 Core Graphics 位图回退路径用数据提供器保留不可变的 Skia 快照，旧帧的像素保留到渲染系统释放。

Wayland 在合成器支持 xdg-decoration 时请求服务端装饰，并使用整数倍输出缩放。GPU 帧通过 EGL 窗口缓冲提交。CPU 窗口保留最多三个共享内存槽，只在收到 `wl_buffer.release` 后才重新写入对应的存储。尺寸变化时复用已释放的共享池，必要时扩大池，大幅缩小时重新分配较小的池。 [Wayland 共享内存池与缓冲区释放协议](https://wayland.freedesktop.org/docs/html/apa.html)

Wayland 的 text-input-v3 按 UTF-8 字节发送上下文。编辑器按字符边界截取至多 4000 字节，并把同一批删除和候选提交合并为一步撤销。切换同一窗口内的输入框会重新建立输入法会话，密码框省略周边文本。同一输入框收到较旧回执时仍处理其中的编辑，等待匹配回执后再发送新的上下文。等待期间由键盘或应用产生的文本和选区变化会随上下文标为外部变更。 [Wayland text-input-v3 协议](https://github.com/wayland-mirror/wayland-protocols/blob/1.36/unstable/text-input/text-input-unstable-v3.xml)

编辑器直接从原文编码这个范围，滚动和缩放复用已编码的周边文本。提交的正文变更会更新文档版本，即使修改发生在周边范围外，也能识别过期删除请求。只有输入法要求删除候选两侧且必须保留候选底下原有的已提交文字时，才请求完整文本。`xmake run ui_tests --benchmark-bounded-input-context` 可对比同一份 50 万字符文档的完整查询和有界查询。在 macOS ARM64 的共享编辑器基准中，查询 p95 从 141 µs 降至 5.6 µs，核对了绝对位置、反向选区、表情两侧删除和单步撤销。
