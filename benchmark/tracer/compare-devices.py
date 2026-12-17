"""Verify a matched Tracer/Cycles run and publish it as a local, offline gallery."""

import argparse
import csv
import hashlib
import html
import json
from pathlib import Path
from statistics import median

import numpy as np
from PIL import Image

# Keep the renderer enumeration explicit so a silent backend switch cannot improve a score.
ADAPTERS = {"cpu": 1, "metal-native": 3, "metal-compute": 2, "vulkan-compute": 4,
            "vulkan-native": 5, "cuda": 6, "directx-compute": 7}


def Digest(path):
    """Identify the actual packet or fixture, including any associated environment."""
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def Display(linear, lighting):
    """Apply one display transform to both renders without per-frame exposure fitting."""
    x = np.clip(linear, 0, 1e4)
    if lighting:
        # Match the linear-to-display transform of the original material and lighting sweep.
        color = (x / 0.6) @ np.array([[.59719, .35458, .04823], [.076, .90834, .01566],
                                      [.02840, .13383, .83777]]).T
        numerator = color * (color + .0245786) - .000090537
        denominator = color * (.983729 * color + .432951) + .238081
        x = np.clip((numerator / denominator) @ np.array([
            [1.60475, -.53108, -.07367], [-.10208, 1.10813, -.00605],
            [-.00327, -.07276, 1.07602]]).T, 0, 1)
    else:
        x = np.minimum(1, x * (2.51 * x + .03) / (x * (2.43 * x + .59) + .14))
    encoded = np.where(x <= .0031308, 12.92 * x, 1.055 * x ** (1 / 2.4) - .055)
    return np.rint(255 * encoded).astype("uint8")


def ReadLog(path, adapter, names, pixels, spp, oidn):
    """Validate trial count, GPU placement, completion order and sample budget."""
    lines = path.read_text().splitlines()
    if [s[3:] for s in lines if s.startswith("OK ")] != names or any(
            s.startswith("FAIL") for s in lines):
        raise ValueError(f"Incomplete run in {path}")
    records = {name: {"times": [], "filters": [], "device": "", "complete": False}
               for name in names}
    gpu = int(adapter != "cpu")
    for line in lines:
        fields = line.split()
        if not fields or fields[0] not in ("TIME", "OIDN", "TRACE"):
            continue
        tag, name, *values = fields
        record = records[name]
        if tag == "TRACE":
            if record["complete"] or list(map(int, values)) != [ADAPTERS[adapter], gpu, pixels[name]*spp]:
                raise ValueError(f"Invalid integration for {name} in {path}")
            record["complete"] = True
            continue
        target = record["times" if tag == "TIME" else "filters"]
        if int(values[0]) != len(target) or not 0 < float(values[1]) < np.inf:
            raise ValueError(f"Invalid trial for {name} in {path}")
        target.append(float(values[1]))
        if tag == "TIME":
            if list(map(int, values[2:])) != [ADAPTERS[adapter], gpu]:
                raise ValueError(f"Changed backend for {name} in {path}")
        else:
            device = " ".join(values[3:])
            if int(values[2]) != gpu or not device or record["device"] not in ("", device):
                raise ValueError(f"Changed filter device for {name} in {path}")
            record["device"] = device
    for name, entry in records.items():
        if (not entry["complete"] or len(entry["times"]) != 4 or
                len(entry["filters"]) != (4 if oidn else 0)):
            raise ValueError(f"Missing trials for {name} in {path}")
    return records


def ReadFrame(directory, name, shape, lighting, destination):
    """Reject incomplete or nonfinite frames before producing a full-resolution RGB PNG."""
    image = np.fromfile(directory / (name + ".rgba32f"), "<f4").reshape(*shape, 4)
    if not np.isfinite(image).all() or image[:, :, 3].min() < 0 or image[:, :, 3].max() > 1:
        raise ValueError(f"Invalid frame {directory}/{name}")
    rgb = Display(image[:, :, :3], lighting)
    Image.fromarray(rgb).save(destination, compress_level=2)
    return image, rgb


