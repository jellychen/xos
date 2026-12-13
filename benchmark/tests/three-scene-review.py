"""Build an offline five-way reviewer from the original matrix and independent r187 reruns."""

import argparse
import csv
import hashlib
import json
import runpy
from collections import Counter
from pathlib import Path


HERE = Path(__file__).parent
COMPARE = runpy.run_path(str(HERE / "three-scene-compare.py"))
MEASURE = runpy.run_path(str(HERE / "three-scene-measure.py"))
BACKENDS = COMPARE["BACKENDS"]
REASONS = runpy.run_path(str(HERE / "three-scene-reasons.py"))
FEATURES = REASONS["FEATURES"]
# SHA-256 of all sorted webgl_ names joined by LF from the pinned r187 files.json.
# A partial page inventory may carry the full manifest digest.
WEBGL_NAMES = "9992f25ff40f421206036dc69ff35f35f6399e041b58600a0fa244b8e7ff67ff"


def Read(file):
    """All records refer to local files. Never fetch data when opening the gallery."""
    return json.loads(file.read_text(encoding="utf8"))


def Cases(folder, revision):
    """Reject unrelated inventories even if some names happen to match."""
    metadata = Read(folder / "examples.json")
    if metadata["manifestSha256"] != revision:
        raise ValueError("Unexpected manifest in " + str(folder))
    rows = {item["id"]: item for item in metadata["results"]}
    if len(rows) != len(metadata["results"]):
        raise ValueError("Duplicate example in " + str(folder))
    return rows


