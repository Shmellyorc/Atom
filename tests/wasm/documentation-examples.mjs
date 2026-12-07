import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { readFile } from "node:fs/promises";
import { resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { sourceBytes } from "../../website/playground/limits.mjs";
import { openRuntime } from "../../website/playground/runtime.mjs";

const [build] = process.argv.slice(2);
if (!build) throw new Error("Usage: node tests/wasm/documentation-examples.mjs WASM_BUILD");

const root = new URL("../../", import.meta.url);
const playground = new URL("website/playground/index.html", root);
const approved = JSON.parse(await readFile(new URL("website/learn/playground_examples.json", root)));
const docs = execFileSync("git", ["ls-files", "-z", "--", "website"], {
  cwd: fileURLToPath(root), encoding: "utf8",
}).split("\0").filter((path) => path.endsWith(".html"));
const programs = new Map();
let links = 0;
let references = 0;
for (const path of docs) {
  const page = new URL(path, root);
  const html = await readFile(page, "utf8");
  const sourceBlocks = [...html.matchAll(/<pre\b[^>]*>\s*<code\b[^>]*\bdata-language="atom"/g)];
  const captions = /<figcaption\b[^>]*>((?:(?!<\/figcaption>)[\s\S])*)<\/figcaption>\s*<pre\b[^>]*>\s*<code\b[^>]*\bdata-language="atom"/g;
  const atomToolbars = [...html.matchAll(captions)];
  assert.equal(atomToolbars.length, sourceBlocks.length, `Missing Atom code toolbar on ${path}`);
  for (const [, caption] of atomToolbars) {
    const actions = [...caption.matchAll(/<a class="[^"]*\bplayground-example\b[^"]*" href="([^"]+)"/g)];
    assert.equal(actions.length, 1, `Each Atom block needs one Playground link on ${path}`);
    const url = new URL(actions[0][1], page);
    const text = new URLSearchParams(url.hash.slice(1)).get("source");
    url.hash = "";
    assert.equal(url.href, playground.href, path);
    assert.ok(text, path);
    sourceBytes(text);
    const digest = createHash("sha256").update(text).digest("hex");
    if (Object.hasOwn(approved, digest)) {
      programs.set(digest, { text, path, output: approved[digest] });
      links++;
    } else {
      references++;
    }
  }
}
assert.deepEqual([...programs.keys()].sort(), Object.keys(approved).sort());

const runtime = await openRuntime(pathToFileURL(resolve(build, "atom.mjs")));
for (const { text, path, output } of programs.values()) {
  const result = await runtime.run(sourceBytes(text));
  assert.equal(result.status, 0, `${path}: ${result.message}`);
  if (output === null) {
    assert.ok(result.output.trim(), `No visible output on ${path}`);
  } else {
    assert.equal(result.output, output, `Unexpected output on ${path}`);
  }
}
console.log(`All ${links} website links passed expected behavior for ${programs.size} unique Atom programs`);
console.log(`All ${links + references} Atom source blocks link to the Playground`);
