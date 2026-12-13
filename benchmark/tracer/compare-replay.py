"""Build a local comparison gallery from a replay run, report directory and previous manifest."""

import hashlib
import html
import json
import sys
from pathlib import Path

import numpy as np
from PIL import Image

root, out, previous = map(Path, sys.argv[1:4])
ids = (root/'ids').read_text().splitlines()
old = json.loads(previous.read_text())
audit = {s['id']: s['sceneCapture']['reasons'] for s in
         map(json.loads, (root/'audit/examples.jsonl').read_text().splitlines())}
images = out/'images'
images.mkdir(parents=True, exist_ok=True)
rows = []


def digest(path):
    """Identify the input without trusting filenames."""
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def load_log(filename, expected):
    """Reject lost frames, repeated scene keys or partial tests."""
    log = (out/filename).read_text().splitlines()
    if [s[3:] for s in log if s.startswith('OK ')] != expected or any(s.startswith('FAIL') for s in log):
        raise ValueError(filename)
    return {s.split()[1]: list(map(int, s.split()[2:])) for s in log if s.startswith('TRACE ')}


def display(rgb):
    """Use Nerion's fixed filmic transform and sRGB transfer for the Cycles EXR."""
    x = np.clip(rgb, 0, 1e4)
    x = np.minimum(1, x*(2.51*x+0.03)/(x*(2.43*x+0.59)+0.14))
    return np.rint(255*np.where(x <= 0.0031308, x*12.92, 1.055*x**(1/2.4)-0.055)).astype('uint8')


def error(a, b):
    """Report RGB MAE and pixel-wise maximum channel error without masking backgrounds."""
    delta = np.abs(a.astype('int16')-b.astype('int16'))
    peak = delta.max(axis=2)
    return dict(mae=round(float(delta.mean()), 6), p95=float(np.percentile(peak, 95)),
                changed=int((peak > 0).sum()), above8=round(float((peak > 8).mean()), 7))


def save(name, key, rgb):
    """Save full-resolution PNG data for the local viewer."""
    Image.fromarray(rgb).save(images/f'{name}-{key}.png', compress_level=2)


def linear(name, folder, size):
    """Fail on incomplete HDR, unbounded coverage or invalid color channels."""
    data = np.fromfile(root/folder/f'{name}.rgba32f', '<f4').reshape(size[1], size[0], 4)
    if not np.isfinite(data).all() or data[:, :, 3].min() < 0 or data[:, :, 3].max() > 1:
        raise ValueError(f'{name} invalid {folder}')
    return data


def compare(name, pair, log, samples, reference_spp, size):
    """Verify the budget and independent display conversion, retaining over-range highlights."""
    source, target = pair
    backend, gpu, paths = log[name]
    if paths != size[0]*size[1]*samples:
        raise ValueError(f'{name} unexpected path count')
    meta = json.loads((root/target/f'{name}.json').read_text())
    if meta['spp'] != reference_spp or meta.get('bounces', 4) != (0 if source == 'direct' else 4):
        raise ValueError(f'{name} wrong reference settings')
    a = linear(name, source, size)
    b = linear(name, target, size)
    actual = np.asarray(Image.open(root/source/f'{name}.ppm'))
    if np.max(np.abs(display(a[:, :, :3]).astype('i')-actual)) > 1:
        raise ValueError(f'{name} display curve')
    expected = display(b[:, :, :3])
    stats = error(actual, expected)
    stats.update(backend=backend, gpu=bool(gpu), paths=paths,
                 hdr_mae=float(np.abs(a[:, :, :3]-b[:, :, :3]).mean(dtype='d')),
                 mean_tracer=float(a[:, :, :3].mean(dtype='d')),
                 mean_cycles=float(b[:, :, :3].mean(dtype='d')))
    save(name, source, actual)
    save(name, target, expected)
    diff = np.abs(actual.astype('int16')-expected.astype('int16'))
    save(name, source+'-diff', np.minimum(255, diff*4).astype('uint8'))
    return stats, a, actual


