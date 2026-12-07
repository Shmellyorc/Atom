import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdtemp, readFile, rm, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { examples } from "../../website/playground/examples.mjs";
import { sourceBytes } from "../../website/playground/limits.mjs";
import { openRuntime } from "../../website/playground/runtime.mjs";

const [build, native] = process.argv.slice(2);
if (!build) throw new Error("Usage: node tests/wasm/conformance.mjs WASM_BUILD [NATIVE_ATOM]");
const artifact = (name) => pathToFileURL(resolve(build, name));
const largeModule = Array.from({ length: 5000 }, (_, i) => `export const v${i} = ${i}\n`).join("")
  + "assert(v4999 == 4999)\nprint(v4999)\n";
const captureNames = Array.from({ length: 300 }, (_, i) => `v${i}`);
const wideClosures = "func make():\n"
  + captureNames.map((name, i) => `    ${name} = ${i}\n`).join("")
  + "    func read():\n        v299 += 1\n"
  + `        return [${captureNames.join(", ")}]\n`
  + "    return read\nreader = make()\nassert(reader()[299] == 300)\nprint(reader()[299])\n";

const { default: createProbe } = await import(artifact("atom_wasm_probe.mjs"));
const callRoots = async (scanLocals) => {
  const probe = await createProbe();
  return probe.ccall("atom_test_wasm_roots", "number", ["number", "number"],
    [0xace051dd, scanLocals], { async: true });
};
assert.equal(await callRoots(1), 0, "live Wasm locals and interior pointers survive collection");
assert.equal(await callRoots(0), 3, "the control loses the weak target without the Wasm local scanner");
console.log("optimized BDWGC root probe and scanner-disabled control passed");
const embedding = await createProbe();
assert.equal(await embedding.ccall("atom_test_embedding_root", "number", [], [], { async: true }), 0);
console.log("embedding root kept a packed view alive after the originating VM was destroyed");

if (native) {
  const scratch = await mkdtemp(join(tmpdir(), "atom-wasm-"));
  try {
    const portable = fileURLToPath(new URL("portable.atom", import.meta.url));
    const large = join(scratch, "large.atom");
    await writeFile(large, largeModule);
    const wide = join(scratch, "wide.atom");
    await writeFile(wide, wideClosures);
    const output = join(scratch, "portable.atomb");
    const probe = await createProbe();
    const decode = async (encoded) => {
      const address = probe._malloc(encoded.length);
      assert.ok(address);
      try {
        probe.HEAPU8.set(encoded, address);
        return await probe.ccall("atom_test_native_bytecode", "number", ["number", "number"],
          [address, encoded.length], { async: true });
      } finally {
        probe._free(address);
      }
    };
    for (const [file, version] of [[portable, 4], [large, 5], [wide, 6]]) {
      execFileSync(resolve(native), ["compile", file, "-o", output]);
      const encoded = await readFile(output);
      assert.equal(encoded[5], version);
      assert.equal(await decode(encoded), 0);
      if (version === 6) {
        assert.equal(await decode(encoded.subarray(0, encoded.length - 1)), 3, "truncated wide instruction");
        const badOpcode = Buffer.from(encoded);
        badOpcode.writeUInt32LE(0xffffffff, badOpcode.length - 24);
        assert.equal(await decode(badOpcode), 3, "invalid wide opcode");
      }
      console.log(`native bytecode v${version} decoded, re-encoded byte for byte, and executed in WebAssembly`);
    }
  } finally {
    await rm(scratch, { recursive: true, force: true });
  }
}

const runtime = await openRuntime(artifact("atom.mjs"));
const run = (source, limits) => runtime.run(sourceBytes(source), limits);
assert.equal((await run("use runtime\nprint(runtime.platform, runtime.architecture)")).output, "emscripten wasm32\n");
const largeResult = await run(largeModule);
assert.equal(largeResult.status, 0, largeResult.message);
assert.equal(largeResult.output, "4999\n");
const wideResult = await run(wideClosures);
assert.equal(wideResult.status, 0, wideResult.message);
assert.equal(wideResult.output, "301\n");
assert.match((await run(wideClosures, { instructions: 600 })).message, /instruction limit exceeded/);

