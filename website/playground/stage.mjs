import { execFileSync } from "node:child_process";
import { copyFile, mkdir, readFile, readdir, writeFile } from "node:fs/promises";
import { join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { build } from "esbuild";

const here = fileURLToPath(new URL(".", import.meta.url));
const root = resolve(here, "../..");
const [wasmBuild] = process.argv.slice(2);
if (!wasmBuild) throw new Error("Usage: npm run stage -- /path/to/wasm/build");
const emscripten = execFileSync("em-config", ["EMSCRIPTEN_ROOT"], { encoding: "utf8" }).trim();
const assets = join(here, "assets");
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
await Promise.all(["atom.mjs", "atom.wasm"].map((file) =>
  copyFile(join(wasmBuild, file), join(assets, file))));
