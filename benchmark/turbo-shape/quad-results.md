# 四边形重建与固定布线保形回归

测试平台为 Apple M4、macOS arm64，C++20 Release。接口与限制见[内核说明](../../components/turbo-shape/tris/quadrangulation.md)。三种外部实现只作为独立对照程序运行。原始数据中的距离均除以输入包围盒对角线，下文换算为百分比。

## 本轮保形校正与周期网格

新增的[实测结果和复现方式](quad-shape-results.md)记录了最新的 5,000 面龙、240 个同输入对照、90 个截面扰动模型以及 480 次固定布线测试。下方各节保留前一轮数据，便于按照同一输入和相同的测量口径回查。

## 同一套布线能改善多少形状

用 [quad-organic.py](quad-organic.py) 生成 240 个闭合三角网格。八类形状分别为纺锤、束腰、多瓣、弯曲体、波纹、盘管、三叶结和互锁环。前 120 个样本截面顶点数固定，后 120 个样本允许相邻截面顶点数不等。高精度原始三角网格全程作为目标。先生成布局，再单独调用 [TrisQuad::Refit](../../components/turbo-shape/tris/quad.cc)，禁止修改面索引、角点顺序和顶点数量。

[逐例数据](quad-refit.csv) 包含两组各 240 行。每行记录输入、布局和结果的 SHA-256。重新载入导出的 OBJ，由 [quad-evaluate](quad-evaluate.cc) 复测。校验程序逐项核对全部面索引，另核对实际文件中的面环。

- **AutoRemesher 布局**中，223 份满足输入条件，215 份的两个方向峰值和均方根误差同时下降，8 份保留原布局。其余 17 份中，13 份含非四边面，2 份角点质量不足，1 份拓扑或接触检查失败，1 份参考程序输出空文件。17 份都没有发布。没有通过修改原始拓扑来凑合格数。
- 对这 223 份有效布局，双向峰值中位数从 **0.8824% 降至 0.4920%**，面积加权 RMS 中位数从 **0.2356% 降至 0.1269%**，平均边链长度的中位数保持 **37.65**，弯折 RMS 中位数从 **5.90° 降至 5.51°**。面积变异系数中位数从 0.227 降至 0.203，角度 RMS 从 6.69° 降至 6.13°，最小角点雅可比值中位数从 0.771 升至 0.813。最差原始峰值出现在 `000126-trefoil.obj`，从 4.1314% 降至 0.4514%。拟合后最大的残余峰值出现在 `000178-lobes.obj`，由 2.1481% 降至 1.7099%。
- **TS 自身布局**的 240 份均可返回，24 份峰值和 RMS 同时改善，其余 216 份维持原样。全部边链长度不变。1 份的绝对相对体积误差增加了 0.0000006345，仍处于单精度补偿阈值内。
- 开发中仅判断峰值时，TS 自身布局有 14 例 RMS 上升。在只检查峰值、RMS 和弯折的阶段，参考布局中另有 105 例面积均匀度下降。沿曲面切向重新分配顶点并加入逐项验收后，两组已返回的 463 份均未出现任一方向峰值、RMS、弯折、边长或面积离散度、角度误差、最差边长比及最小雅可比值的回退。该结论仅覆盖上述样本。体积以各闭合壳体分别验收，CSV 的 `volume` 与 `volume_after` 为整件有符号体积相对变化。

## 独立重建的布线仍有差距

同样的 240 个输入，TS 上限 640 面，扫描容差 0.16 个模型单位，关闭自动硬边锁。旧版在规则组通过 113/120，在不等分组通过 98/120。新版均通过 120/120。两版都返回的 211 个模型中，峰值中位数从 0.6214% 降至 0.4347%，平均边链长度中位数从 6.21 提到 19.57。86 个样本的链变长，其他持平。33 个样本的 RMS 上升，37 个样本弯折增加。这里比较的是两版独立重建，允许改变连接关系。

