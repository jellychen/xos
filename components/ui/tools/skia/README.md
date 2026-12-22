# Windows D3D12 发布配置

性能优先。保留 Skia 的 CPU 绘制路径、SDF 文字、Ganesh 和 Direct3D 12，继续使用正常 Release 速度优化。这个可选配置用于只部署 D3D12 与 CPU 的桌面程序。默认构建仍可使用原有的多后端 SDK。

## 适用范围

- 本次验证使用 Skia chrome/m159、Windows 10 x64、LLVM 20.1.8、MSVC 14.33.31629、Windows SDK 10.0.20348.0、动态 CRT。编译机需要 GN、Ninja、Python 3 和 Visual Studio C++ 工具。
- 将 `clang_win` 改成本机 LLVM 根目录，确保包含 clang-cl、lld-link 和对应版本的内置头文件。使用 clang-cl 编译 Skia，应用可继续用 MSVC。m159 的 `src/opts/SkRasterPipeline_opts.h` 在纯 MSVC 下默认选择标量管线，单独设置 /O2 无法恢复 SIMD。保留运行时 CPU 指令集分派，避免给整个程序强制指定 AVX2。
- 依赖系统 icu.dll 和 DirectWrite。系统无 ICU、依赖捆绑 ICU 数据、需要 ANGLE 或 Vulkan、依赖 GDI 字体管理器或 Skia PDF、XPS、DNG 功能时，保留原来的 SDK 配置。此配置不改变其他平台的后端。
- 需要 [VideoView](../../README.md#videoview) 时可改用 `--ui_video=y` 并配置 `--audio_ffmpeg_root`。D3D12 可导入 D3D11VA 在 GPU 上转换的共享纹理，不需要 ANGLE 或 GLES。
- `skia_enable_optimize_size` 保持 false。m159 的该选项会启用 `SK_FORCE_RASTER_PIPELINE_BLITTER` 并关闭 SDF 文字。不要为了缩小包体积而启用它。Xmake 的 `ui_dead_strip` 仅控制分段和链接回收，保留编译器的 Release 优化级别。

## 重建 Skia

在独立的 Skia 工作副本里按 DEPS 固定版本同步依赖。此配置实际使用 d3d12allocator、expat、harfbuzz、icu、libjpeg-turbo、libpng、libwebp、spirv-cross、wuffs 和 zlib。使用工具目录里的 `windows-d3d12.gn` 作为 `out/fast/args.gn`。如有必要调整 win_vc。相对 include 路径要求输出位于 Skia 根目录下两层。

同版本旧工具链可在未修改的 m159 源码上应用 `m159-msvc-14.33.patch`。它兼容旧 MSVC 的函数指针数组初始化、缺少 IDWriteFontSet4 的 Windows SDK 和缺少 ubrk_clone 的系统 ICU 导入库。其他工具链先检查是否确实需要这些改动。以下示例从开发者 PowerShell 执行，变量指向本文件所在目录及上一层工具目录。

```powershell
git apply --check "$preset/m159-msvc-14.33.patch"
git apply "$preset/m159-msvc-14.33.patch"
New-Item -ItemType Directory -Path out/fast
Copy-Item "$preset/windows-d3d12.gn" out/fast/args.gn
bin/gn.exe gen out/fast --fail-on-unused-args
ninja -C out/fast skia svg skottie skparagraph skunicode_icu skshaper
$libs = Get-ChildItem out/fast -Filter '*.lib' | ForEach-Object Name
py -3 "$tools/pack-skia.py" out/fast out/fast/xos_skia.lib @libs --zip out/fast/xos_skia.zip
```

打包脚本要求完整的 GN 对象目录和新的输出文件。它对照每个归档成员的内容校验原始对象，仅去除重复收录的路径，再验证合并结果。不要把上次合并的文件作为下一次输入。发行时只分发合并库和匹配的头文件、依赖说明、许可材料，保留原始构建目录供审查。

`--zip` 可选，仅用于传输静态库。工具在输出 ZIP 前逐块比对解压内容和原库。构建时使用解压后的 .lib，应用运行时没有解压步骤。ZIP 不含头文件、许可文件和其他依赖。

## 连接 XOS

使用独立的 Xmake 配置目录和构建输出目录。在现有 Windows UI 配置基础上设置以下参数，沿用项目的 Expat、Abseil 和 WebView2 SDK 路径。

```text
-p windows -a x64 -m release --runtimes=MD --ui_only=y
--ui_windows_d3d=y --skia_d3d12=y --ui_d3d12_only=y --ui_dead_strip=y
--ui_video=n --ui_vulkan=n --skia_root=<Skia源码根目录>
--skia_libdir=<Skia源码根目录>/out/fast --ui_skia_libs=xos_skia --skia_libs=icu
--cxflags="/utf-8 /DXML_STATIC /DSK_GANESH /DNDEBUG /Zc:__cplusplus /bigobj"
```

原版与候选版分别构建相同程序。归档大小、可执行文件大小和实际安装包大小分别记录。静态库不是应用运行时必须携带的文件。包含 WebView 的程序还要核算加载器、WebView2 Runtime 部署方式以及 VC 运行库。不同 Skia 构建的头文件和宏不能混用。

## 性能与体积回归

在构建的可执行文件目录中运行以下测试。每次只运行一项，避免构建或录屏影响帧间隔。

```powershell
.\ui_tests.exe --benchmark-tiles
.\ui_tests.exe --benchmark-dense-native 50000 cpu shared-tiles
.\ui_tests.exe --benchmark-dense-native 50000 gpu shared-tiles
.\ui_update_tests.exe --parity
.\ui_stability_tests.exe --native cpu --strict --seconds 30
.\ui_stability_tests.exe --native gpu --strict --seconds 30
```

密集场景在五万个可见元素中持续更新一个控件。分别记录首帧、每帧绘制回调次数、帧工作耗时与提交间隔。严格模式还检查最大帧间隔和绘制提交峰值，超过 100 毫秒和六个刷新周期两者中的较大值即失败。若出现异常，请保留失败轮次并检查同一时段的窗口遮挡、设备状态和系统负载。

在仓库根目录运行，两个目录各自放置同一版本的 ui_stability_tests。测试使用百万行虚拟列表，会创建真实窗口。固定显示器、系统缩放和电源模式，避免运行并行构建。报告包含每轮原始输出及中位数。

手动检查时运行 `ui_stability_tests --native gpu --interactive`，加 `--scroll` 可持续滚动。将 gpu 替换为 cpu 复测。分别拖动标题栏和四条边，再双击最大化和还原。交互模式不会自动调整窗口尺寸。自动压测会主动改变尺寸并高速滚动，运行时请保持窗口无遮挡且不要操作窗口。

在 Windows SDR 桌面用 `py -3 -B benchmark/ui/tests/win32-resize-pixels.py 路径/ui_stability_tests.exe` 检查合成结果。测试会短暂置顶自己的窗口，在静止和滚动场景下以固定和移动原点两种方式改变尺寸。每次等待 DWM 合成后，一次读取客户区最右侧 180 像素宽的区域，在同一幅画面中检查背景、底边和滚动条的 8 个位置。请保持显示器有足够空间，遮挡会中止测试。该检查能捕获部分黑白闪帧，无法覆盖采样间隔内的所有变化。

```sh
python -B benchmark/ui/tests/compare-desktop.py REFERENCE CANDIDATE --runs 3 --seconds 15 --report comparison.json
```

可用 `--max-work-regression-percent 0` 阻止绘制和提交的 P95 中位数高于对照。加上 `--max-resize-regression-percent 0` 还能约束从请求调整窗口大小到提交新尺寸首帧的 P95 中位数。旧版本缺少该指标时，显式要求检查会失败。原生测试提前退出时，报告保留该轮日志和退出码，其余轮次继续执行，整体验收仍然失败。

两份程序都支持 DXGI 进程显存采样时，可用 `--max-gpu-memory-regression-percent 5` 将本地显存采样峰值和停止动画后的空闲用量分别限制在对照中位数的 105% 以内。此参数只检查 GPU 轮次，缺少有效采样会失败。峰值取自定期采样，可能漏掉短时尖峰。普通 CPU 轮次继续检查帧间隔、重绘与进程内存。

发布检查器另支持 `--max-quick-bytes` 指定快速示例的可执行文件上限。测试通过不代表所有负载都更快，仍需检查大窗口缩放、复杂文字、无障碍、高刷屏和长时间运行。