def Describe(item, before, evidence):
    """Claim measured influence only if repeating and restoring the draw was stable."""
    current = item["replay"]
    previous = before["diagnostic"]
    probe = evidence["probe"]
    experiment = evidence.get("experiment", {})
    lines = []
    item["findings"] = lines
    item["effects"] = []
    item["source"] = evidence["lines"]
    item["materials"] = probe.get("materials", {})
    item["lights"] = probe.get("lights", {})
    item["features"] = probe.get("features", {})
    item["group"] = before["group"]
    note = item.get("reviewNote") or REASONS["NOTES"].get(item["id"].removeprefix("webgl_"), evidence["note"])
    if note:
        lines.append(note)
    if current is None:
        item["kind"] = "仅固定姿态" if item.get("strict") else "缺少对照"
        return
    if current["flat"]:
        item["kind"] = "近纯色"
        lines.append("近纯色通道范围不超过 1，不能认定通过。" + "、".join(current["flat"]) + " 需要检查。")
    elif current["matches"]:
        item["kind"] = "回放达标"
    elif not current["consistent"]:
        item["kind"] = "四端有分歧"
        lines.append("超限端对为 " + "、".join(k for k, v in current["pairs"].items() if not v["passed"]) + "。")
    else:
        item["kind"] = "共同偏离参考"
    if "effects" in experiment:
        item["control"] = experiment["control"]
        item["gap"] = experiment["gap"]
        item["base"] = experiment["before"]
        for key, metric in experiment["effects"].items():
            reduction = item["base"] - metric["after"]
            item["effects"].append({"name": FEATURES.get(key, key), "key": key, **metric,
                                    "reduction": round(reduction, 5)})
        item["effects"].sort(key=lambda x: -x["reduction"])
        best = item["effects"][0] if item["effects"] else None
        if best and best["reduction"] > max(0.05, item["control"] * 4, item["gap"] * 2):
            item["isolated"] = True
            lines.append("旧回放的单因素证据与「" + best["name"] + "」有关。改变这一项后，"
                         f"实验画面相对旧 Metal 的平均误差从 {item['base']:.3f} 降到 {best['after']:.3f}。")
    if not previous["fourRendered"]:
        lines.append("该例本轮首次获得可供比较的五方图像。")
    if previous["fourRendered"]:
        item["old"] = {k: v["mean"] for k, v in previous["reference"].items()}
        item["oldPassed"] = previous["matches"]
        if current["matches"] and not previous["matches"]:
            lines.append("这次单次回放已达到四端和参考的像素门限。")
        if not current["matches"] and previous["matches"]:
            lines.append("原回放达标，本轮超限。检查采样时刻及实际提交内容是否发生变化。")
    flags = item["capture"].get("reasons", [])
    if item.get("gpuCanvases", 0) > 1:
        lines.append(f"采集时检测到 {item['gpuCanvases']} 块 GPU 画布。逐像素结果只覆盖所选提交。")
    names = [key for key in item["features"] if "." in key]
    if "dynamic, large or compressed texture" in flags:
        lines.append("本次仍有贴图未进入回放。" + ("探测到 " + "、".join(names) + "。" if names else ""))
    if "custom material" in flags or "shader graph" in flags:
        lines.append("当前数据包没有原始着色程序，基础材质无法复现其顶点或片元逻辑。")
    if "independent map coordinates" in flags:
        lines.append("贴图间的 UV 通道或变换不一致，独立通道已记录时仍需核对各图的变换矩阵。")
    if "multi-viewport camera" in flags or "accumulation or scissor" in flags:
        lines.append("有多视口、局部清除或裁剪，需保留提交顺序、投影和目标区域。")
    if "offscreen pipeline" in flags or "multiple scene submissions" in flags:
        lines.append("页面包含离屏或多次提交，单次回放无法检验完整输出。")
    if "unsupported light" in flags:
        lines.append("当前仍有灯光类型没有序列化。")
    if any("CompressedTexture" in k for k in names) and "dynamic, large or compressed texture" in flags:
        lines.append("需要解码压缩纹理后再对照同一 mip 层。")
    if "extended material" in flags and not current["matches"]:
        lines.append("检查额外材质通道与环境绑定。" + "、".join(k for k in item["features"] if k in (
            "envMap", "iridescence", "clearcoat", "anisotropy", "sheen")))
    if item.get("strict"):
        fixed = [f for f in item["frames"] if f["label"].startswith("固定姿态")]
        matching = sum(f["exact"]["passed"] for f in fixed)
        lines.append(f"独立原生样例的 {len(fixed)} 个固定姿态中，{matching} 个与参考逐像素相同。")
    if not current["matches"]:
        if not item.get("isolated"):
            lines.append("尚未单独证实根因，下面的像素分布只用于定位。")
        stat = item["spatial"]
        labels = ["左上", "上中", "右上", "左中", "中央", "右中", "左下", "下中", "右下"]
        if stat["count"]:
            frac = stat["edge"] * 100 / stat["count"]
            lines.append(f"相对 Metal，{stat['count']:,} 个像素超差，其中 {frac:.1f}% 紧邻高对比边缘。"
                         f"九宫格中{labels[stat['region']]}最多，占 {stat['concentration']}%。")
        if not item.get("isolated") and not note:
            candidates = [FEATURES[name] for name in item["features"] if name in FEATURES]
            if candidates:
                lines.append("本例仍需分离验证 " + "、".join(candidates[:4]) + "。")
    elif not lines:
        lines.append("在这次提交和分辨率下没有超限项。交互、其他视角及时间序列未验证。")


def FixedFrames(root, key, fixed, poses):
    """Use all four fresh pose sequences or keep the entire archived fixture."""
    original = Path("../images/strict") / key
    fresh = poses is not None and (root / poses / key).is_dir()
    source = Path(poses) / key if fresh else original
    frames = []
    for pose, prior in fixed["frames"].items():
        files = {n: source / f"frame-{pose}-{n}.png" for n in BACKENDS}
        files["three"] = original / f"frame-{pose}-three.png"
        score = COMPARE["Score"]({n: root / path for n, path in files.items()}) if fresh else prior
        if not score["fourRendered"] or len(score["reference"]) != 4:
            raise ValueError("Incomplete fixed pose for " + key + "/" + pose)
        frames.append({"label": "固定姿态 " + pose, "score": score,
                       "src": {n: path.as_posix() for n, path in files.items()}})
    return frames, fresh


