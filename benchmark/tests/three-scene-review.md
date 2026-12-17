# Three.js r187 画面复核

解压后打开 `diagnosis/index.html`，保留同级 `images` 文件夹。默认显示名称以 `webgl_` 开头的样例，可切换到全部非 WebGPU 条目。左右键翻页，在帧菜单选择单次回放或固定姿态。人工标记只代表人工结论，导出记录不会修改评分。

## 逐项复核

打开 `diagnosis/focus.html`，默认按 `three-scene-focus.tsv` 中的顺序浏览 75 个去重的 WebGL 样例。展开顶部清单即可跳到某一项，左右键切换。单次回放的检查重点和原始网页截图独立显示。每帧可查看合并差异图，也可分别查看四张设备差异图。按空格可临时查看参考图。表格中的平均差为 8 位 RGB 通道绝对误差的均值，精确判定使用原始通道值，不依赖显示精度。

`focus.csv` 为每帧、每个后端各存一行。单次回放同时记录输入摘要、采集批次和未完成的资源请求数。固定姿态由另一套样例产生，不共用该摘要。回放标记按输入摘要区分，复采后需要重新确认。

### 保留人工标记和原图

第一次导入前保留标记时的 `review.json` 和原批次目录。将完整的单次回放标记导出到独立文件，向下方的报告生成命令追加 `--rerun review-clip --compare-run review-clip --rerun review-marked-final --marks "$ROOT/diagnosis/review-marks.json"`。这两个复测批次分别使用原始输入和重新采集的输入。导入时按样例名、记录类型及场景包摘要匹配全部条目，保留 `marks-baseline.json` 供再次生成。原始导出和新一轮人工复核分别保存，复测批次使用独立的标记键。

打开 `overview.html` 可滚动对照全部标记。切换到原图时，参考图和误差同时回到标记时的批次。`flagged.html` 仅列出原标记有差异的样例。`marks.csv` 按样例和设备记录新旧误差及图片路径。重新采集的两帧可能存在动画或随机状态漂移，不应将全部差异归因于渲染器。

NXR5 增加多视口相机和裁剪参数。NXR6 支持独立 UV、每实例形变权重及直接输出颜色的标志。静帧适配器会将已识别的点属性转成面向相机的几何，把固定数组层转成二维源贴图。离线块解码器只在独立上下文中解码输入纹理的基础层。以上转换不能证明引擎实现了原示例的定制着色器、动态更新或整个多遍流程。

NXR7 记录透明材质单遍绘制选项与自定义混合参数。部分属性程序按当前提交的参数重建几何和颜色。数组渲染目标的回放使用记录的层号和亮度增益，只适用于已识别的切片操作。

本轮在原有复测命令末尾追加 `--rerun review-reflect-flat --compare-run review-reflect-flat --rerun review-submission-final --rerun review-fields-final --rerun review-fields-verified --compare-run review-fields-verified`。打开 `latest.html` 可查看半调、渐进光照和三项体渲染。打开 `overview.html` 可查看全部 75 个标记。

NXR8 记录动态立方体相机的参数。原生端在冻结姿态下重新渲染六个方向。光晕使用提交时的加法精灵参数，尚未重建动态遮挡查询。

NXR9 在清屏色之后增加可选景深参数，在每个立方体材质绑定之后增加可选的独立六面数据。回放使用原生 Bokeh 和按接收物屏幕尺寸选择的手工 mip 层。焦平面、镜头色散、亮斑和逐片元 LOD 仍需分别验证。旧回放包不读取这些扩展字段。

NXRA 增加 RGB 半调参数、渐进光照贴图的方向光历史和 3D 标量场输入。全屏半调会重新提交源场景和最终全屏三角形，原先漏掉最后一步的参考截图仅保留为历史记录。渐进光照只保留最近 64 批方向光，使用静态物体的 UV 图集。体数据传输为 X 轴最快的单通道字节或浮点数组。色表只传输源纹理。旧版回放包无需这些字段。

NXRB 保留环境与背景各自的 XYZ 旋转，以及传统材质的立方体旋转。采集时先把其他欧拉角顺序换算为 XYZ。旧包只有 Y 轴，回放时 X、Z 为零。所有标准材质绑定同一显式环境且强度、旋转一致时，可以共用场景级照明。独立的多套材质环境仍会标记为覆盖不足。

### 检查多重采样下的连续加载

用同一批场景包做两次对照。第一次单独回放 `webgl_buffergeometry_attributes_integer`。第二次按原顺序连续回放多组场景，最后一项使用相同的整数属性包。两次使用同一个后端、相同的采样数和分辨率。每轮启动新的进程，同一轮中的场景共用一个渲染器。

