import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { createRequire } from "node:module";

const require = createRequire(new URL("../../website/playground/package.json", import.meta.url));
const browsers = require("playwright");
const [base = "http://127.0.0.1:8016", ...engines] = process.argv.slice(2);
const portable = await readFile(new URL("portable.atom", import.meta.url), "utf8");

for (const name of engines.length ? engines : ["chromium", "firefox", "webkit"]) {
  const executablePath = process.env[`ATOM_${name.toUpperCase()}_EXECUTABLE`];
  const browser = await browsers[name].launch({ executablePath, timeout: 20_000 });
  try {
    const page = await browser.newPage({ ignoreHTTPSErrors: process.env.ATOM_TEST_LOCAL_HTTPS === "1" });
    page.setDefaultTimeout(12_000);
    await page.route("https://fonts.googleapis.com/**", (route) => route.abort());
    const wasmRequests = [];
    const glueRequests = [];
    const errors = [];
    page.on("request", (request) => {
      if (request.url().endsWith("/atom.wasm")) wasmRequests.push(request.url());
      if (request.url().endsWith("/atom.mjs")) glueRequests.push(request.url());
    });
    page.on("pageerror", (error) => errors.push(error.message));
    await page.goto(base);
    if (new URL(base).protocol === "https:") assert.ok(await page.evaluate(() => isSecureContext));
    await page.getByRole("link", { name: "Try the playground" }).click();
    await page.locator("#run:enabled").waitFor();
    assert.equal(wasmRequests.length, 0);

    const wait = (selector, text) => page.waitForFunction(
      ([selector, text]) => document.querySelector(selector).textContent.includes(text), [selector, text],
      { timeout: 12_000 });
    const setSource = (source) => page.getByRole("textbox", { name: "Atom source code" }).fill(source);
    const run = () => page.getByRole("button", { name: "Run", exact: true }).click();
    await run();
    await wait("#output", "Hello, 世界!");
    assert.equal(wasmRequests.length, 1);
    assert.match(wasmRequests[0], /\/assets\/runtime-[a-f0-9]{64}\/atom\.wasm$/);
    assert.deepEqual(glueRequests, [new URL("atom.mjs", wasmRequests[0]).href]);
    await wait("#status", "KiB managed");
    const text = page.getByRole("textbox", { name: "Atom source code" });
    await setSource("print('<em>output</em>')\nthrow '<strong>diagnostic</strong>'");
    await text.press("ControlOrMeta+Enter");
    await wait("#output", "<em>output</em>");
    await wait("#diagnostic", "<strong>diagnostic</strong>");
    assert.equal(await page.locator("#output *, #diagnostic *").count(), 0);

    await setSource("// " + "é".repeat(65_537));
    await run();
    await wait("#diagnostic", "Source exceeds 128 KiB");
    assert.equal(wasmRequests.length, 1);

    for (const [example, output] of [
      ["Packed records", "Record size: 16"],
      ["JSON and Unicode", "9007199254740993"],
      ["Coroutines", "16"],
    ]) {
      await page.getByRole("combobox", { name: "Example" }).selectOption(example);
      await run();
      await wait("#output", output);
    }
    await setSource(portable);
    await run();
    await wait("#output", "820 17997000 324202");

    await setSource("while true:\n    pass");
    await run();
    await wait("#diagnostic", "instruction limit exceeded");
    await setSource("func recurse(n):\n    return n + recurse(n + 1)\nrecurse(0)");
    await run();
    await wait("#diagnostic", "call depth limit exceeded");
    await setSource("use text\nprint(text.repeat('x', 100000))");
    await run();
    await wait("#diagnostic", "output limit exceeded");
    await setSource("create(u8, 25000000)");
    await run();
    await wait("#diagnostic", "memory");
    await setSource("use net");
    await run();
    await wait("#diagnostic", "unknown module 'net'");

    const long = "use runtime\nwhile true:\n    runtime.collect()";
    await setSource(long);
    await run();
    await wait("#status", "Running");
    await page.getByRole("button", { name: "Stop", exact: true }).click();
    await wait("#status", "Stopped.");
    await setSource("print('run after stop')");
    await run();
    await wait("#output", "run after stop");

    await setSource(long);
    await run();
    await wait("#diagnostic", "Execution exceeded 5 seconds.");
    await setSource("print('run after timeout')");
    await run();
    await wait("#output", "run after timeout");
    await page.getByRole("button", { name: "Reset", exact: true }).click();
    await wait("#status", "Ready to run.");
    assert.equal(await page.locator("#output").textContent(), "");
    await run();
    await wait("#output", "16");

    if (name === "chromium") {
      await page.getByRole("button", { name: "Reset", exact: true }).click();
      const manifest = "**/assets/runtime.mjs";
      const context = page.context();
      const missing = (route) => route.fulfill({ status: 503, body: "Unavailable" });
      await context.route(manifest, missing);
      await run();
      await wait("#status", "Atom could not start");
      await context.unroute(manifest, missing);

      // Inject a Wasm function whose only operation is unreachable.
      const trap = `
        export default new URL(URL.createObjectURL(new Blob([`
        + JSON.stringify(`
          export default async () => {
            const bytes = Uint8Array.of(0,97,115,109,1,0,0,0,1,4,1,96,0,0,3,2,1,0,
              7,8,1,4,116,114,97,112,0,0,10,5,1,3,0,0,11);
            const { exports } = new WebAssembly.Instance(new WebAssembly.Module(bytes));
            return { HEAPU8: new Uint8Array(1024), _malloc: () => 1,
              ccall: (name) => { if (name === "atom_web_run") exports.trap(); } };
          };
        `) + `], { type: "text/javascript" })));
      `;
      const trapped = (route) => route.fulfill({ contentType: "application/javascript", body: trap });
      await context.route(manifest, trapped);
      await run();
      await wait("#diagnostic", "unreachable");
      await context.unroute(manifest, trapped);
      await setSource("print('run after Wasm trap')");
      await run();
      await wait("#output", "run after Wasm trap");
    }

    await page.setViewportSize({ width: 390, height: 844 });
    assert.equal(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), true);
    await page.goto(new URL("reference/functions/math-abs.html", base).href);
    const codeBlock = page.locator("figure").filter({ hasText: "print(math.abs(-4))" });
    const example = codeBlock.getByRole("link", { name: "Run in Playground", exact: true });
    const clipboard = codeBlock.getByRole("button", { name: "Copy code", exact: true });
    assert.equal(await clipboard.count(), 1);
    assert.equal(await example.evaluate((el) => getComputedStyle(el).textDecorationLine), "none");
    await example.press("Enter");
    await page.locator("#run:enabled").waitFor();
    const editor = page.getByRole("textbox", { name: "Atom source code" });
    assert.ok((await editor.textContent()).includes("print(math.abs(-4))"));
    assert.equal(await page.locator("#output").textContent(), "");
    await run();
    await wait("#output", "4");

    await page.goto(new URL("manual/examples/interactive-text-application.html", base).href);
    const excerpt = page.locator("figure").first();
    const source = await excerpt.locator("pre > code").textContent();
    const open = excerpt.getByRole("link", { name: "Run in Playground", exact: true });
    const href = await open.evaluate((link) => link.href);
    assert.equal(new URLSearchParams(new URL(href).hash.slice(1)).get("source"), source);
    await open.press("Enter");
    await page.locator("#run:enabled").waitFor();
    assert.equal(await page.locator("#status").textContent(), "Ready to run.");
    assert.equal(await page.locator("#output").textContent(), "");
    assert.deepEqual(errors, []);
    console.log(`${name} ${browser.version()} passed desktop and mobile playground checks`);
  } finally {
    await browser.close();
  }
}
