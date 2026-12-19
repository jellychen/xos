"""Build a single sortable Surface comparison and a spreadsheet-friendly CSV."""

import argparse
from collections import Counter, defaultdict
import csv
import html
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
ARCHIVE = HERE / "surface-operator-report"


def rows(folder, name):
    """Index a validated report without relying on row order."""
    with (folder / name).open() as stream:
        return {row["entry"]: row for row in csv.DictReader(stream)}


def measurements(folder):
    """Bind each overload to its own signature, batch size and measurement scope."""
    with (folder / "before-after.csv").open() as stream:
        differences = {(r["case"], r["entry"]): r for r in csv.DictReader(stream)}
    if len(differences) != 223:
        raise ValueError("Expected 204 small and 19 large measurements")
    for case, name in (("small", "comparison.csv"), ("large", "large.csv")):
        first = rows(ARCHIVE / "local-topology", name)
        previous = rows(ARCHIVE / "layer3d", name)
        for entry, row in rows(folder, name).items():
            diff = differences.pop((case, entry))
            reference = first[entry]
            if (reference["batch"] != row["batch"] or
                    reference["current_signature"] != row["current_signature"] or
                    diff["serial_ns"] != row["serial_median_ns"] or
                    diff["parallel_ns"] != row["parallel_median_ns"]):
                raise ValueError(f"Stale comparison for {entry}")
            scope = "小模型" if case == "small" else "102,400 面"
            kind = "公开" if row["public"] == "1" else "补充"
            yield [scope, kind, entry, row["batch"], row["samples_per_build"],
                   row["layer3d_median_ns"], diff["before_ns"],
                   reference["serial_median_ns"], row["serial_median_ns"],
                   diff["serial_vs_layer3d_pct"], row["parallel_median_ns"],
                   diff["parallel_vs_layer3d_pct"], row["serial_result"], row["parallel_result"],
                   row["check"], row["layer3d_p95_ns"], previous[entry]["serial_p95_ns"],
                   reference["serial_p95_ns"], row["serial_p95_ns"], row["parallel_p95_ns"],
                   row["current_signature"], row["legacy_signature"]]
    if differences:
        raise ValueError("Unmatched measurements")


COLUMNS = ("模型", "类型", "入口", "每批调用", "每版样本", "Layer3D P50 ns",
           "修复前串行 P50 ns", "去整网检查后串行 P50 ns", "当前串行 P50 ns",
           "当前串行较旧版变化 %", "当前并行 P50 ns", "当前并行较旧版变化 %",
           "串行判断", "并行判断", "结果核对", "Layer3D P95 ns", "修复前串行 P95 ns",
           "去整网检查后串行 P95 ns", "当前串行 P95 ns", "当前并行 P95 ns",
           "当前声明", "旧版声明")


def cell(value, kind=""):
    """Use numeric sort keys even when a human-readable value includes a unit."""
    if kind and value:
        number = float(value)
        text = f"{number / 1000:,.4f}" if kind == "time" else f"{number:+,.1f}%"
        if kind == "time" and number == 0:
            text = "低于分辨率"
        return f'<td data-value="{number}">{text}</td>'
    return f"<td>{html.escape(value) or '—'}</td>"


def page(data):
    """Keep every measurement readable even when the viewer disables JavaScript."""
    body = []
    for r in data:
        state = {"较快": "fast", "较慢": "slow"}.get(r[12], "")
        attrs = f'data-scope="{r[0]}" data-type="{r[1]}" data-result="{r[12]}"'
        cells = [cell(r[0]), f'<td title="{html.escape(r[20])}">{html.escape(r[2])}</td>']
        cells.extend(cell(r[i], "pct" if i in (9, 11) else "time")
                     for i in (5, 6, 7, 8, 9, 10, 11))
        cells.extend([f'<td class="{state}">{r[12]}</td>', cell(r[14])])
        cells.extend(cell(r[i], "time") for i in (15, 18, 19))
        body.append(f"<tr {attrs}>" + "".join(cells) + "</tr>")
    template = (HERE / "surface-operator-table.html").read_text()
    return template.replace("<!-- measurements -->", "\n".join(body))


