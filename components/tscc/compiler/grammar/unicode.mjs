/**
 * @file unicode.mjs
 * @brief Freeze ECMAScript Unicode properties as sorted half-open C++ ranges.
 */
import { execFileSync } from "node:child_process";
import { fileURLToPath } from "node:url";
import { writeFileSync } from "node:fs";

const tables = [];
for (const [name, property] of [["Start", /\p{ID_Start}/u], ["Continue", /\p{ID_Continue}/u]]) {
    let active = false;
    const limits = [];
    for (let scalar = 128; scalar <= 0x10ffff; ++scalar) {
        const next = property.test(String.fromCodePoint(scalar));
        if (next !== active) {
            limits.push("0x" + scalar.toString(16));
            active = next;
        }
    }
    const lines = [];
    for (let i = 0; i < limits.length; i += 8) {
        lines.push("    " + limits.slice(i, i + 8).join(", ") + ",");
    }
    tables.push([
        "/**",
        " * @brief Alternating inclusive starts and exclusive ends of non-ASCII ID_" + name + ".",
        " */",
        "inline constexpr char32_t k" + name + "[] = {",
        ...lines,
        "};",
    ].join("\n"));
}
const output = new URL("../lexical/lex-unicode.h", import.meta.url);
writeFileSync(output, [
    "/**",
    " * @file lex-unicode.h",
    " * @brief Unicode " + process.versions.unicode + " identifier properties from grammar/unicode.mjs.",
    " */", "", "#ifndef TSCC_LEXICAL_LEX_UNICODE_H", "#define TSCC_LEXICAL_LEX_UNICODE_H", "",
    "namespace XOS::TSCC::Detail {", "", tables.join("\n\n"), "", "}", "", "#endif", "",
].join("\n"));
execFileSync(process.env.CLANG_FORMAT ?? "clang-format", ["-i", fileURLToPath(output)]);
