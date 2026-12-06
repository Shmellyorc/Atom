import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { mkdir, readFile, readdir, rename, writeFile } from "node:fs/promises";
import { join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { build } from "esbuild";

const here = fileURLToPath(new URL(".", import.meta.url));
const root = resolve(here, "../..");
const [wasmBuild] = process.argv.slice(2);
if (!wasmBuild) throw new Error("Usage: npm run stage -- /path/to/wasm/build");
const emscripten = execFileSync("em-config", ["EMSCRIPTEN_ROOT"], { encoding: "utf8" }).trim();
const assets = join(here, "assets");
const runtimeFiles = ["atom.mjs", "atom.wasm"];
const runtimeContents = await Promise.all(runtimeFiles.map((name) => readFile(join(wasmBuild, name))));
const hash = createHash("sha256");
for (const file of runtimeContents) hash.update(createHash("sha256").update(file).digest());
const version = `runtime-${hash.digest("hex")}`;
await mkdir(assets, { recursive: true });

const editor = await build({
  absWorkingDir: here,
  entryPoints: ["editor.mjs"],
  outfile: join(assets, "editor.mjs"),
  bundle: true,
  minify: true,
  format: "esm",
  target: "es2022",
  metafile: true,
  legalComments: "inline",
});

const notices = [
  ["Atom", join(root, "LICENSE")],
  ["Emscripten", join(emscripten, "LICENSE")],
  ["musl libc", join(emscripten, "system/lib/libc/musl/COPYRIGHT")],
  ...["BDWGC", "PCRE2", "PCG", "PCG-notice", "utf8proc", "xxHash", "yyjson", "LLVM-compiler-rt"]
    .map((name) => [name, join(root, "licenses", name + ".txt")]),
];
const packages = new Set(Object.keys(editor.metafile.inputs)
  .map((path) => path.match(/^node_modules\/(?:@[^/]+\/)?[^/]+/)?.[0]).filter(Boolean));
for (const name of [...packages].sort()) {
  const dir = join(here, name);
  const files = (await readdir(dir)).filter((file) => /^(licen[cs]e|notice)(\.|$)/i.test(file)).sort();
  if (!files.length) throw new Error(`No license file found for ${name}`);
  notices.push(...files.map((file) => [name.slice("node_modules/".length), join(dir, file)]));
}
const contents = await Promise.all(notices.map(async ([name, file]) =>
  `===== ${name} =====\n\n${(await readFile(file, "utf8")).trimEnd()}\n`));
await writeFile(join(assets, "THIRD-PARTY-NOTICES.txt"), contents.join("\n"));
const runtime = join(assets, version);
await mkdir(runtime, { recursive: true });
await Promise.all(runtimeFiles.map((name, i) => writeFile(join(runtime, name), runtimeContents[i])));
const pending = join(assets, `runtime.${process.pid}.tmp`);
await writeFile(pending, `export default new URL("./${version}/atom.mjs", import.meta.url);\n`);
await rename(pending, join(assets, "runtime.mjs"));
