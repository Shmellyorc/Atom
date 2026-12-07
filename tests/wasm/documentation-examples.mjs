import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { readFile, writeFile } from "node:fs/promises";
import { resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { sourceBytes } from "../../website/playground/limits.mjs";
import { openRuntime } from "../../website/playground/runtime.mjs";
import { inspectCapabilities } from "./example-capabilities.mjs";

const [build, ...options] = process.argv.slice(2);
if (!build) {
  throw new Error("Usage: node tests/wasm/documentation-examples.mjs WASM_BUILD [--update] [--report=FILE]");
}
const update = options.includes("--update");
const report = options.find((option) => option.startsWith("--report="))?.slice("--report=".length);
const root = new URL("../../", import.meta.url);
const playground = new URL("website/playground/index.html", root);
const registry = new URL("website/learn/playground_examples.json", root);
const approved = JSON.parse(await readFile(registry));
const stdlib = await readFile(new URL("src/lsp/stdlib.def", root), "utf8");
const cwd = fileURLToPath(root);
const docs = execFileSync("git", ["ls-files", "-z", "--", "website"], {
  cwd, encoding: "utf8",
}).split("\0").filter((path) => path.endsWith(".html"));
const articles = JSON.parse(execFileSync("python3", ["website/learn/playground_links.py", ...docs], {
  cwd, encoding: "utf8", maxBuffer: 4 * 1024 * 1024,
}));
const runtime = await openRuntime(pathToFileURL(resolve(build, "atom.mjs")));
const capabilities = await inspectCapabilities(runtime, articles.flatMap(({ blocks }) => blocks), stdlib);
const qualified = new Map();
const runs = new Map();
const records = [];

for (const { path, blocks, linkCount } of articles) {
  const page = new URL(path, root);
  assert.equal(blocks.reduce((count, block) => count + block.links.length, 0), linkCount,
    `Playground link outside an Atom code block on ${path}`);
  for (const block of blocks) {
    const { source, context, links, label } = block;
    const digest = createHash("sha256").update(context === null ? source : source + "\0" + context).digest("hex");
    if (!runs.has(source)) runs.set(source, await runtime.run(sourceBytes(source)));
    const { status, output, message } = runs.get(source);
    const unsupported = capabilities.unavailable(block);
    const eligible = unsupported.length === 0 && status === 0;
    if (eligible && !qualified.has(digest)) {
      const expected = Object.hasOwn(approved, digest) ? approved[digest] : output;
      if (expected === null) assert.ok(output.trim(), `No visible output on ${path}`);
      else assert.equal(output, expected, `Unexpected output on ${path}`);
      qualified.set(digest, expected);
    }
    if (!update) {
      const reason = unsupported.join(", ") || message;
      assert.equal(links.length, Number(eligible),
        `Incorrect Playground eligibility on ${path} (${label})${reason ? `: ${reason}` : ""}`);
    }
    for (const href of links) {
      const url = new URL(href, page);
      const text = new URLSearchParams(url.hash.slice(1)).get("source");
      url.hash = "";
      assert.equal(url.href, playground.href, path);
      assert.equal(text, source, `Playground source differs from the displayed code on ${path}`);
    }
    records.push({ path, label, source, eligible, unsupported, status, message, buttons: links.length });
  }
}
const verified = Object.fromEntries([...qualified].sort(([left], [right]) => left.localeCompare(right)));
if (update) await writeFile(registry, JSON.stringify(verified, null, 2) + "\n");
else assert.deepEqual(verified, approved, "Refresh the qualification registry with --update, then regenerate the toolbars");
if (report) {
  const modules = Object.fromEntries([...capabilities.modules].map(([name, members]) => [name, members && [...members]]));
  await writeFile(report, JSON.stringify({ pages: docs.length, modules, nativeGlobals: [...capabilities.nativeGlobals], records }));
}
const retained = records.filter(({ eligible }) => eligible).length;
console.log(`${docs.length} pages: ${records.length} Atom blocks, ${retained} eligible, ${records.length - retained} excluded`);
console.log(`${qualified.size} unique eligible programs passed on the WebAssembly runtime`);