const fixtures = {
  "../language.atom": "language passed\n",
  "../native-range.atom": "native range paths passed\n",
  "../packed-cursors.atom": "packed cursor and ownership checks passed\n",
  "../packed-optimization.atom": "packed paths passed\n",
  "portable.atom": "-9223372036854775808 9223372036854775807 18446744073709551615 😀 -1.5\n"
    + "2a000000000000000000000000000080ffffffffffffffff0000c0bf00000000 820 17997000 324202\n",
};
for (const [name, expected] of Object.entries(fixtures)) {
  const file = fileURLToPath(new URL(name, import.meta.url));
  const result = await run(await readFile(file, "utf8"));
  assert.equal(result.status, 0, `${name}: ${result.message}\n${result.trace}`);
  assert.equal(result.output, expected);
  if (native) assert.equal(result.output, execFileSync(resolve(native), ["run", file, "--vm"], { encoding: "utf8" }));
  console.log(`${name} passed`);
}

const stdlib = await readFile(new URL("../stdlib.atom", import.meta.url), "utf8");
const portableStdlib = stdlib.slice(0, stdlib.indexOf("assert(time.now()"))
  .replace(/^use (crypto|time)\n/gm, "");
assert.equal((await run(portableStdlib + "print('portable standard library passed')\n")).output,
  "portable standard library passed\n");

for (const source of Object.values(examples)) {
  const result = await run(source);
  assert.equal(result.status, 0, result.message);
  assert.ok(result.output.length);
}

assert.throws(() => sourceBytes("é".repeat(65_537)), /Source exceeds/);
await assert.rejects(runtime.run(new Uint8Array(131_073)), /Source exceeds/);
await assert.rejects(run("", { calls: 0 }), /Invalid execution limit/);
assert.match((await run("print(")).message, /expected|unterminated/);
const thrown = await run("func fail():\n    throw 'uncaught'\nfail()");
assert.equal(thrown.message, "thrown: uncaught");
assert.ok(thrown.line > 0);
assert.match(thrown.trace, /fail/);

for (const module of ["archive", "crypto", "ffi", "fs", "http", "net", "os", "path", "resource", "sqlite", "time"]) {
  const result = await run(`use ${module}`);
  assert.match(result.message, new RegExp(`unknown module '${module}'`));
}
assert.match((await run("use './local.atom' as local")).message, /file imports are disabled/);
assert.match((await run("use task\ntask.spawn(null)")).message, /missing|unknown|call|member/i);
assert.match((await run("while true:\n    pass", { instructions: 1000 })).message, /instruction limit exceeded/);
assert.match((await run("func recurse(n):\n    return n + recurse(n + 1)\nrecurse(0)", { calls: 24 })).message,
  /call depth limit exceeded/);
assert.match((await run("print('abcde')\nprint('abcde')", { outputBytes: 7 })).message, /output limit exceeded/);
assert.match((await run("create(u8, 1000000)", { heapBytes: 131_072 })).message, /memory/i);

for (let i = 0; i < 25; i++) {
  const result = await run("use runtime\nvalues = [1, 2, 3]\nruntime.collect()\nprint(values[2])");
  assert.equal(result.status, 0, result.message);
  assert.equal(result.output, "3\n");
}
const bytes = await run("use runtime\nvalues = create(u8, 20971520)\nruntime.collect()\nprint(count(values))",
  { heapBytes: 32 * 1024 * 1024 });
assert.equal(bytes.output, "20971520\n", bytes.message);
assert.ok(bytes.linearBytes > 16 * 1024 * 1024 && bytes.linearBytes <= 128 * 1024 * 1024);
const recovered = await run("print('recovered')");
assert.equal(recovered.output, "recovered\n");
console.log("portable stdlib, limits, diagnostics, VM recreation, and linear memory growth passed");
