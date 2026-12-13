"""Associate measured r187 differences with the specific stages in the stock examples."""

import re


# These are limitations of a single submission, including cases where the raw pass happens to match.
NOTES = {
    "worker_offscreencanvas": "主线程和 Worker 分别提交，回放只捕获了主线程的场景。需隔离材质采样误差与两画布的时钟差。",
    "performance": "单次提交仍有材质贴图未提取。端间误差还需排查纹理格式、mip 与实例边缘覆盖。",
    "buffergeometry_glbufferattribute": "直接读取 GPU 顶点缓冲的时间和点覆盖率都会影响结果。该例新旧参考帧内容不同，不能把跨次误差变化解释成回归根因。",
    "shaders_sky": "由原始大气参数重建晴空，缺少原页噪声云、立方体捕获和环境球反射细节。",
    "panorama_equirectangular": "4096×2048 全景原图超过旧版单张纹理限制，原回放把球体画成纯色。本轮已保留原始像素和 UV。",
    "animation_keyframes": "原先天空被当作实色几何且预过滤目标为空。已用太阳方向和散射参数重建晴空，程序云层、部分贴图和原始环境预过滤仍有差别。",
    "animation_skinning_ik": "镜面材质要采样动态立方体目标，骨骼姿态快照不包含那次离屏更新。",
    "batch_lod_bvh": "需要核对当前 LOD 的多绘制区间、BVH 可见性及环境预过滤。近纯色时不能据此裁定材质正确。",
    "camera": "左右视口使用不同相机并显示辅助线。回放只选一次提交，丢失另一半和裁剪范围。",
    "camera_array": "ArrayCamera 的每个子相机有自己的矩阵和 viewport。单相机回放不保留 36 个视口，应以分视口固定姿态为准。",
    "camera_logarithmicdepthbuffer": "多画布并排展示深度精度。单视口没有复制视图偏移和对数深度写入。",
    "clipping_stencil": "截面依赖模板缓冲的加减及绘制顺序，回放没有执行封口模板流程。",
    "depth_texture": "页面先写深度，再将深度纹理可视化。最后的全屏面片没有独立的颜色贴图。",
    "effects_anaglyph": "左右眼分别离屏渲染，再按颜色矩阵混合红青通道。回放只抽取一只眼睛，立方体背景和反射改善后仍缺双眼合成。",
    "effects_ascii": "页面最后按亮度生成 DOM 字符。原始场景即使匹配，也没有验收字符层。",
    "effects_parallaxbarrier": "左右眼按屏幕列交替选择。单次相机提交缺少双目交织。",
    "effects_stereo": "双眼使用偏轴投影和各自的半屏视口。重建普通相机时没有保留偏轴矩阵、左右裁剪和完整合成。",
    "framebuffer_texture": "画面中心的局部复制来自上一阶段的帧缓冲，普通 map 无法提供这份内容。",
    "geometries": "多个曲面使用同一纹理和光照。需要分开验证各向异性过滤、细分曲面高光和轮廓覆盖率。",
    "geometry_convex": "凸包包含半透明正反面、线和点。需拆分不透明深度、透明排序及各个面的混合顺序。",
    "geometry_extrude_splines": "管面和挤出面在同一轨迹交叠。需检查大量贴近表面的深度竞争、三角形覆盖率和背面剔除，尚未证明具体驱动原因。",
    "geometry_nurbs": "曲面与控制线并存，需分别渲染细线和带纹理曲面以区分采样误差与光照差。",
    "instancing_morph": "每个实例使用独立的 morphTexture。仅导出实例矩阵和颜色会丢失每实例变形。",
    "interactive_points": "点尺寸由额外顶点属性控制。回放只携带全局点大小，无法重放悬停点的尺寸程序。",
    "lensflares": "光晕在渲染回调内测试遮挡并叠加精灵。遍历可见节点不能记录这些额外绘制。",
    "lines_dashed": "虚线依赖沿线累计距离。需要核对每段的相位、端点和多重采样覆盖，尤其是周期交界处。",
    "lights_spotlight": "聚光灯的投影纹理与普通表面贴图不同，回放只携带聚光锥、位置和颜色。",
    "lightprobes": "探针网格需要按世界坐标插值多组 SH，单个 LightProbe 无法代替网格。",
    "lightprobes_complex": "多组探针的空间权重和可见性没有随几何输入导出。",
    "lightprobes_sponza": "探针网格的间接光和多阶段更新均未还原。检查几何数量，避免把加载中的辅助场景当作最终场景。",
    "loader_3dtiles": "瓦片采用异步分级加载，多次提交时可能只抓到由着色器生成的辅助层。需要以瓦片加载完成事件固定相机。",
    "loader_collada_kinematics": "关节变换与线框辅助对象需要分别检查。不同运行的机械臂相位不能直接相减。",
    "loader_gltf_animation_pointer": "原页依赖远程动画扩展与 Needle 模型。初次加载超时，缓存原版 GLB 后已提交几何。动画指针随时间更新的材质还需固定时间复核。",
    "loader_gltf_progressive_lod": "初次请求三个远端模型超时。使用原始 GLB 后取得初级 LOD，仍需区分动态细节层和后续纹理加载。",
    "loader_ifc": "浏览器报告 /examples/undefined 请求被阻止。页面选取了没有有效 Worker 地址的并行路径。改用同版单线程 WASM 后已提交模型。",
    "loader_mdd": "MDD 动画改变顶点位置。当前仅验证冻结姿态，需要分别核对插值后的法线与三角形朝向。",
    "loader_pcd": "PCD 的细点直径接近像素，需分别核对最小点径、衰减和点中心裁剪。",
    "materials_normalmap_object_space": "原回放将物体空间法线按切线空间解释。已传递法线空间，剩余误差需核对法线变换及采样。",
    "materials_texture_partialupdate": "纹理有 GPU 上的局部写入。源图只反映初始内容，需记录更新区域和提交顺序。",
    "materials_texture_rotation": "旧回放未传 UV 矩阵。固定姿态已传 UV，但原页还请求最大各向异性过滤，当前采样器只带放大、缩小和 mip 设置。",
    "math_orientation_transform": "同时有法线着色及方向辅助对象。需用相同随机目标和旋转时刻核对世界矩阵与面法线。",
    "mesh_batch": "批绘制回退为逐实例展开时需要核对可见列表、每实例颜色、LOD 和透明顺序。",
    "mirror": "两块 Reflector 在绘制前各自更新镜像相机。原先两块都退化成纯色。已接入原生平面反射，仍需复核互相反射、裁剪偏置与反射分辨率。",
    "morphtargets_face": "预过滤环境原本在更新探针之后才请求。修正后还要看压缩面部贴图和 morph 法线，完整姿态另有原生对照。",
    "multiple_elements": "每个 DOM 元素通过独立的 viewport 和 scissor 绘制，单次提交只有一个子区域。",
    "multiple_elements_text": "文字来自动态画布，各元素的裁剪矩形和布局还需要分别还原。",
    "multiple_scenes_comparison": "屏幕分界线两侧使用不同场景，不能用其中一个场景铺满整个目标。",
    "multiple_views": "每个视口有独立背景、相机及清除范围。回放只记录一份相机参数。",
    "points_billboards": "点贴图需要逐点的屏幕坐标、透明混合和裁剪，需对照点精灵 UV、尺寸上限与深度写入。",
    "portal": "左右传送门各自从对面的相机渲染到 256×256 目标。回放丢失两次目标写入，门上的 map 为空。",
    "raycaster_sprite": "精灵的自定义中心未被保存，旋转和缩放仍围绕默认中心。",
    "read_float_buffer": "颜色依赖浮点目标读回和后续可视化。当前重建未传递读回数据与局部区域。",
    "reversed_depth_buffer": "页面比较普通、对数与反向深度。新版回放记录实际启用的反向深度，单次只检验一块画布。其他深度模式和整页合成仍需独立检查。",
    "rtt": "材质采样离屏颜色目标。回放没有执行生产该纹理的前一阶段。",
    "test_memory": "测试在每次提交后释放对象和材质。回放暂留一个对象，不能用来判断资源回收策略。",
    "test_memory2": "页面反复生成着色器与销毁材质，回放只有一次静态提交。",
    "test_wide_gamut": "原页用多色域和裁剪区域。参考被转换到 sRGB，不能作为 P3 输出验收。",
    "buffergeometry_attributes_none": "顶点由 gl_VertexID 生成，无 CPU position 属性。单次回放无输入，已另用原生顶点编号算法做固定姿态验收。",
    "buffergeometry_lines": "原页用顶点颜色形变，回放烘焙位置与法线但没有烘焙颜色形变。",
    "gpgpu_water": "水面高度由 GPU 模拟更新，顶点位移来自计算纹理，静态 position 不含水波。",
    "gpgpu_birds": "位置、速度和朝向来自计算纹理。仅还原原始网格会失去鸟群分布。",
    "gpgpu_protoplanet": "粒子位置与质量来自 GPU 计算状态，常规点缓冲缺少模拟输出。",
    "furnace_test": "均匀白炉是预期参考，不能把纯色直接视为异常。需检查各粗糙度下环境反射能量是否守恒。",
    "css2d_label": "CSS2D 文字在 DOM 中合成，不存在于 WebGL 颜色目标。",
    "css3d_mixed": "页面还叠加 DOM 层。回放只保留 3D 提交，混合与遮挡顺序也需核对。",
    "misc_exporter_exr": "该画面展示 HDR 背景，需核对线性曝光、采样和显示变换，不能用截图判断 EXR 文件是否正确。",
}