native = load_log('native.log', ids)
host = load_log('reference-cpu.log', ids)
high = load_log('hi.log', (root/'highids').read_text().splitlines())
direct = load_log('direct.log', (root/'directids').read_text().splitlines())
if len(ids) != 79 or len(ids) != len(set(ids)) or set(ids) != set(old):
    raise ValueError('Scene inventory changed')

for index, name in enumerate(ids, 1):
    info = json.loads((root/'cycles'/f'{name}.json').read_text())
    size = info['width'], info['height']
    stats, hdr, actual = compare(name, ('native', 'cycles'), native, 16, 32, size)
    cpu_hdr = linear(name, 'cpu', size)
    cpu = np.asarray(Image.open(root/'cpu'/f'{name}.ppm'))
    if host[name] != [1, 0, stats['paths']] or np.max(abs(display(cpu_hdr[:, :, :3]).astype('i')-cpu)) > 1:
        raise ValueError(f'{name} CPU check failed')
    save(name, 'cpu', cpu)
    web = Image.open(root/'audit/reference'/f'{name}.png')
    web.save(images/f'{name}-three.png', compress_level=2)
    info.update(id=name, number=index, comparison=stats, cpu=error(actual, cpu),
                cpu_hdr_mae=float(abs(hdr[:, :, :3]-cpu_hdr[:, :, :3]).mean(dtype='d')),
                cpu_alpha_mae=float(abs(hdr[:, :, 3]-cpu_hdr[:, :, 3]).mean(dtype='d')),
                packet=digest(root/'packets'/f'{name}.nxr'), capture=audit[name])
    info['same_input'] = info['packet'] == old[name]['digest']
    info['input_hash'] = digest(root/'native'/f'{name}.rays')
    if name in high:
        if digest(root/'hi'/f'{name}.rays') != info['input_hash']:
            raise ValueError('Changed geometry')
        info['high'] = compare(name, ('hi', 'hicycles'), high, 128, 128, size)[0]
    if name in direct:
        info['direct'] = compare(name, ('direct', 'directcycles'), direct, 64, 64, size)[0]
    coverage = np.abs(actual.astype('i')-actual[0, 0]).max(axis=2)
    info['contrast_pixels'] = int((coverage > 5).sum())
    incomplete = set(info['flags']) - {'phong', 'pbr', 'alpha', 'ibl'}
    if not info['triangles'] or info['contrast_pixels'] < 100:
        info['scope'] = '不足'
    elif incomplete or name.startswith(('webgl_postprocessing_', 'css')) or audit[name]:
        info['scope'] = '局部'
    else:
        info['scope'] = '主体'
    rows.append(info)

(out/'metrics.json').write_text(json.dumps(rows, indent=2, ensure_ascii=False))


def strip(name, columns, group='base'):
    """Link all thumbnails to the original PNG, including the extra controls."""
    tiles = []
    for key, title in columns:
        url = f'images/{name}-{key}.png'
        tiles.append(f'<a href="{url}" target="_blank"><span>{title}</span>'
                     f'<img loading="lazy" src="{url}" alt="{name} {title}"></a>')
    return f'<div class="{group}">' + ''.join(tiles) + '</div>'


def metrics(s):
    """Use the entire frame without adjusting exposure or aligning objects."""
    return (f'MAE <b>{s["mae"]:.3f}</b>　P95 {s["p95"]:.0f}　'
            f'最大通道差 &gt; 8 的像素 {s["above8"]:.2%}　线性 RGB MAE {s["hdr_mae"]:.5f}')


labels = {'phong': 'Phong → GGX 近似', 'pbr': 'PBR → Principled', 'alpha': '透明覆盖',
          'no-triangles': '无三角面', 'extended': '部分材质功能未转换', 'ibl': '环境贴图重采样',
          'spot': '聚光锥近似', 'omitted': '有绘制未参与光追'}