def Build(root, reruns, compare_runs=(), poses=None, focus=None):
    """Choose the latest applicable capture by run order, never by its score."""
    old = Read(root.parent / "matrix.json")
    revision = old["manifestSha256"]
    evidence = Read(root / "evidence.json")
    pages = Cases(root / "pages", revision)
    if poses is not None:
        updated = {p.name for p in (root / poses).iterdir() if p.is_dir()}
        known = {row["id"] for row in old["results"] if row.get("strict") and row["id"] in evidence}
        if not updated or not updated.issubset(known):
            raise ValueError("Empty or unknown fixed pose selection")
    source = {}
    baselines = {}
    if not set(compare_runs).issubset(reruns):
        raise ValueError("The comparison batch must be present in --rerun")
    for name in [".", *reruns]:
        folder = root / name
        rows = Cases(folder / "audit", revision)
        logs = {b: Read(folder / "runs" / b / "results.json") for b in BACKENDS}
        hashes = {b: Read(folder / "runs" / b / "inputs.json") for b in BACKENDS}
        for key, row in rows.items():
            if not row.get("sceneCapture", {}).get("length"):
                continue
            if len({hashes[b][key] for b in BACKENDS}) != 1:
                raise ValueError("Backend input mismatch for " + key)
            if any(logs[b][key] != "rendered" for b in BACKENDS):
                raise ValueError("Incomplete render for " + key)
            digest = hashes["metal"][key]
            if name in compare_runs:
                previous = source.get(key)
                if not previous or digest != previous[2]:
                    raise ValueError("Changed scene input for " + key)
                old_folder = previous[0]
                ref = Path("audit/reference") / (key + ".png")
                if (folder / ref).read_bytes() != (old_folder / ref).read_bytes():
                    raise ValueError("Changed browser frame for " + key)
                baselines[key] = old_folder
            else:
                # A new capture supersedes both members of the previous pair.
                # Its comparison must use this packet, never a previous pose.
                baselines.pop(key, None)
            source[key] = folder, row, digest
    results = []
    (root / "errors").mkdir(exist_ok=True)
    for before in old["results"]:
        key = before["id"]
        if key not in evidence:
            continue
        page = pages[key]
        item = {"id": key, "page": "pages/frames/" + key + ".png", "pageState": page["status"],
                "replay": None, "frames": [], "capture": {}}
        if key in source:
            folder, row, digest = source[key]
            item["run"] = folder.relative_to(root).as_posix()
            item["inputSha256"] = digest
            item["capture"] = row["sceneCapture"]
            item["gpuCanvases"] = row.get("evidence", {}).get("gpuCanvases", 0)
            if item["gpuCanvases"] > 1:
                item["capture"] = {**item["capture"], "reasons": [
                    *item["capture"].get("reasons", []), "multiple GPU canvases"]}
            item["pending"] = row["pendingResources"]
            if item["run"] in ("remote", "pointer") or item["run"].startswith("review-"):
                item["page"] = (folder / "audit/frames" / row["screenshot"]).relative_to(root).as_posix()
                item["pageState"] = row["status"]
            files = {"three": folder / "audit/reference" / (key + ".png")}
            files.update({n: folder / "runs" / n / (key + ".png") for n in BACKENDS})
            score = COMPARE["Score"](files)
            if not score["fourRendered"] or len(score["reference"]) != 4:
                raise ValueError("Missing pixels for " + key)
            item["replay"] = score
            if key in baselines:
                old_files = {b: baselines[key] / "runs" / b / (key + ".png") for b in BACKENDS}
                prior = COMPARE["Score"]({"three": files["three"], **old_files})
                if not prior["fourRendered"]:
                    raise ValueError("Incomplete baseline for " + key)
                item["sameInput"] = prior
                original = {"three": files["three"], **old_files}
                prior["exact"] = MEASURE["Exact"]({n: MEASURE["Read"](p) for n, p in original.items()})
            rgb = MEASURE["Read"](files["three"])
            item["spatial"] = MEASURE["Inspect"](rgb, MEASURE["Read"](files["metal"]))
            baseline = root.parent / "scene-audit/reference" / (key + ".png")
            if baseline.exists():
                ref = MEASURE["Read"](baseline)
                if ref.shape == rgb.shape:
                    item["drift"] = MEASURE["Error"](rgb, ref)
            item["frames"].append({"label": "单次回放", "score": score, "src": {
                n: file.relative_to(root).as_posix() for n, file in files.items()}})
        if before.get("strict"):
            fixed = before["strict"]
            frames, fresh = FixedFrames(root, key, fixed, poses)
            item["frames"].extend(frames)
            within = bool(frames) and all(frame["score"]["matches"] for frame in frames)
            item["strict"] = {"ok": within if fresh else fixed["passed"] and fixed["consistent"],
                              "count": len(frames), "refreshed": fresh}
        if not (root / item["page"]).is_file():
            raise ValueError("Missing original page " + key)
        if focus and key in focus:
            item["reviewOrder"], item["reviewNote"] = focus[key]
            if not item["replay"]:
                raise ValueError("Missing selected replay for " + key)
        for number, frame in enumerate(item["frames"]):
            if not all((root / src).is_file() for src in frame["src"].values()):
                raise ValueError("Incomplete gallery " + key)
            frame["mask"] = f"errors/{key}-{number}.png"
            pixels = {n: MEASURE["Read"](root / src) for n, src in frame["src"].items()}
            destinations = {}
            if "reviewOrder" in item:
                frame["deviceMasks"] = {b: f"errors/{key}-{number}-{b}.png" for b in BACKENDS}
                destinations = {b: root / path for b, path in frame["deviceMasks"].items()}
            frame["exact"] = MEASURE["Exact"](pixels, root / frame["mask"], destinations)
        item["allFramesExact"] = bool(item["frames"]) and all(f["exact"]["passed"] for f in item["frames"])
        Describe(item, before, evidence[key])
        if key in baselines:
            old_count = item["sameInput"]["exact"]["different"]
            new_count = item["frames"][0]["exact"]["different"]
            item["pixelChange"] = new_count - old_count
            item["findings"].insert(0, f"同输入单次回放，四端差异像素合计从 {old_count:,} 变为 {new_count:,}。"
                                    "同一位置只计一次。")
            item["findings"].insert(0, "相同场景包和参考帧，修正前后平均通道误差为 " + "，".join(
                f"{b} {item['sameInput']['reference'][b]['mean']:.5f} → {score['mean']:.5f}"
                for b, score in item["replay"]["reference"].items()) + "。")
        results.append(item)
    if len(results) != len(evidence) or set(pages) != set(evidence):
        raise ValueError("Scope mismatch")
    return results