FEATURES = {
    "shadow": "投射、接收开关和阴影图参数", "uv": "贴图偏移、重复或旋转矩阵",
    "environment": "环境间接光和预过滤反射", "background": "环境背景",
    "envMap": "材质单独绑定的反射或折射环境", "flatShading": "逐面法线与插值法线",
    "emissiveMap": "自发光贴图，遗漏时整块表面按常量发光", "aoMap": "材质环境遮蔽贴图",
    "alphaMap": "独立透明度贴图", "bumpMap": "凹凸贴图及高度梯度", "displacementMap": "顶点置换贴图",
    "lightMap": "烘焙光照贴图", "matcap": "按观察空间法线采样的 Matcap 贴图",
    "gradientMap": "卡通光照色阶", "specularMap": "高光遮罩", "light": "原回放未序列化的灯光或探针",
    "shader": "自定义着色器被替换为基础材质", "missingMap": "未传递的纹理输入",
    "compile": "onBeforeCompile 注入的程序", "scissor": "视口裁剪", "clipping": "用户裁剪面",
    "alphaToCoverage": "透明度转多重采样覆盖率", "alphaHash": "随机透明度测试",
    "objectNormal": "物体空间法线", "filter": "各向异性过滤", "lightMapProjection": "灯光投影纹理",
    "premultipliedAlpha": "预乘透明度", "blending": "混合方程与因子", "renderOrder": "显式绘制顺序",
    "polygonOffset": "深度偏移", "clearcoat": "清漆层", "sheen": "织物反射", "iridescence": "薄膜干涉",
    "transmissionMap": "透射遮罩", "thicknessMap": "介质厚度贴图", "dispersion": "折射色散",
    "anisotropy": "各向异性反射", "skinning": "蒙皮后的法线和关节姿态", "morph": "形变属性和权重",
    "colorNode": "节点颜色计算", "maskNode": "节点覆盖遮罩", "attributes": "额外实例属性",
    "spriteCenter": "精灵中心", "instanceMorph": "实例形变", "dash": "虚线周期", "dithering": "颜色抖动",
    "backgroundNode": "节点背景", "uvChannel": "UV 通道",
}