def Compare(args, names, scope, label, folder, reference, spp, lighting):
    """Compare each explicit backend with Cycles on the corresponding physical device."""
    shapes = {name: (400, 640) if lighting else (scope[name]["height"], scope[name]["width"])
              for name in names}
    pixels = {name: h*w for name, (h, w) in shapes.items()}
    logs = {key: ReadLog(args.output / f"{label}-{key}.log", key, names, pixels,
                         spp, lighting) for key in args.adapters}
    dest = args.output / "images" / label
    dest.mkdir(parents=True, exist_ok=True)
    rows = []
    for name in names:
        shape = shapes[name]
        if Path(name).name != name:
            raise ValueError("Invalid scene name")
        if lighting:
            source = args.source / (name + ".glb")
            hdr = source.with_suffix(".hdr")
            digest = Digest(source)
        else:
            digest = Digest(args.work / "base/packets" / (name + ".nxr"))
            if scope[name]["packet"] != digest:
                raise ValueError(f"Input changed for {name}")
        references = {}
        for adapter in args.adapters:
            device = "CPU" if adapter == "cpu" else args.gpu
            if device not in references:
                directory = args.work / reference / device
                data = json.loads((directory / (name + ".json")).read_text())
                if not lighting and (data["height"], data["width"]) != shape:
                    raise ValueError(f"Wrong reference resolution for {name} on {device}")
                times = data["render_ms"]
                if (data["device"] != device or not data["devices"] or data["spp"] != spp or
                        data["bounces"] != (12 if lighting else 4) or
                        data.get("oidn", False) != lighting or len(times) != 3 or
                        any(not 0 < t < np.inf for t in times)):
                    raise ValueError(f"Wrong Cycles settings for {name} on {device}")
                reference_path = dest / f"{name}-cycles-{device}.png"
                references[device] = (*ReadFrame(directory, name, shape, lighting, reference_path), data)
            ref, expected, meta = references[device]
            actual, rgb = ReadFrame(args.work / folder / adapter, name, shape, lighting,
                                    dest / f"{name}-{adapter}.png")
            delta = np.abs(rgb.astype("int16") - expected.astype("int16"))
            peak = delta.max(axis=2)
            Image.fromarray(np.minimum(255, 4*delta).astype("uint8")).save(
                dest / f"{name}-{adapter}-diff.png", compress_level=2)
            log = logs[adapter][name]
            ms = median(log["times"][1:])
            other = median(meta["render_ms"])
            rows.append(dict(group=label, scene=name, adapter=adapter, reference=device,
                             scope="灯光材质" if lighting else scope[name]["scope"],
                             height=shape[0], width=shape[1], spp=spp, bounces=meta["bounces"], oidn=lighting,
                             filter_device=log["device"],
                             filter_ms=median(log["filters"][1:]) if lighting else 0,
                             tracer_ms=ms, cycles_ms=other, speedup=other/ms,
                             mae=float(delta.mean()), p95=float(np.percentile(peak, 95)),
                             above_8=int((peak > 8).sum()), changed=int((peak > 0).sum()),
                             linear_mae=float(np.abs(actual[:, :, :3] - ref[:, :, :3]).mean(dtype="d")),
                             alpha_mae=float(np.abs(actual[:, :, 3] - ref[:, :, 3]).mean(dtype="d")),
                             flags=" ".join(meta.get("flags", [])), skipped=meta.get("skipped", 0),
                             blender=meta["blender"], cycles_devices=", ".join(meta["devices"]),
                             digest=digest, hdr=Digest(hdr) if lighting and hdr.exists() else "",
                             tracer_trials=log["times"][1:], cycles_trials=meta["render_ms"]))
    return rows


def Summary(rows, adapters):
    """Use ratios of sums of per-scene medians, never the mean of speedup ratios."""
    groups = [("96 spp · OIDN", "quality", None), ("16 spp · OIDN", "light", None),
              ("回放 · 主体", "run", "主体"), ("回放 · 局部", "run", "局部"),
              ("回放 · 不足", "run", "不足"), ("全部回放", "run", None)]
    results = []
    for title, group, scope in groups:
        for adapter in adapters:
            cases = [r for r in rows if r["group"] == group and r["adapter"] == adapter and
                     (not scope or scope == r["scope"])]
            if not cases:
                continue
            ts = sum(r["tracer_ms"] for r in cases)
            cs = sum(r["cycles_ms"] for r in cases)
            wins = sum(r["speedup"] > 1 for r in cases)
            results.append(dict(group=title, adapter=adapter, trials=len(cases), wins=wins,
                                tracer_ms=ts, cycles_ms=cs, speedup=cs/ts,
                                mae=sum(r["mae"] for r in cases)/len(cases)))
    return results