```sh
mkdir -p "$OUT" || exit 1
case_id=webgl_buffergeometry_attributes_integer
printf '%s\n' "$case_id" > "$OUT/single.txt"
"$RUNNER" --backend="$BACKEND" --input="$PACKETS" --list="$OUT/single.txt" --output="$OUT/single" || exit 1
for run in 1 2 3 4 5; do
    "$RUNNER" --backend="$BACKEND" --input="$PACKETS" --list="$SEQUENCE" --output="$OUT/batch-$run" || exit 1
    cmp "$OUT/single/$case_id.ppm" "$OUT/batch-$run/$case_id.ppm" || exit 1
done
```

`SEQUENCE` 是每行一个场景名的文本文件，末尾保留实例、粒子、整数属性三组输入。每轮使用新的输出目录。先检查同一后端是否稳定，再按原容差比较 Three.js 参考。单独加载通过仍可能漏掉绘制中途上传新资源导致的覆盖丢失。

### 单独验证环境旋转

用 `xmake build nerion_environment_tests` 构建测试。下面的 `THREE` 指向包含 `build/three.module.js` 的 r187 目录，`BIN` 是对应系统的二进制目录，`OUT` 是本次采集目录。Chrome 需启用硬件加速。Node 使用 Playwright，Python 比较需要 Pillow 和 NumPy。

```sh
node benchmark/tests/environment-rotation.mjs "$THREE" "$OUT/three"
mkdir -p "$OUT/$BACKEND"
cp "$OUT/three/poses.txt" "$OUT/$BACKEND/"
"$BIN/nerion_environment_tests" "$BACKEND" "$OUT/$BACKEND"
```

在支持的机器上分别以 `metal`、`gles`、`vulkan`、`d3d12` 作为 `BACKEND`，GLES 可在命令末尾追加 ANGLE 动态库目录。合并四个子目录后运行 `python3 benchmark/tests/check-environment-rotation.py "$OUT"`。默认检查全部四个实时后端。只测本机时，用 `--backends` 明确列出实测后端，报告只覆盖这些设备。性能采样另用 7 帧预热和 100 帧连续旋转，计时到 GPU 完成，排除截图与文件写入。

启用光追时，同一程序还接受 `trace-cpu`、`trace-metal-native`、`trace-metal-compute`、`trace-vulkan-compute`、`trace-vulkan-native`、`trace-directx`、`trace-cuda`。为每个后端创建独立目录并放入同一份 `poses.txt`。GPU 请求要求在指定设备上完成积分。以下命令检查有三个实时后端和四条光追路径的一次采集。

```sh
python3 benchmark/tests/check-environment-rotation.py "$OUT" \
    --backends metal gles vulkan \
    --tracers trace-cpu trace-metal-native trace-metal-compute trace-vulkan-compute
```

默认全景把世界方向编码为 RGB。要加测真实 HDR，请换一个空的 `OUT`，在 Node 命令末尾加 `"$HDR"`、原生采集命令末尾加 `--hdr="$HDR"`、比较命令末尾加 `--hdr`。此时实时渲染用浮点中间缓冲保留暗部。Tracer 定量采集固定为每像素 16 次采样、两次反弹、关闭降噪。需要查看降噪效果时，另外复制姿态文件到预览目录并追加 `--oidn`，程序要求每像素 96 次采样且指定设备成功执行带辅助通道的 OIDN。预览不参与误差统计。

`rotation.json` 逐项记录 24 个姿态、材质检测区、天空、全帧误差和不同像素数。测试覆盖六种欧拉顺序、轴角、四元数、极点、等价重排、独立旋转、强度、模糊和复位。实时路径与 r187 比较整帧及四种材质。Tracer 与 r187 比较天空和镜面朝向，另外在各积分器之间比较整帧。多次反弹和像素采样会改变光追结果，报告单独列出相对 r187 的整帧误差。恢复原姿态时每条路径都必须逐像素还原自己的首帧。

设置环境变量 `NXR_PROFILE_CAPTURE=1` 后用 `three-examples-audit.mjs --jobs 1` 单独采集上述样例。对回放程序添加 `--benchmark` 选项。每组预热 7 帧，统计 100 帧至 GPU 完成的时延，分开测固定相机与沿 X 轴每帧平移 0.001 的相机。PNG 和 PPM 读回在计时区间外。输入冻结，光照贴图在计时前累积，不计加载、烘焙、窗口呈现或 UI 合成。浏览器端通过 WebGL fence 观察完成，含任务队列等待。对照固定和最终移动姿态，两个姿态都通过图像容差再看速度。兼容层的耗时不代表对应原生硬件。