def AttachMarks(root, selected, marks_path):
    """Pin the exported judgments to their original replay, never to a replacement render."""
    marks = Read(marks_path)
    baseline = root / "marks-baseline.json"
    if baseline.exists():
        originals = Read(baseline)
    else:
        originals = {}
        for item in Read(root / "review.json"):
            if not item.get("reviewOrder"):
                continue
            frame = next(f for f in item["frames"] if f["label"] == "单次回放")
            originals[item["id"]] = {
                "hash": item["inputSha256"], "run": item["run"], "page": item["page"],
                "src": frame["src"], "score": frame["score"], "exact": frame["exact"]}
    consumed = set()
    with (root / "marks.csv").open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["序号", "样例", "原标记", "复测方式", "后端", "原平均差", "新平均差",
                         "原差异像素", "新差异像素", "当前五方逐像素一致", "原参考", "原图", "新参考",
                         "新图", "新差异图", "原场景包 SHA-256", "新场景包 SHA-256", "检查重点"])
        for item in selected:
            key = item["id"]
            old = originals[key]
            token = key + "/单次回放/" + old["hash"]
            if marks.get(token) not in ("有差异", "目视一致", "待重测"):
                raise ValueError("Missing or mismatched original review for " + key)
            consumed.add(token)
            frame = item["frames"][0]
            if frame["label"] != "单次回放":
                raise ValueError("Missing replay for " + key)
            same = (old["hash"] == item["inputSha256"] and
                    (root / old["src"]["three"]).read_bytes() == (root / frame["src"]["three"]).read_bytes())
            status = "原记录" if old["run"] == item["run"] else "同输入复测" if same else "重新采集"
            item["initialReview"] = dict(old, mark=marks[token], status=status)
            for device in BACKENDS:
                writer.writerow([item["reviewOrder"], key, marks[token], status, device,
                                 old["score"]["reference"][device]["mean"],
                                 frame["score"]["reference"][device]["mean"],
                                 old["exact"]["devices"][device], frame["exact"]["devices"][device],
                                 frame["exact"]["passed"], old["src"]["three"], old["src"][device],
                                 frame["src"]["three"], frame["src"][device], frame["deviceMasks"][device],
                                 old["hash"], item["inputSha256"], item["reviewNote"]])
    if not selected or consumed != set(marks):
        raise ValueError("Unexpected review entries outside the original selection")
    if not baseline.exists():
        baseline.write_text(json.dumps(originals, ensure_ascii=False), encoding="utf8")
    export = root / "review-marks.json"
    if marks_path.resolve() != export.resolve():
        export.write_bytes(marks_path.read_bytes())


