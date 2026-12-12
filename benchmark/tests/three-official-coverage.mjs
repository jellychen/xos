/**
 * @file three-official-coverage.mjs
 * @brief Account for missing fixtures, captures and measured pixels independently.
 */

/**
 * @brief Count only executed comparisons with actual per-frame evidence.
 * @param {object[]} rows Scoped audit rows including unimplemented and unselected examples.
 * @param {string[]} backends Requested GPU backends in capture order.
 * @param {boolean} pixelsOnly Whether timing and spatial quality were intentionally omitted.
 * @return {object} Independent backend counts and totals for this selection.
 */
export function OfficialCoverage(rows, backends, pixelsOnly) {
    const measured = rows.filter(row => row.native);
    const missing = rows.filter(row => row.visualStatus === "missing-native-fixture").length;
    const compared = (row, backend, index) => row.native.captures[index]?.passed &&
        row.native.pixelsByBackend[backend]?.frames?.length > 0;
    const byBackend = check => Object.fromEntries(backends.map((backend, index) => [
        backend, measured.filter(row => check(row, backend, index)).length,
    ]));
    /*
     * The global verdict requires every requested backend. Never use it to
     * score a single device, since a different backend may have failed.
     */
    const hasPixels = (row, backend, index) => row.referencePassed && compared(row, backend, index) &&
        row.native.pixelsByBackend[backend].passed;
    return {
        nativeImplemented: measured.length,
        missingNativeComparison: rows.length - measured.length,
        missingNativeFixture: missing,
        notSelected: rows.length - measured.length - missing,
        comparedOnAllBackends: measured.filter(row =>
            backends.every((backend, index) => compared(row, backend, index))).length,
        comparedByBackend: byBackend(compared),
        nativePixelsPassedByBackend: byBackend(hasPixels),
        passedByBackend: byBackend((row, backend, index) => hasPixels(row, backend, index) &&
            (row.native.skin?.passed ?? true) &&
            (row.native.baseline?.passedByBackend[backend] ?? true) &&
            (pixelsOnly || (row.native.performanceByBackend[backend] === "passed" &&
                row.native.qualityByBackend[backend] === "improved"))),
    };
}

/**
 * @brief List each backend's actual comparison state alongside the saved frame links.
 * @param {object[]} rows Scoped examples in the order of the official manifest.
 * @param {string[]} backends Renderer IDs in capture order.
 * @return {string} Markdown table with all omissions listed after the measured entries.
 */
export function OfficialImageIndex(rows, backends) {
    const coverage = OfficialCoverage(rows, backends, true);
    const lines = ["# Three.js r187 与 Nerion 画面对照", "",
        `范围内共 ${rows.length} 项，本次在所有指定后端完成逐帧对照 ${coverage.comparedOnAllBackends} 项。` +
        `尚缺原生场景 ${coverage.missingNativeFixture} 项，本次未选中 ${coverage.notSelected} 项。`, "",
        `每张图上排依次为 Three.js、${backends.join("、")}。下排为各后端的绝对 RGB 差放大 8 倍。` +
        "表格按后端单独判断像素是否通过。出图和像素通过分开统计。", "",
        "| 官方示例 | " + backends.join(" | ") + " | 对比图 |",
        "| --- | " + backends.map(() => "---").join(" | ") + " | --- |"];
    for (const row of rows.filter(result => result.native)) {
        const links = row.native.images?.frames?.map(frame =>
            `[第 ${frame.frame} 帧](${row.id}/${frame.comparison})`).join(" · ");
        const states = backends.map((backend, index) => {
            if (!row.native.captures[index]?.passed) return "出图失败";
            if (!row.referencePassed) return "原页未通过";
            const result = row.native.pixelsByBackend[backend];
            if (!result?.frames?.length) return "缺少对照";
            return result.passed ? "通过" : "超差";
        });
        lines.push(`| ${row.id} | ${states.join(" | ")} | ${links ?? "图像导出失败"} |`);
    }
    lines.push("", "## 待对照", "");
    for (const row of rows.filter(result => !result.native)) {
        const status = row.visualStatus === "not-selected" ? "本次未选中" : "缺少原生场景";
        lines.push(`- ${row.id}（${status}${row.referencePassed ? "" : "，原页未通过"}）`);
    }
    return lines.join("\n") + "\n";
}