把每端的 `--output` 指向 `$RUNS/metal` 等子目录，并把日志保存为 `$RUNS/metal.log` 等同名文件。运行 `python3 benchmark/tests/three-scene-performance.py "$AUDIT" "$RUNS" --compatibility d3d12` 会生成 `frames.csv`，并在图像或性能未达标时返回非零。仅在 D3D12 通过兼容层执行时使用该参数。判定要求同姿态五方图像通过原有容差，且该端的 P50 和 P95 均达到 3 倍。兼容环境不参与速度判定，不能通过发布门限。

静态探针、聚光灯纹理、随机 UV、次表面散射按当前相机、几何、光源与源纹理预计算部分输入，不使用 Three.js 帧缓冲作为材质。这些结果衡量静帧还原度，不能据此认定具备通用运行时实现或推断实时性能。透明背景的玻璃保留 Nerion 现有处理，仍按原门限计分。

## 逐像素检查

选择「未通过逐像素检查」会定位到每例第一张未通过的帧。只有全部已记录帧的四张后端图与 Three.js 的 RGB8 数据完全相同，且没有近纯色帧时，该例才计入逐像素一致。固定姿态与单次回放同时存在时，两者均参与判定。此结果只涵盖已记录的提交与姿态。

`exact.csv` 按帧记录每个后端的差异像素数。同一位置即使多个后端、多个通道不同，也只计入一次合计差异。差异图 PNG 的调色板索引等于四端相对参考的最大通道差。黑底表示相同，蓝色表示相差 1，黄色表示 2 到 8，红色表示 9 到 255。

给下方生成报告的命令追加 `--require-exact` 可用于持续集成。程序会核对 r187 清单中全部 300 个名称的摘要，在写出报告后对任何未通过项返回非零退出码。`review.csv` 和 `pairs.csv` 中的容差结果仅供定位。

## 画面来源

- 原页截图保留完整页面，独立采集时刻与动画姿态可能不同，不参与像素比较。
- 单次回放使用提交时的相机、几何、材质和灯光。参考来自同一次采集的 Three.js 画布。四个原生程序只读取场景包，按 SHA-256 核对输入。可见的页面界面、离屏依赖、历史帧、多视口、视频和自定义着色程序可能无法还原。
- 固定姿态由独立原生样例产生。优先用它判断对应功能。某个单次提交通过，不能证明完整场景一致。
- 每个记录比较四个后端与 Three.js 及六个后端组合。逐像素相同要求所有 RGB 通道差为零。门限通过允许微小差异。任一图像各通道的极差都不超过 1 时，单独列为近纯色。分析不对输入做对齐、缩放或调色。

## 复测与打包

使用 `three-examples-audit.mjs` 的 `--png` 单独记录原页。以 `--probe-output` 运行单因素实验，以 `--scene-output` 在另一批页面捕获回放输入，二者互斥。用 `three-scene-stream.py` 执行四端批处理。若使用 `--source-cache`，只放置原样例引用的 GLB（按 URL 中的资源 ID 命名）、web-ifc 0.0.77 的 web-ifc-api.js 和 web-ifc.wasm。此选项让本地 IFC 页使用同版单线程解码器。

以下命令在仓库根目录执行。`ROOT` 指向包含原始 matrix.json、scene-audit、diagnostics 和 images 的对照目录。`ROOT/diagnosis` 保存新一轮 pages、audit 和 runs。每个复测子目录按相同格式存放 audit 和 runs，后面的批次覆盖较早的同名记录，选择顺序与误差大小无关。

```sh
python3 benchmark/tests/three-scene-measure.py --root "$ROOT" --site "$THREE" \
    --probe "$PROBE" --shots "$SHOTS" --output "$ROOT/diagnosis/evidence.json"
python3 benchmark/tests/three-scene-review.py "$ROOT/diagnosis" \
    --rerun retry --rerun extended --rerun ibl --rerun remote --rerun pointer --rerun sky \
    --rerun radiance --rerun physical --rerun codec --rerun matcap --rerun energy --compare-run energy \
    --rerun raster-control --rerun raster-diffuse --compare-run raster-diffuse \
    --rerun coverage-control --rerun coverage-diffuse --compare-run coverage-diffuse \
    --rerun backgrounds-control --rerun backgrounds-next --compare-run backgrounds-next \
    --rerun samples-control --rerun samples-lines --compare-run samples-lines \
    --rerun depth-control --rerun depth-reversed --compare-run depth-reversed \
    --rerun review-original --rerun review-first --rerun review-second --rerun review-third \
    --rerun review-fourth --rerun review-fifth --rerun review-sixth --rerun review-seventh \
    --focus benchmark/tests/three-scene-focus.tsv --poses poses-samples
python3 benchmark/tests/three-scene-archive.py "$ROOT/diagnosis"
```

