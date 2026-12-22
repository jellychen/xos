// Run with ui_js. The board uses the original independent SVG layers at design scale.
function CreateWorkspace() {
    const Make = UI.CreateElement;
    const width = 1920;
    const height = 1080;
    const artboard = Make("Flex", {
        id: "blender", position: "absolute", left: 0, top: 0, width, height,
        background: "#161616", "transform-origin": "0px 0px"
    });

    function Place(tag, id, left, top, width, height, properties = {}) {
        return artboard.AppendChild(Make(tag, {
            id, position: "absolute", left, top, width, height, ...properties
        }));
    }

    function Layer(id, x, y, w, h) {
        return Place("SvgView", id, x, y, w, h, {
            src: "../figma/assets/blender-" + id + ".svg"
        });
    }

    Layer("workspace", 0, 0, 1920, 41);
    Layer("viewport", 0, 41, 1583, 887);
    const cube = Layer("cube", 700, 379, 182, 200);
    Layer("tools", 0, 41, 1583, 395);
    Layer("timeline", 0, 932, 1583, 114);
    const head = Place("Flex", "playhead", 34, 972, 40, 74);
    head.AppendChild(Make("SvgView", {
        width: 40, height: 74, src: "../figma/assets/blender-playhead.svg"
    }));

    // Both SVGs already contain the first frame. Preserve that artwork at rest.
    const digits = {
        position: "absolute", visible: false, "text-align": "center",
        "text-color": "#e5e5e5", "font-size": 16
    };
    const badge = head.AppendChild(Make("Label", {
        ...digits, id: "frame-badge", left: 4, top: 5, width: 32, height: 20,
        background: "#4772b3"
    }));
    const readout = Place("Label", "current-frame", 1218, 940, 47, 23, {
        ...digits, background: "#545454"
    });
    Layer("outliner", 1587, 41, 333, 334);
    Layer("properties", 1587, 379, 333, 667);
    Layer("footer", 0, 1050, 1920, 30);

    // Transparent native buttons keep keyboard activation and pointer capture while
    // the SVGs supply the artwork. Pointer coordinates are local to each button.
    function Control(id, label, x, y, w, h, cursor = "pointer") {
        return Place("Button", id, x, y, w, h, {
            opacity: 0, cursor, "accessibility-label": label
        });
    }

    function Drag(button, Begin, Move) {
        let active = false;
        button.On("pointer-down", ({value}) => {
            active = true;
            Begin(value);
        });
        button.On("pointer-move", ({value}) => {
            if (active) Move(value);
        });
        button.On("pointer-up", ({value}) => {
            if (active) Move(value);
            active = false;
        });
        button.On("pointer-cancel", () => { active = false; });
    }

    const Clamp = (v, min, max) => Math.max(min, Math.min(max, v));
    const Translate = (x, y) => "translate(" + x + "px, " + y + "px)";
    const canvas = Control("move", "Move cube", 0, 130, 1510, 792, "grab");
    let anchor;
    Drag(canvas, point => {
        const {x, y} = cube.translation;
        anchor = {x: point.x - x, y: point.y - y};
    }, point => {
        if (!cube.visible) return;
        const dx = Clamp(point.x - anchor.x, -680, 680);
        const dy = Clamp(point.y - anchor.y, -240, 340);
        cube.SetAttribute("transform", Translate(dx, dy));
    });

    const hidden = Place("SvgView", "hidden", 1846, 175, 36, 30, {
        visible: false,
        svg: '<svg xmlns="http://www.w3.org/2000/svg" width="36" height="30">' +
             '<path d="M7 6L29 24" stroke="#202941" stroke-width="6"/>' +
             '<path d="M7 6L29 24" stroke="#dce6f2" stroke-width="2"/></svg>'
    });
    Control("eye", "Toggle cube visibility", 1846, 175, 36, 30).On("click", () => {
        cube.visible = !cube.visible;
        hidden.visible = !cube.visible;
        canvas.enabled = cube.visible;
    });

    // Native display-paced animation. Seeking uses elapsed time within a single
    // traversal, so scrubbing and reversing do not require a JavaScript timer.
    const travel = 1473;
    const cycle = 8000;
    const frameCount = 250;
    const step = travel / (frameCount - 1);
    let current = 1;
    function ShowFrame(x) {
        const frame = 1 + Math.round(Clamp(x, 0, travel) / step);
        if (frame === current) return;
        if (frame !== 1) badge.textContent = readout.textContent = String(frame);
        if (frame === 1 || current === 1) badge.visible = readout.visible = frame !== 1;
        current = frame;
    }
    head.On("animation-update", () => ShowFrame(head.translation.x));

    let motion;
    let direction = 0;
    function PauseIcon(id, x) {
        return Place("SvgView", id, x, 937, 28, 29, {
            visible: false,
            svg: '<svg xmlns="http://www.w3.org/2000/svg" width="28" height="29">' +
                 '<rect width="28" height="29" fill="#4772b3"/>' +
                 '<path d="M10 7V22 M18 7V22" stroke="white" stroke-width="4"/></svg>'
        });
    }
    const reverseIcon = PauseIcon("reverse-active", 801);
    const playIcon = PauseIcon("play-active", 830);
    function Pause() {
        if (motion) motion.Pause();
        playIcon.visible = reverseIcon.visible = false;
    }
    function Seek(x) {
        if (motion) motion.Stop();
        motion = null;
        direction = 0;
        Pause();
        head.SetAttribute("transform", Translate(Clamp(x, 0, travel), 0));
        ShowFrame(x);
    }
    function Play(sign) {
        if (motion && direction === sign && !motion.IsPaused()) {
            Pause();
            return;
        }
        if (motion && direction === sign) {
            motion.Resume();
        } else {
            const position = Clamp(head.translation.x, 0, travel);
            if (motion) motion.Stop();
            direction = sign;
            const origin = sign > 0 ? 0 : travel;
            head.SetAttribute("transform", Translate(origin, 0));
            motion = head.Animate("x(" + (travel - origin) + ") duration(" + cycle + ") ease(linear) loop()");
            motion.SeekMs(Math.round(cycle * Math.abs(position - origin) / travel));
        }
        playIcon.visible = sign > 0;
        reverseIcon.visible = sign < 0;
    }
    const Scrub = point => Seek(point.x - 20);
    Drag(Control("scrub", "Scrub timeline", 34, 968, 1514, 78, "ew-resize"), Scrub, Scrub);

    const transport = [
        ["start", "First frame", () => Seek(0)],
        ["previous", "Step backward", () => Seek(head.translation.x - step)],
        ["reverse", "Play backward or pause", () => Play(-1)],
        ["play", "Play forward or pause", () => Play(1)],
        ["next", "Step forward", () => Seek(head.translation.x + step)],
        ["end", "Last frame", () => Seek(travel)]
    ];
    transport.forEach(([id, label, action], i) => {
        Control(id, label, 742 + i * 29, 933, 29, 35).On("click", action);
    });

    const page = Make("Viewport", {background: "#161616"}, artboard);
    page.On("resize", () => {
        const box = page.bounds;
        const scale = Math.min(box.width / width, box.height / height);
        if (scale <= 0) return;
        const x = (box.width - width * scale) / 2;
        const y = (box.height - height * scale) / 2;
        artboard.SetAttribute("transform", Translate(x, y) + " scale(" + scale + ")");
    });
    return page;
}

UI.OpenWindow(CreateWorkspace(), {title: "Blender  /  XOS JavaScript", width: 1280, height: 720});