def Gallery(args, rows, summary):
    """Present matching pairs, worst cases and differences directly from the local directory."""
    output = args.output
    names = {"quality": "96 采样 · OIDN", "light": "16 采样 · OIDN", "run": "回放 · 16 采样"}
    overview = []
    for r in summary:
        overview.append(f'<tr><td>{r["group"]}</td><td>{r["adapter"]}</td>'
                        f'<td>{r["wins"]} / {r["trials"]}</td><td>{r["tracer_ms"]/1000:.3f}</td>'
                        f'<td>{r["cycles_ms"]/1000:.3f}</td><td>{r["speedup"]:.2f}×</td>'
                        f'<td>{r["mae"]:.3f}</td></tr>')
    cards = []
    for r in rows:
        group, name, key = r["group"], html.escape(r["scene"], quote=True), r["adapter"]
        stem = f'images/{group}/{name}-'
        device = html.escape(r["cycles_devices"])
        note = (f'OIDN · {html.escape(r["filter_device"])} · {r["filter_ms"]:.2f} ms'
                if r["oidn"] else f'略去 {r["skipped"]} 个绘制项 · {html.escape(r["flags"])}')
        pictures = [(f'cycles-{r["reference"]}', f'Cycles · {device}', r["cycles_ms"]),
                    (key, f'Tracer · {key}', r["tracer_ms"])]
        figures = "".join(f'<figure><figcaption>{title} <b>{ms:.2f} ms</b></figcaption>'
                          f'<a href="{stem}{suffix}.png"><img loading="lazy" width="{r["width"]}" '
                          f'height="{r["height"]}" src="{stem}{suffix}.png" '
                          f'alt="{name} {title}"></a></figure>' for suffix, title, ms in pictures)
        cards.append(f'''<article data-group="{group}" data-key="{key}" data-id="{name}"
            data-mae="{r["mae"]}" data-speed="{r["speedup"]}" data-scope="{r["scope"]}">
            <h2>{name} <small>{r["scope"]} · {names[group]}</small></h2>
            <p>RGB MAE <b>{r["mae"]:.3f}</b>　P95 {r["p95"]:.0f}　通道误差超过 8 的像素 {r["above_8"]:,}
           　速度比 <b>{r["speedup"]:.2f}×</b>　<a href="{stem}{key}-diff.png">差异图 ×4</a></p>
            <div class="pair">{figures}</div><p>{note}</p></article>''')
    page = """<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Nerion Tracer 与 Cycles 对照</title>
<style>
*{box-sizing:border-box}body{margin:auto;max-width:1340px;padding:0 20px 60px;background:#111418;
color:#e2e9f1;font:15px/1.55 system-ui,sans-serif}h1{font-size:30px;letter-spacing:-.5px}
h2{font-size:20px;overflow-wrap:anywhere}p,small,summary{color:#acbbcd}small{font-weight:400}
a,b{color:#92deda}details,article{border-top:1px solid #35404a;padding:12px 0}
nav{background:#111418f5;position:sticky;top:0;padding:10px 0;display:flex;gap:8px;flex-wrap:wrap;
align-items:center;border-bottom:1px solid #425564}select,input{color:inherit;background:#222b34;
border:1px solid #526372;border-radius:6px;font:inherit;padding:6px;max-width:100%}
figure{margin:0}figcaption{padding-bottom:6px}figcaption b{float:right}img{display:block;width:100%;
height:auto;background:black}.pair{display:grid;grid-template-columns:1fr 1fr;gap:12px}
.scroll{overflow:auto}table{width:100%;text-align:right;font-variant-numeric:tabular-nums;
border-collapse:collapse;white-space:nowrap}td,th{padding:5px;border-bottom:1px solid #29343f}
td:first-child,td:nth-child(2){text-align:left}summary{cursor:pointer}output{margin-left:auto}
@media(max-width:700px){.pair{grid-template-columns:1fr}body{padding:0 12px}nav{position:static}}
</style>
<h1>Nerion Tracer 与 Cycles</h1>
<p>按相同分辨率、采样数和反弹上限比对。CPU 对 CPU，GPU 对同机 Cycles GPU。
<a href="metrics.csv">逐场数据</a>　<a href="summary.csv">汇总</a>　<a href="metrics.json">JSON</a></p>
<details><summary>计时方法与逐后端汇总</summary>
<p>各自预热一次，取后续三次中位数，分组耗时为这些中位数之和，单位为秒。速度比为 Cycles 耗时除以 Tracer 耗时。
计入场景提交到整帧完成，包含启用的降噪，排除文件读写和场景文件导入。不同应用的调度和构建成本也计入，不能代表纯内核加速比。</p>
<p>灯光材质组使用相同布景的 Blender 原场景与 GLB，640 × 400，12 次反弹，关闭自适应采样，启用高质量 OIDN。
回放组使用各自原始捕获尺寸，4 次反弹，不降噪。主体、局部和不足沿用原始捕获范围，回放不包含完整网页与合成。
RGB 误差在相同显示变换后按 0–255 计，含背景。P95 取每像素最大通道误差的第 95 百分位。
线性 RGB 和 Alpha 误差保存在表格中。速度统计不代表画质通过。</p>
<div class="scroll"><table><thead><tr><th>组别</th><th>路径</th><th>较快 / 总数</th>
<th>Tracer (s)</th><th>Cycles (s)</th><th>速度比</th><th>平均 MAE</th></tr></thead><tbody>__SUMMARY__
</tbody></table></div></details>
<nav><select id="group" aria-label="测试组">__GROUPS__</select>
<select id="adapter" aria-label="积分后端">__OPTIONS__</select>
<select id="scope" aria-label="捕获范围"><option value="">全部范围</option><option>主体</option><option>局部</option><option>不足</option></select>
<select id="order" aria-label="排序"><option value="">原顺序</option><option value="mae">误差最大优先</option>
<option value="slow">仅较慢场景</option></select><input id="query" placeholder="查找场景" aria-label="查找场景">
<output id="count"></output></nav><main>__CARDS__</main>
<script>
const get=id=>document.getElementById(id), all=Array.from(document.querySelectorAll('article'));
function update(){
 const group=get('group').value, sort=get('order').value, scope=get('scope'), key=get('adapter').value;
 scope.hidden=group!=='run';
 const rows=all.filter(el=>{
  const d=el.dataset;
  return d.group===group&&d.key===key&&(scope.hidden||!scope.value||d.scope===scope.value)
   &&d.id.includes(get('query').value.trim().toLowerCase())&&(sort!=='slow'||Number(d.speed)<1);
 });
 if(sort==='mae') rows.sort((a,b)=>b.dataset.mae-a.dataset.mae);
 if(sort==='slow') rows.sort((a,b)=>a.dataset.speed-b.dataset.speed);
 document.querySelector('main').replaceChildren(...rows);
 get('count').textContent=rows.length+' 个场景';
}
for(const el of document.querySelectorAll('select,input')) el.addEventListener('input',update);
update();
</script></html>"""
    groups = "".join(f'<option value="{k}">{v}</option>' for k, v in names.items())
    options = "".join(f'<option>{k}</option>' for k in args.adapters)
    content = (page.replace("__GROUPS__", groups).replace("__OPTIONS__", options)
               .replace("__SUMMARY__", "\n".join(overview)).replace("__CARDS__", "\n".join(cards)))
    (output / "index.html").write_text(content, encoding="utf-8")