scope = [r for r in rows if r['scope'] != '不足']
scores = [r['comparison']['mae'] for r in scope]
page = ['''<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Nerion Tracer × Cycles · 79 场景逐图对照</title>
<style>
*{box-sizing:border-box}body{margin:0;background:#101418;color:#eff4f7;font:15px/1.65 system-ui;font-variant-numeric:tabular-nums}
main,header,nav{padding:1.2rem 3vw}main{padding-top:0}header{background:#171e25}h1{font-size:clamp(22px,3vw,42px);margin:.3em 0}
p,summary,span{color:#b4c3d1}a{color:#95d3ff;text-decoration:none}b{color:#dbeaf5}a:hover span,a:hover{color:white}
header p{margin:.45em 0}nav{position:sticky;top:0;z-index:2;display:flex;align-items:center;gap:10px;flex-wrap:wrap;background:#101418f5;border-bottom:1px solid #34434f;padding-block:12px}
input,select,button{background:#1c2834;color:white;border:1px solid #475769;padding:.55em .85em;border-radius:6px;font:inherit}
section{padding:1.5rem 0;border-bottom:1px solid #3b4953;scroll-margin-top:6rem}h2{font-size:17px;overflow-wrap:anywhere;margin:0;color:#aedaff}
small{font-size:13px;color:#9edfcc}section[data-s="不足"] small{color:#ffb979}section[data-s="局部"] small{color:#e9ce91}
.base,.extra{display:grid;grid-template-columns:repeat(5,1fr);gap:9px}.extra{grid-template-columns:repeat(3,1fr);margin-top:10px}
span{display:block;font-size:13px}img{width:100%;display:block;aspect-ratio:640/432;object-fit:contain;background:#090b10;margin-top:4px}
section p{margin:.4rem 0 .8rem}summary,button{cursor:pointer}details{margin-top:8px}
@media(max-width:950px){.base,.extra{grid-template-columns:repeat(2,1fr)}nav{position:relative}input{max-width:60%}}
</style><header><small>NERION　/　离线路径追踪　·　Apple M4　·　Blender 5.1.2</small>
<h1>Tracer 与 Cycles　/　79 个场景</h1>''']
groups = {key: sum(r['scope'] == key for r in rows) for key in ('主体', '局部', '不足')}
gpu_count = sum(r['comparison']['gpu'] for r in rows)
page.append(f'''<p>主体对照 {groups['主体']}　·　局部对照 {groups['局部']}　·　证据不足 {groups['不足']}　｜　前两组 {len(scores)} 项等权平均 MAE
<b>{np.mean(scores):.3f}</b>，中位数 <b>{np.median(scores):.3f}</b>。分组只说明覆盖范围，不表示通过。</p>
<p>Tracer 和 CPU 各 16 SPP，Cycles 32 SPP。均为 4 次反弹，关闭降噪。另有 {len(high)} 组 128 SPP 和 {len(direct)} 组仅直接光，均在对应场景下方展开。</p>
<details><summary>如何读图与判断正确性　·　测试记录和完整数值</summary>
<p>同一份 r187 场景快照，Tracer 输出来自 RenderAsync。Cycles 使用相同世界空间三角形、相机及转换后的材质和灯光独立积分。
两者共用几何准备阶段，无法独立验证形变、剔除或采集是否准确。Three.js 图仅辅助核对缺失内容，不参与量化。
本次有 {sum(r['same_input'] for r in rows)} 项快照哈希与旧图集相同。</p>
<p>主运行选择 Metal 原生光追，{gpu_count} 项设备积分，{len(rows)-gpu_count} 项主机积分。另跑全部 CPU 基准。对每次输出检查帧大小、路径数、线性像素和 Alpha 范围，独立核对显示转换。
RGB 用 Tracer 固定 filmic 曲线再转 sRGB，全图逐通道取绝对差均值，范围 0–255。P95 为每像素最大通道差的第 95 百分位。差异图为绝对差乘四，亮部截断。没有调整曝光或位置。背景占比会降低全图均值。</p>
<p>无三角面或与左上角通道差超过 5 的像素少于 100，标为证据不足。缺少绘制、采集限制、屏幕效果或未完整转换的材质标为局部。
主体组仍存在 BSDF 和采样差异。局部组仅用于定位问题。共面 SVG 的命中顺序、密集几何高光、低采样噪声仍需核对。</p>
<p><a href="metrics.json">逐场景 JSON</a>　<a href="cpu.log">CPU 自测</a>　<a href="metal-compute.log">Metal Compute 自测</a>　<a href="metal-native.log">Metal 原生自测</a>　<a href="native.log">主运行日志</a>　<a href="reference-cpu.log">CPU 回放日志</a>　<a href="cycles.log">Cycles 日志</a></p></details></header>
<nav><input type="search" placeholder="搜索场景名或编号"><select id="scope"><option value="">全部范围</option><option>主体</option><option>局部</option><option>不足</option></select>
<select id="sort"><option value="n">原顺序</option><option value="e">Cycles 差异最大</option><option value="c">CPU 差异最大</option></select>
<button onclick="window.scrollTo(0,0)">回到顶部</button><span id="count">79 / 79</span></nav><main>''')
for r in rows:
    name, s = r['id'], r['comparison']
    note = [labels.get(a, a) for a in r['flags']] + r['capture']
    if 'postprocessing' in name:
        note.append('不含最终后处理')
    if name.startswith('css'):
        note.append('不含 DOM 叠加')
    if r['contrast_pixels'] < 100:
        note.append('近纯色')
    if name == 'webgl_loader_svg':
        note.append('共面图层，命中顺序待查')
    mode = 'GPU 积分' if s['gpu'] else '主机积分'
    page.append(f'''<section id="{name}" data-s="{r['scope']}" data-n="{r['number']}" data-e="{s['mae']}" data-c="{r['cpu']['mae']}">
<h2><a href="#{name}">{r['number']:02d}　{name}</a>　<small>{r['scope']}　{r['triangles']:,} 面　跳过 {r['skipped']} 项</small></h2>
<p>{metrics(s)}　CPU 对主运行 MAE {r['cpu']['mae']:.3f}</p>''')
    page.append(strip(name, [('three', 'Three.js r187 · 采集参考'), ('native', 'Tracer · '+mode),
                             ('cycles', 'Cycles · 32 SPP'), ('native-diff', 'Tracer 与 Cycles · 差异 ×4'),
                             ('cpu', 'Tracer · 纯 CPU')]))
    page.append('<p>'+html.escape('　·　'.join(note + ['与上轮输入相同' if r['same_input'] else '本轮重新采集，输入已变']))+'</p>')
    for key, source, target, caption in [('high', 'hi', 'hicycles', '双方 128 SPP'),
                                        ('direct', 'direct', 'directcycles', '仅直接光 · 双方 64 SPP')]:
        if key in r:
            page.append(f'<p><b>{caption}</b>　{metrics(r[key])}</p>')
            page.append(strip(name, [(source, 'Tracer'), (target, 'Cycles'), (source+'-diff', '差异 ×4')], 'extra'))
    page.append('</section>')
page.append('''</main><script>
const main=document.querySelector('main'),list=[...main.children],search=document.querySelector('input');
const sort=document.querySelector('#sort'),scope=document.querySelector('#scope');
function refresh(){
 let n=0;
 for(const e of list.sort((a,b)=>sort.value==='n'?a.dataset.n-b.dataset.n:b.dataset[sort.value]-a.dataset[sort.value])){
  e.hidden=(scope.value && e.dataset.s!==scope.value)||!e.querySelector('h2').textContent.toLowerCase().includes(search.value.trim().toLowerCase());
  if(!e.hidden)n++;main.append(e);
 }
 document.querySelector('#count').textContent=n+' / '+list.length;
}
search.oninput=sort.onchange=scope.onchange=refresh;
</script></html>''')
(out/'index.html').write_text(''.join(page), encoding='utf8')