def Main():
    """Write local links, machine-readable metrics and human-readable findings together."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--rerun", action="append", default=[])
    parser.add_argument("--poses", help="Updated native pose PNGs under ROOT/POSES/EXAMPLE")
    parser.add_argument("--compare-run", action="append", default=[],
                        help="Require identical packet hashes and browser PNGs against the prior run")
    parser.add_argument("--require-exact", action="store_true",
                        help="Fail after writing reports if any named WebGL case lacks exact nonflat frames")
    parser.add_argument("--focus", type=Path, help="Ordered, tab-separated WebGL IDs and inspection notes")
    parser.add_argument("--marks", type=Path, help="Complete original single-replay selection export")
    opts = parser.parse_args()
    root = opts.root
    focus = {}
    if opts.focus:
        for index, line in enumerate(opts.focus.read_text(encoding="utf8").splitlines(), 1):
            name, note = line.split("\t", 1)
            if not name.startswith("webgl_") or name in focus or not note.strip():
                raise ValueError("Invalid selection at line " + str(index))
            focus[name] = (index, note)
    rows = Build(root, opts.rerun, opts.compare_run, opts.poses, focus)
    selected = sorted((x for x in rows if "reviewOrder" in x), key=lambda x: x["reviewOrder"])
    if opts.marks:
        AttachMarks(root, selected, opts.marks)
    if opts.focus:
        if not selected or [item["id"] for item in selected] != list(focus):
            raise ValueError("Missing requested examples")
        with (root / "focus.csv").open("w", encoding="utf-8-sig", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(["顺序", "样例", "帧", "五方逐像素相同", "后端", "RGB 平均差", "最大差",
                             "差异像素", "总像素", "超 8 色阶比例 %", "参考", "后端输出", "差异图",
                             "检查重点", "未结束请求数（单次回放）", "采集批次", "场景包 SHA-256"])
            for item in selected:
                for frame in item["frames"]:
                    replay = frame["label"] == "单次回放"
                    for device in BACKENDS:
                        err = frame["score"]["reference"][device]
                        writer.writerow([item["reviewOrder"], item["id"], frame["label"], frame["exact"]["passed"],
                                         device, err["mean"], err["max"], frame["exact"]["devices"][device],
                                         frame["exact"]["total"], err["above8"], frame["src"]["three"],
                                         frame["src"][device], frame["deviceMasks"][device], item["reviewNote"],
                                         item["pending"] if replay else "", item["run"] if replay else "固定姿态",
                                         item["inputSha256"] if replay else ""])
    with (root / "exact.csv").open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["样例", "所有已记录帧一致", "记录类型", "该帧一致", "总像素", "任一端不同的像素",
                         *BACKENDS, "最大通道差", "近纯色", "差异图", "采集限制",
                         "复测批次", "同输入原差异像素", "差异像素增减"])
        for item in rows:
            if not item["frames"]:
                writer.writerow([item["id"], False, "缺失", False])
            for frame in item["frames"]:
                metric = frame["exact"]
                replay = frame["label"] == "单次回放"
                prior = item.get("sameInput", {}).get("exact", {}) if replay else {}
                writer.writerow([item["id"], item["allFramesExact"], frame["label"], metric["passed"],
                                 metric["total"], metric["different"], *(metric["devices"][b] for b in BACKENDS),
                                 metric["peak"], ",".join(metric["flat"]), frame["mask"],
                                 ",".join(item["capture"].get("reasons", [])) if replay else "",
                                 item["run"] if replay else "", prior.get("different"),
                                 item.get("pixelChange") if replay else None])
    if opts.compare_run:
        with (root / "same-input.csv").open("w", encoding="utf-8-sig", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(["场景", "比较", "原平均差", "新平均差", "原超差比例 %", "新超差比例 %",
                             "原数值通过", "新数值通过", "逐像素一致", "近纯色", "输入 SHA-256"])
            for item in rows:
                if "sameInput" not in item:
                    continue
                for group in ("reference", "pairs"):
                    for key, new in item["replay"][group].items():
                        prior = item["sameInput"][group][key]
                        writer.writerow([item["id"], key if group == "pairs" else "three/" + key,
                                         prior["mean"], new["mean"], prior["above8"], new["above8"],
                                         prior["passed"], new["passed"], new["exact"],
                                         ",".join(item["replay"]["flat"]), item["inputSha256"]])
    with (root / "review.csv").open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["场景", "分组", "记录类型", "容差结论", "相对参考 Metal", "GLES", "Vulkan", "D3D12",
                         "六组端间通过", "旧新参考帧差", "单项干预数", "证据及限制"])
        for item in rows:
            for frame in item["frames"] or [None]:
                score = frame["score"] if frame else {}
                writer.writerow([item["id"], item["group"], frame["label"] if frame else "缺失",
                                 item["kind"] if not frame or frame["label"] == "单次回放" else
                                 ("通过" if score["matches"] else "超差"),
                                 *(score.get("reference", {}).get(b, {}).get("mean") for b in BACKENDS),
                                 score.get("consistent"), item.get("drift"), len(item["effects"]),
                                 " ".join(item["findings"])])
    for label, group in [("命名 WebGL", [r for r in rows if r["id"].startswith("webgl_")]), ("全部", rows)]:
        print(label, len(group), "已记录帧全相同", sum(r["allFramesExact"] for r in group),
              Counter(r["kind"] for r in group), "画面", sum(bool(r["frames"]) for r in group),
              "固定帧", sum(r.get("strict", {}).get("count", 0) for r in group),
              "干预", sum(len(r["effects"]) for r in group), "定位", sum(bool(r.get("isolated")) for r in group))
    payload = json.dumps(rows, ensure_ascii=False, separators=(",", ":"))
    (root / "review.json").write_text(payload)
    page = HERE / "three-scene-review.html"
    (root / "index.html").write_text(page.read_text().replace("__CASES__", payload.replace("<", "\\u003c")))
    if selected:
        (root / "focus.html").write_text((root / "index.html").read_text())
    if opts.marks:
        (root / "flagged.html").write_text((root / "index.html").read_text())
        overview = (HERE / "three-scene-overview.html").read_text(encoding="utf8")
        records = json.dumps(selected, ensure_ascii=False, separators=(",", ":"))
        (root / "overview.html").write_text(overview.replace("__CASES__", records.replace("<", "\\u003c")))
        (root / "latest.html").write_text((root / "overview.html").read_text(encoding="utf8"), encoding="utf8")
    if opts.require_exact:
        expected = {key for key in Cases(root / "pages", COMPARE["R187"]) if key.startswith("webgl_")}
        if hashlib.sha256("\n".join(sorted(expected)).encode()).hexdigest() != WEBGL_NAMES:
            raise SystemExit("Incomplete r187 WebGL inventory")
        passed = {row["id"] for row in rows if row["id"].startswith("webgl_") and row["allFramesExact"]}
        if not expected or expected != passed:
            raise SystemExit(f"Exact RGB check failed for {len(expected - passed)} of {len(expected)} WebGL examples")


if __name__ == "__main__":
    Main()