使用 `--compare-run` 时，指定批次的每条记录必须与前一次有效回放的场景包 SHA-256 和浏览器 PNG 字节完全一致。可指定多组，后续重新采集会替换同名的早期对照。选择「同输入复测」可以查看四端修改前后的误差，`same-input.csv` 还列出六组端间对照。表中数值通过只检查误差，近纯色仍单独标记。白炉测试需要结合物体数量、参考颜色和误差一起判断。

`--poses poses-samples` 从 `diagnosis/poses-samples/样例名/frame-帧号-后端.png` 读取重新渲染的原生姿态，保留 `images/strict` 的原始 Three.js 参考图。目录内每例必须提供原始帧号的全部四端图像。未提供更新目录的样例沿用历史记录。

## 光栅化和深度回归

NXR4 光栅标志的最低位表示画布多重采样，第二位表示渲染后相机和设备实际采用反向深度。旧包默认使用普通深度。重新采集时，`webgl_reversed_depth_buffer` 的三块画布共用场景。当前回放只比较采集到的一块画布，不能由此推断另外两块画布或整页通过。

`samples-control` 和 `samples-lines` 比较同一批输入的采样、颜色合并及单采样线条边界。`depth-control` 和 `depth-reversed` 使用包含深度约定的新包，单独比较普通投影和反向投影。后者覆盖同名记录，统计时不会将同一场景计入两次。

运行 `render_tests --backend=metal --depth-functions` 检查远处遮挡、实例化和前后切换深度约定。使用 `--hdr-msaa-coverage --output=coverage.ppm` 比较私有画布和保留视图的采样覆盖。替换后端名即可运行其他实现，使用动态 ANGLE 时附加 `--angle-dir`。

`samples-inputs.zip` 保存本轮 42 份最终采用的场景数据和输入摘要，不包含参考图。将压缩包解到独立目录后运行以下命令，可避开随机数和动画采集时刻变化，复现相同输入。按 `inputs.json` 的 `run` 字段从对应批次的 `audit/reference` 读取参考图。

```sh
"$RUNNER" --backend="$BACKEND" --input="$INPUTS/scenes" --list="$INPUTS/list.txt" --output="$OUT"
```

原生细虚线回放将连续的 `lineDistance` 写入纹理坐标，按 `scale / (dashSize + gapSize)` 计算周期。对无贴图的不透明线条，使用最近邻重复采样的透明度遮罩。仅支持不超过 1024 个纹素即可精确表达的占空比。未覆盖的材质组合会标为 `unsupported dash pattern`。

## 环境贴图回归

NXR4 在旧版回放格式上增加了独立的物理材质参数、纹理索引和原始压缩资源。回放器仍能读取 NXR2 和 NXR3。采集时保留 PMREM 的原始光照来源，立方体 HDR 贴图会转换为全景图，预过滤 KTX2 则直接保留各级数据。纹理解码和着色均由原生程序执行。

在批处理清理场景包前，可用 `webgl_materials_envmaps_fasthdr` 检查不同立方体和异常文件。将 `RUNNER` 设为当前平台的回放程序，`BACKEND` 设为 `metal`、`gles`、`vulkan` 或 `d3d12`。动态加载 ANGLE 时追加 `--angle "$ANGLE"`。

```sh
python3 benchmark/tests/three-scene-pmrem.py \
    "$SCENES/webgl_materials_envmaps_fasthdr.nxr" "$THREE/examples/textures/pmrem" \
    "$RUNNER" --backend "$BACKEND"
```

测试先传入损坏文件，再依次渲染每份原始贴图，最后重新加载第一份。要求异常文件逐个报错、不同贴图的帧互不相同、首尾帧逐字节相同。该检查验证资源替换和错误恢复，只有原始场景参与浏览器像素评分。

旧版单因素实验的基准是旧回放的 Metal 输出。只有误差下降超过 0.05、重复和还原漂移的四倍、旧新参考差的两倍时，才标记为测得单因素影响。该标记无法排除其他共同因素。新旧参考本身不同时，不能直接把差值归因于代码变动。程序天空只模拟晴空，立方体背景经全景重采样。D3D12 在本次测试中通过 Wine 转译，仍需 Windows 原生验证。