def listing(data):
    """Make all phase timings and P95s readable without a spreadsheet or script execution."""
    groups = defaultdict(list)
    families = {"FaceOps": "面", "EdgeOps": "边", "VertexOps": "顶点", "DeformationOps": "变形",
                "StatisticsOps": "统计", "UVOps": "UV", "ParameterizationOps": "参数化",
                "MiscOps": "其他", "Chamfer": "倒角"}
    for row in data:
        if row[0] == "102,400 面":
            name = "102,400 面"
        elif row[1] == "公开":
            code = row[2].split(".")[0].split("::")[0]
            name = "公开算子 · " + families.get(code, code)
        elif "Context." in row[2]:
            name = "交互上下文"
        else:
            name = "其他补充入口"
        groups[name].append(row)
    labels = ("较快", "相近", "较慢", "波动", "计时过短", "结果有差异", "无基线")
    ordered = ["102,400 面", "交互上下文",
               *sorted(k for k in groups if k.startswith("公开算子")), "其他补充入口"]
    lines = [
        "# Surface 全部算子耗时",
        "",
        "[筛选与排序](all.html) · [CSV](all.csv) · [全部耗时增加项](regressions.md) · [稳定较慢项](slower.md) · [环长与访问方向](ring.md) · [大网格独立复测](repeat.md) · "
        "[创建到第一次位移](offsets.md) · [大网格连续拖动](context.md) · [内存和镜像](cost.md) · "
        "[镜像效果](mirror-effects.md) · [保存和回滚性能](history-cost.md) · [逐步恢复](history-stress.md) · [测量方法](README.md)",
        "",
        "所有耗时单位为微秒。每格依次列出 P50 和 P95。小模型每版实测 492 批，"
        "大网格 18 批。多次调用合并计时的入口，以每批平均耗时统计分位数。"
        "小模型的工具初始化和首次位移分开计时，大网格挤出和内插含第一次位移。",
        "",
        "## 按组对比串行版和 Layer3D",
        "",
        "| 分组 | 数量 | " + " | ".join(labels) + " |",
        "| --- | ---: | " + " | ".join("---:" for _ in labels) + " |",
    ]
    for i, group in enumerate(ordered):
        counts = Counter(row[12] for row in groups[group])
        if counts.keys() - set(labels):
            raise ValueError(f"Unknown timing conclusion {counts}")
        cells = [f"[{group}](#group-{i})", str(len(groups[group]))]
        lines.append("| " + " | ".join(cells + [str(counts[k]) for k in labels]) + " |")
    lines.extend(["", "超过 5% 的差距还需至少 80% 的轮次同方向才判快慢。"
                  "结果不一致、缺少实现或未越过计时分辨率的记录不作提速依据。"
                  "并行开关的效果见各表的并行列。", ""])

    def elapsed(value):
        return f"{float(value) / 1000:,.5f}" if float(value) > 0 else "低于分辨率"

    def pair(row, median, upper):
        return f"{elapsed(row[median])} / {elapsed(row[upper])}" if row[median] else "—"

    for i, group in enumerate(ordered):
        lines.extend([f'<a id="group-{i}"></a>', "", f"## {group}", "",
                      "| 入口 | Layer3D | 当前串行 | 当前并行 | 串行判断 | 并行判断 | 结果核对 |",
                      "| --- | ---: | ---: | ---: | --- | --- | --- |"])
        for r in groups[group]:
            cells = [f"`{r[2]}`", pair(r, 5, 15), pair(r, 8, 18), pair(r, 10, 19),
                     r[12], r[13], r[14]]
            lines.append("| " + " | ".join(cells) + " |")
        lines.append("")
    return "\n".join(lines)


