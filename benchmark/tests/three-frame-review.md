# Nerion 实时渲染逐帧复核

这套流程分开测浏览器导出的官方场景和 Nerion 原生加载的固定帧。同一份导出数据可以复制到不同系统。每台机器只运行已经启用的后端，报告按实际选择生成列。保留每一轮的输出目录，避免下一次采集覆盖准备复核的图。

## 准备

以下命令在本目录执行。准备完整的 Three.js r187 目录，包含 build、examples、examples/models 和示例资源。使用本仓库的 `render_tests` 与 `nerion_scene_replay`，以及 Node.js、Playwright、Chrome、Python、NumPy 和 Pillow。浏览器可执行文件和 Playwright 模块位置可分别通过 `NXR_CHROMIUM`、`NXR_PLAYWRIGHT_MODULE` 指定。浏览器的 `NXR_REFERENCE_ANGLE` 与原生 Nerion 的后端独立。

## 共用输入

```sh
node three-examples-audit.mjs --site THREE_ROOT --output audit --scene-output audit/scenes --png --nerion-scope --jobs 3 --timeout 12000
python three-frame-fixtures.py --three THREE_ROOT --work fixed --backends reference
```

`--nerion-scope` 在打开页面前跳过 r187 清单里的 XR、Video、摄像头和 Canvas 示例。普通 WebGL、WebGPU 的展示画布仍在范围内。添加 `--resume --retry-failed` 可以重试未能导出场景的示例。重试后需要重新回放变化的场景。

跨机器复用时，保留 audit 下的 examples.json、scenes、reference、frames，和 fixed 下的 reference、fixtures.json。原生模型测试还需要相同版本的模型资源。官方场景回放会校验每个场景输入的 SHA-256。修改输入后不能沿用原来的测量结果。

## 按平台回放

把命令里的路径占位符替换成实际位置。示例用单任务依次运行，减少多进程争抢 GPU 造成的设备丢失。

### Windows

```sh
python three-scene-batch.py --report audit/examples.json --scenes audit/scenes --work audit --runner BIN/nerion_scene_replay.exe --windows BIN/nerion_scene_replay.exe --angle ANGLE_DIR --backends gles d3d12 vulkan --jobs 1 --timeout 480
python three-frame-fixtures.py --three THREE_ROOT --runner BIN/render_tests.exe --angle ANGLE_DIR --work fixed --backends gles d3d12 vulkan --jobs 1
python three-frame-review.py --work audit --fixtures fixed --output review-win --platform Windows --backends gles d3d12 vulkan --gles-label "ANGLE / D3D11"
```

`--gles-label` 只标识实际测得的驱动。请使用运行日志中的名称。ANGLE 目录应包含同一版本的 libEGL.dll 与 libGLESv2.dll。原生 Vulkan 与 ANGLE 转译到 Vulkan 是两条不同路径。

### macOS

```sh
python three-scene-batch.py --report audit/examples.json --scenes audit/scenes --work audit --runner BIN/nerion_scene_replay --backends metal --jobs 1
python three-frame-fixtures.py --three THREE_ROOT --runner BIN/render_tests --work fixed --backends metal
python three-frame-review.py --work audit --fixtures fixed --output review-mac --platform macOS --backends metal
```

### Linux 和其他设备

Linux 使用对应构建的 `vulkan`、`gles`，可以只选一个。没有 ANGLE 目录时省略 `--angle`。移动端和嵌入式设备需要平台原生的测试宿主。可将原始 RGB 帧回传到桌面，按相同目录和文件名放置 PPM、results.json 和 inputs.json 后再生成报告。未运行的后端不应填入成功状态。桌面命令不会自动部署到移动设备。

## 复核

直接打开生成目录内的 index.html。保留同级 three、gles、d3d12、vulkan 或 metal 和 browser 目录。每个 PNG 可单独查看。按左右键切换同一个筛选结果中的相邻帧，使用下拉框选择滑动对照、差值和状态筛选所依据的后端。

- 浏览器截图和同步参考帧分开保存。评分使用同步参考帧，整页截图用于了解原示例。
- 原生固定帧包含 RobotExpressive 同一行走姿态下 Angry 权重变化、Michelle 骨骼采样、FBX 动画、动画混合、Draco 与 Meshopt 的关节和 Morph，以及不同材质和光照条件。
- 查看 metrics.csv 可获得原始分辨率下的 RGB 平均绝对误差、最大通道误差、超过 8 的像素百分比。results.json 还记录导出降级和失败原因。skipped.json 记录跳过项。
- 批次出现错误会以非零状态退出。报告仍可生成，验证失败的诊断图会保留失败标识，纯色图不算通过。静态场景包中的烘焙姿态不能验证实时动画求值。