def Main():
    """Require all inputs before publishing a new gallery or speed comparison."""
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("work", "source", "previous", "output"):
        parser.add_argument(argument, type=Path)
    parser.add_argument("--adapters", nargs="+", choices=ADAPTERS,
                        default=["metal-native", "cpu", "metal-compute", "vulkan-compute"])
    parser.add_argument("--gpu", default="METAL", choices=["METAL", "CUDA", "OPTIX", "HIP", "ONEAPI"])
    args = parser.parse_args()
    cases = (args.work / "base/ids").read_text().splitlines()
    lamps = (args.work / "lights").read_text().splitlines()
    scope = {r["id"]: r for r in json.loads(args.previous.read_text())}
    if (len(set(cases)) != len(cases) or set(cases) != set(scope) or len(lamps) != 15 or
            len(set(lamps)) != len(lamps) or len(set(args.adapters)) != len(args.adapters)):
        raise ValueError("Scene inventory changed or duplicate backend")
    rows = Compare(args, lamps, scope, "quality", "quality", "cycles96", 96, True)
    rows += Compare(args, lamps, scope, "light", "denoised", "lights16", 16, True)
    rows += Compare(args, cases, scope, "run", "run", "control", 16, False)
    summary = Summary(rows, args.adapters)
    for name, data in (("metrics", rows), ("summary", summary)):
        (args.output / (name + ".json")).write_text(
            json.dumps(data, ensure_ascii=False, indent=2, allow_nan=False), encoding="utf-8")
        with (args.output / (name + ".csv")).open("w", encoding="utf-8-sig", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=list(data[0]))
            writer.writeheader()
            writer.writerows(data)
    Gallery(args, rows, summary)


if __name__ == "__main__":
    Main()