[同密度比较](quad-pairs.csv)仅统计双方通过检查且最终面数差在 TS 面数 10% 以内的模型。与 [AutoRemesher](https://github.com/huxingyi/autoremesher/tree/1068b15b6297fe530ff4f86a403e1b1365be322e) 可比的 202 组里，TS 有 184 组峰值较小、201 组 RMS 较小，但只有 16 组平均连续边链更长。TS 和参考实现对应边链中位数分别为 19.57 和 37.65，面积变异系数分别为 0.251 和 0.232。与 [Instant Meshes](https://github.com/wjakob/instant-meshes) 可比 139 组，与 [QuadriFlow](https://github.com/hjwdzh/QuadriFlow/tree/810b7a0967c35b0dc85b4464e3835e26a756c967) 可比 187 组。

[全体对照](quad-references.csv)共 624 项，包含同一输入的不同模式、超时和无法送测的输入。共取得 431 个不同的输入文件哈希。TS 返回 544 个合格结果，72 项在导出三角输入前失败，8 项转换拒绝。三方同场、同密度、每个指标都不差且各有严格改进的用例为 **0**。其他工具输出无效、缺失或密度不匹配均不能记作 TS 胜出。`win` 在参考工具行表示 TS 对该工具的单独胜出，在 TS 行表示同时胜过三者。公开网格包括 [common-3d-test-models](https://github.com/alecjacobson/common-3d-test-models) 和 [libigl-tutorial-data](https://github.com/libigl/libigl-tutorial-data)。

## 龙模型，目标 5,000 面

使用 [Khronos DragonAttenuation](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/DragonAttenuation) 中的龙。原始 GLB 共 91,216 个三角形。焊合接缝后发现反向重复面和自交，统一使用独立清理副本 90,860 个三角形。四个程序读入同一份 OBJ，SHA-256 为 `14c787d4290b8f895872ef80a5647f114b5c2261a43b645655473971f25f3a08`。本组关闭硬边锁，扫描容差 0.4。

[龙模型各阶段](quad-dragon.csv)同时记录成功与失败的候选，带有 `diagnostic_invalid` 的行仅用于定位损失。TS 最终得到 5,000 个纯四边面，水密且无检出自交。前后峰值从 0.7306% 降至 0.6612%，RMS 从 0.09036% 降至 0.08878%，平均连续边链从 5.27 提到 5.61，弯折从 16.64° 降至 12.14°，短链占边比例从 14.34% 降至 12.43%。代价是边长变异系数从 0.341 增至 0.368，面积变异系数从 0.541 增至 0.587。在本次关闭硬边锁的设置下，约 95.75% 的锐边采样长度未通过严格的边线匹配，不能据此声称硬边完全保留。Blender 5.1.2 复查了 5,000 个顶点、10,000 条边和 5,000 个面。

- AutoRemesher 的各向同性重采样阶段得到 54,626 个三角形，峰值 0.3553%，检查到 28 组接触。最后输出 4,939 个面，含 4,887 个四边面、46 个五边面、6 个三角面，闭合检查失败。峰值 7.8548%，平均边链长 9.08，弯折 8.48°。在隔离实验中仅用内部坐标求解器拟合这套连接，面索引完全不变，峰值降至 1.0784%，RMS 从 0.3171% 降至 0.1028%，弯折增至 9.40°。拓扑仍不合法，公开接口拒绝此网格。用同一接口拟合 TS 的合格龙网格时，未找到满足全部布线约束的更优位置，原样保留。
- Instant Meshes 得到 4,886 个面，峰值 2.9566%，存在 4 组自交。QuadriFlow 得到 4,822 个面，峰值 10.2169%，存在 2 组自交。这些样本均不计入有效的同密度胜负统计。
- 龙的粗网格有 2,340 个三角形，其中 1,010 对成功配对，320 个未配对三角形需要过渡网格。仅把轴场迭代从 8 轮提到 64 轮，平均链长为 5.74，峰值为 0.6714%。仅将对齐项权重乘 4，平均链长为 6.09，峰值为 0.7037%。消除方向奇异点后的独立候选平均链长 5.03，峰值 0.8697%。最终比较淘汰该候选，打开 `simplify_singularities_` 后与原先 5,000 面版本逐字节一致。当前未完整实现全局整数 UV 求解和沿整数等值线追踪网格。

## 其他压力测试和测量口径

- [生成回归](quad-distributions.csv)的两组种子分别跑手动和自动模式，共 400,000 次转换，失败 0。每组额外抽取 629 件做独立 Doctor 检查。该轮覆盖默认转换路径，不能外推为 400,000 次固定布线拟合。
- [大网格](quad-pressure.csv)含 192 个样本，输入 103,680 至 2,117,412 个三角形，总计 29,847,484 个三角形，4 个超过百万面。192 件均通过 Doctor，最大采样偏差为 0.191187%。[旧内核对照](quad-comparison.csv)中 Layer3D 返回 452/480 件，377 件超出指定上限。TS 手动模式 480/480 通过且均未超限。[公开测试](quad-public.csv)另列开口、自交和预算不足的拒绝记录。
- 双向距离每个三角形取三个顶点、三个边中点和重心，合成 RMS 时按三角形面积加权，两方向权重各半。采样峰值不能证明连续 Hausdorff 上界。仅在顶点为四价且周围都是四边面时沿对边延伸，[边链统计](quad-traces.h)包含闭环。短链占比按长度不超过两条边的开放链所占边数计算。弯折取四价点两侧扇区角度差的一半，再计算 RMS。
- 参考程序首次使用相同请求数，随后按实测面数校准，按面数最接近选择。锐边评估从 60° 开始，每条边取三个样本，容许距离为对角线的 0.1%，角度为 15°。工具间进程启动、并发负载和内部线程数不同，耗时仅用于排查异常，不能据此报告加速比。

## 构建和检查

- 最终独立构建的并行版和串行版均通过 57/57 项。两次套件耗时分别为 23.633 秒和 22.759 秒，使用 8 个并发测试进程。开发期间曾分别出现倒角回归和镜像精细倒角失败，后者在当时的二进制文件上可以复现。最终两种模式均通过这两项，未单独确定之前失败的根因。
- 每种模式用 macOS `leaks --atExit` 检查四边面单测、480 件自动模式、龙模型、互锁环和固定布局三叶结，10 个进程均报告零泄漏。两种模式的龙、互锁环及三叶结输出 OBJ 逐字节一致。对龙启用额外方向场候选时，带检测的并行版单次耗时由 4.764 秒增至 6.050 秒。额外计算未改变最终输出，因而默认关闭。该数据不代表稳定帧率。
- [重放脚本](quad-refit-check.py)中，223 份有效外部布局的固定布线拟合耗时中位数为 63.59 毫秒，240 份 TS 自身布局为 62.06 毫秒。计时包括转换接口内的验收，排除文件加载、写出和独立复查，测试期间存在其他编译任务。
- 本次在 1,085 个 C++ 源文件和头文件上运行路径、文件头、保护宏和 clang-format 检查。检查通过不代表实现已达到全部功能覆盖。

## 复现

在仓库根目录执行。常规回归包含开口与交叉输入拒绝、精确角点、回退、曲面拟合、UV 接缝、交替对角线接触、过小预算和轮廓回归。独立临时构建结束时会自动清理。

```sh
set -e
for mode in n y
do
  python3 benchmark/run-clean.py -y -m release --turbo_shape_only=y \
    --turbo_shape_threads="$mode" --turbo_shape_tests=y \
    --turbo_shape_benchmarks=y -- xmake test -j 8
done
```

将证据包解压到一个新目录，令环境变量 `EVIDENCE` 指向含有 `cases` 的目录。包中包含生成用例的三角输入、TS 布局和参考布局。重放 480 个布局无需第三方重建程序，需 Python 3.11 或以上版本。使用新的输出路径以避免覆盖结果。

```sh
python3 benchmark/run-clean.py -y -m release --turbo_shape_only=y \
  --turbo_shape_threads=y --turbo_shape_tests=y --turbo_shape_benchmarks=y -- bash -ec '
    xmake build ts-quad-refit
    xmake build ts-quad-evaluate
    bin="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    python3 benchmark/turbo-shape/quad-refit-check.py --corpus "$EVIDENCE/cases" \
      --refit "$bin/ts-quad-refit" --evaluate "$bin/ts-quad-evaluate" \
      --report "$EVIDENCE/replayed.csv"
  '
```

[独立重建脚本](quad-compare.py)需要四个生成命令和同一个评测命令。可用 `quad-organic.py folder --count 120` 生成第一组，另用 `quad-organic.py folder --first 120 --count 120 --uneven` 生成第二组。两个脚本均拒绝覆盖文件。外部 AutoRemesher 驱动接收输入 OBJ、输出 OBJ 和请求数，使用 Organic 模式、两倍请求数作为重采样三角目标、缩放 1、梯度自适应 1、各向异性 1 和锐边角 90°。Instant Meshes 和 QuadriFlow 使用脚本内的命令行。缺少参考结果或未证明三方全面胜出时，脚本返回非零并保留 CSV。

```sh
python3 benchmark/turbo-shape/quad-compare.py \
  --sample "$bin/ts-quad-sample" --evaluate "$bin/ts-quad-evaluate" \
  --instant "$IM" --quadriflow "$QF" --autoremesher "$AR" \
  --model "$file" --budget 640 --scan .16 --attempts 3 --timeout 25 --report "$report"
```

压力测试可在同样的临时构建内运行。大模型生成器按顺序释放每个结果，避免同时驻留所有模型。

```sh
xmake build ts-quad-stress
xmake build ts-quad-pressure
bin="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
for seed in 20261218 390271
do
  "$bin/ts-quad-stress" 100000 "$seed"
  "$bin/ts-quad-stress" 100000 "$seed" auto
done
"$bin/ts-quad-pressure" 192 0 724933
```