def Explain(key, measure):
    """Keep a pipeline observation distinct from the evidence for pixel causality."""
    short = key.removeprefix("webgl_")
    note = NOTES.get(short, "")
    if short in ("buffergeometry_points", "buffergeometry_points_interleaved"):
        note = ("交错字节颜色" if short.endswith("interleaved") else "浮点颜色") + (
            "的 50 万点使用相同种子、雾和点径。两例均出现差异，单独的交错解码不能解释共性。需对照原生点与展开四边形的覆盖规则、深度和点径。")
    if short.startswith("postprocessing"):
        note = "原页有后处理链，单次 render 不重演完整的输入目标、历史缓冲和最终合成。当前数字只评价抽取的那次提交。" + note
    if short.startswith("lines_fat"):
        note = "LineMaterial 用实例端点在屏幕空间展开宽线，回放的基础顶点不包含每段起止点、端帽与虚线距离。"
    if short.startswith(("custom_attributes", "buffergeometry_custom", "buffergeometry_raw", "buffergeometry_attributes_integer")):
        note = "原始顶点程序消费自定义属性，标准 position、normal、uv 和 color 流无法表达完整属性布局。"
    if short.startswith(("volume_", "texture3d", "texture2darray", "rendertarget_texture2darray")):
        note = "需要三维体纹理或数组层及着色器中的采样坐标。现有回放的二维纹理表不携带深度和层索引。"
    if short.startswith(("css3d_", "svg_")) and not note:
        note = "浏览器的文字、路径覆盖及图层合成仅由原生几何近似，需分开检查字体、边缘抗锯齿和层间透明度。"
    pattern = re.compile(r'\b(\w+Pass|\w+Effect|\w+Material|\w+Light|\w+Loader|\w*Texture|\w*Reflector|'
                         r'\w*Camera|\w*RenderTarget|\w*Probe|ShaderMaterial|onBeforeCompile|'
                         r'setScissor|setViewport|setRenderTarget|castShadow|receiveShadow|envMap|'
                         r'environment|background|flatShading|anisotropy|fragmentShader|vertexShader)\b')
    found = {}
    for line, code in measure["source"].items():
        if code.startswith(("//", "*", "import ", "<")):
            continue
        for name in pattern.findall(code):
            found.setdefault(name, int(line))
    return note, found
