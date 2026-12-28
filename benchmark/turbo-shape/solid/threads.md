# 螺纹选型与刀具截面

参考 [SolidCore 的螺纹目录](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-threads/src/threads/catalogue.rs) 和同一版本的 `tap_drills.rs`、`custom.rs` 及各系列的尺寸规则。在本地 NVIDIA USD BRep v1.0.1 的 SMLib 中没有找到同一目录接口。这些结果只计入 SolidCore 对照。

## 输入与比较

[参考程序](thread-reference.rs)调用原版 Rust 接口。[本地程序](../solid-thread-compare.cc)只链接 C++ 内核。[比较脚本](threads.py)按顺序比较字符串，将浮点结果还原为 binary64 并逐位比较，区分正负零。测试端也关闭了浮点乘加收缩，避免在计算同一个采样半径时就产生差异。[记录](results/release/threads.json)保存输入和期望输出的联合摘要。

| 查询 | 输入规模 | 检查内容 |
| --- | ---: | --- |
| 规格目录 | 31 个系列、2,204 条规格 | 名称、分组、最大直径、顺序、反查、内外配合、等级与左旋后缀 |
| 直径选型 | 5,152 次 `Fit`、4,408 次 `Fits` | 内外侧、公称与底孔两种规则、超界、跨系列和等距顺序 |
| 标准截面 | 4,468 次基础查询、15,295 次显式极限尺寸查询 | 含 R、Rc、Rp，区分锥管量规长度与牙底直径。19,639 次得到截面，124 次原版和本地均拒绝 |
| 自定义牙型 | 24,000 组 | 六种牙型。14,950 个名称获接受，其中 14,691 个能生成截面。其余分别在命名或几何检查时拒绝 |
| 攻丝底孔 | 17,184 次 | 候选顺序、直径、表来源、默认选项、无等级范围、牙高百分比和预计孔径。15 次拒绝，均为小尺寸自定义输入 |

截面与径向范围共比较 1,030,666 个浮点字段，底孔共比较 106,900 个数值字段。对 34,330 个有效截面另查四点互异、正半径、正向面积、内外牙方向、有效深度和牙顶直径。这里的截面是半径与轴向坐标构成的二维多边形。尚未验证螺旋扫掠、实体切削、水密性或自交。

## 分级公差

`Grades` 按原目录顺序给出等级与内外侧。`LimitsFor` 返回标准原生尺寸，`Millimetres()` 提供刀具使用的未舍入毫米值，`Published()` 给出底孔所需的手册毫米值。仍可显式提供上下限。只有量规数据的锥管不提供直径极限。

[分级比较脚本](thread-classes.py)在串行、TBB 和 ASan/UBSan 三个构建上分别回放同一版本 Rust 参考程序导出的数据。[对照记录](results/release/thread-classes.json)包含参考数据摘要。共核对 2,234 个名称的等级顺序，另有 10,039 组读写，包括多线、左旋、大小写敏感的等级、英制特殊规格和非法输入。

| 等级查询 | 次数 | 返回尺寸极限 | 生成刀具 | 返回底孔范围 | 逐位相同的数值字段 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 目录等级 | 15,397 | 15,295 | 15,295 | 6,005 | 290,911 |
| 扩展组合 | 84,910 | 68,162 | 67,511 | 27,225 | 1,342,718 |
| 合计 | 100,307 | 83,457 | 82,806 | 33,230 | 1,633,629 |

扩展组合包括交换内外侧、未知等级、组合公差及目录外规格。缺值按参考程序的约定比较，数值字段数包含缺值标记。尺寸有效并不保证能生成刀具，扩展组中有 651 次两边都只给出尺寸而没有刀具。三个构建的返回状态和数值均一致，ASan/UBSan 未报告错误。macOS `leaks` 单独检查串行版的 100,307 次查询，进程退出时报告 0 字节泄漏。

[分级计时](results/release/thread-classes-time.json)从目录每隔 19 条取一组，共 811 组。每组查极限尺寸、底孔范围、牙顶直径和刀具。三轮中位数为 Rust 528.316 ms、C++ 串行 10.333 ms。两端均包含进程启动、规格解析和文本输入输出，逐轮复核答案。C++ 在同组内复用解析结果，原版按入口处理标注。约 51.1 倍只适用于这组批量调用。

## 对齐范围

- `Find` 和 `WriteSize` 已覆盖目录与上述抽样标注，别名、完整来源信息、错误分类和钻头表的印刷版次、分数字符串与逐格来源仍待补齐。29 个接口均按部分实现登记。
- 目录和钻头表以常量编译。导出器只用于维护标准数据。内核运行时不读取 Rust 文件或依赖其他仓库。配合查询首次构造尺寸索引，后续查询复用只读数据。线程开关不改变选型次序。

## 选型耗时

[计时记录](results/release/threads-time.json)取同机 macOS arm64 Release 的三轮中位数。每轮重新启动进程，包含读取文本、初始化、选型和输出，并逐行核对答案。批量每隔 13 组取一条输入。单次只做 M8 内螺纹公称直径 8 mm 的 `Fit` 与 `Fits`。

| 数据集 | SolidCore Rust | C++ 串行 |
| --- | ---: | ---: |
| M8 单次冷启动 | 12.940 ms | 4.002 ms |
| 397 组批量 | 4,258.098 ms | 6.248 ms |

Rust 参考入口每次选型都生成候选并计算尺寸。本地索引复用基本尺寸与底孔计算结果。批量查询约 681.5 倍的差距受目录规模、命中分布和索引复用影响。冷启动仅约 3.23 倍。两组都包含进程启动开销，不能用于推断实体造型或内核整体性能。

串行和 TBB 构建均通过回放，螺纹模块本身没有强制启动线程。另用 ASan/UBSan 回放同一输入，未报告错误。macOS `leaks` 在 5,152 条配合查询进程退出时报告 0 字节泄漏。

## 复现

按照[构建步骤](README.md#复现)准备串行、TBB 和 Rust 程序。存档的第三个程序额外使用 ASan 与 UBSan 编译。可用第二个 `--replay` 加入对应路径。

```sh
python3 "$SUITE/thread-tables.py" "$OUT/thread-reference" "$OUT/catalogue.inc"
cmp "$OUT/catalogue.inc" components/turbo-shape/solid/threads/catalogue.inc
cmp "$OUT/stock.inc" components/turbo-shape/solid/threads/stock.inc
python3 "$SUITE/threads.py" --native "$OUT/threads-serial" --rust "$OUT/thread-reference" \
    --replay "$OUT/threads-tbb" --out "$OUT/threads.json" --timings "$OUT/threads-time.json"
python3 "$SUITE/thread-classes.py" --native "$OUT/threads-serial" --rust "$OUT/thread-reference" \
    --replay "$OUT/threads-tbb" --out "$OUT/thread-classes.json" --timings "$OUT/thread-classes-time.json"
```