def regressions(folder, data):
    """List every positive P50 delta and all tail increases, including unstable samples."""
    delta = runpy.run_path(str(HERE / "surface-operator-delta.py"))
    lines = [
        "# 相对 Layer3D 耗时增加的全部项目", "",
        "[全部 223 行](all.html) · [原始表](all.csv) · [稳定较慢项](slower.md) · "
        "[十万面复测](repeat.md) · [环切专项](ring.md) · [方法](README.md)", "",
        "只比较结果核对通过、双方计时可分辨的入口。串行均关闭并行开关，另列开启开关的结果。"
        "耗时变化按当前 / 原版 − 1 计算。增加超过 5% 且至少 80% 轮次同方向标为较慢，"
        "相近和波动保留实数。不同模型和重复测量分开列出，不能相加作为算子总数。", "",
        "## 102,400 面独立复测", "",
        "每版每入口 42 次。下表列出所有串行中位数增加的项目，单位为微秒。", "",
        "| 入口 | 原版 P50 | 当前 P50 | 增加 | 原版 P95 | 当前 P95 | 判断 |",
        "| --- | ---: | ---: | ---: | ---: | ---: | --- |",
    ]
    repeated = list(delta["repeat_measurements"](folder))
    for name, old, new, verdict in sorted(repeated, key=lambda x: x[2]["median"] / x[1]["median"]
                                           if x[1] else 0, reverse=True):
        if old and new["median"] > old["median"]:
            pct = delta["change"](old["median"], new["median"])
            lines.append(f"| `{name}` | {old['median']/1000:,.4f} | {new['median']/1000:,.4f} | "
                         f"+{pct}% | {old['p95']/1000:,.3f} | {new['p95']/1000:,.3f} | {verdict} |")

    def section(label, rows, parallel=False, tail=False):
        """Preserve the same reference and denominator across each comparison."""
        time, upper, decision = (10, 19, 13) if parallel else (8, 18, 12)
        current, old = (upper, 15) if tail else (time, 5)
        eligible = [r for r in rows if r[decision] in ("较慢", "较快", "波动", "相近")]
        slower = [r for r in eligible if float(r[current]) > float(r[old])]
        count = sum(r[decision] == "较慢" for r in eligible)
        title = "并行" if parallel else "串行"
        metric = "P95" if tail else "P50"
        lines.extend(["", f"## {label} · {title} {metric}", "",
                      f"{len(eligible)} 行可比，{len(slower)} 行 {metric} 增加。" +
                      ("P95 只描述分位数变化，判断列使用 P50。" if tail else
                       f"其中 {count} 行稳定较慢。") + "单位为纳秒。", "",
                      f"| 入口 | 原版 P50 | {title} P50 | P50 变化 | 原版 P95 | {title} P95 | P95 变化 | 判断 |",
                      "| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |"])
        for r in sorted(slower, key=lambda x: float(x[current]) / float(x[old]), reverse=True):
            values = []
            for a, b in ((5, time), (15, upper)):
                values += [f"{float(r[a]):,.4f}", f"{float(r[b]):,.4f}",
                           f"{100*(float(r[b])/float(r[a])-1):+.2f}%"]
            lines.append("| " + " | ".join([f"`{r[2]}`", *values, r[decision]]) + " |")

    for tail in (False, True):
        for parallel in (False, True):
            for scope, kind in (("小模型", "公开"), ("小模型", "补充"), ("102,400 面", "公开")):
                label = scope + kind + "入口" if scope == "小模型" else scope + "首轮"
                section(label, [r for r in data if r[:2] == [scope, kind]], parallel, tail)
    tail = [(name, old, new) for name, old, new, _ in repeated if old and new["p95"] > old["p95"]]
    lines.extend(["", "## 102,400 面复测 · 串行 P95", "", "单位为微秒。", "",
                  "| 入口 | 原版 P95 | 当前 P95 | 增加 |", "| --- | ---: | ---: | ---: |"])
    for name, old, new in sorted(tail, key=lambda x: x[2]["p95"] / x[1]["p95"], reverse=True):
        pct = delta["change"](old["p95"], new["p95"])
        lines.append(f"| `{name}` | {old['p95']/1000:,.3f} | {new['p95']/1000:,.3f} | +{pct}% |")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    data = list(measurements(args.folder))
    out = io.StringIO()
    writer = csv.writer(out, lineterminator="\n")
    writer.writerow(COLUMNS)
    writer.writerows(data)
    for name, contents in (("all.csv", "\ufeff" + out.getvalue()), ("all.html", page(data)),
                           ("all.md", listing(data)), ("regressions.md", regressions(args.folder, data))):
        path = args.folder / name
        if args.write:
            path.write_text(contents)
        elif path.read_text() != contents:
            raise ValueError(f"Stale comparison file {path}")


if __name__ == "__main__":
    main()
